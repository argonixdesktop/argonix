// What is kept of the mail: one SQLite file, the same one the service in Python had
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{DATA, Res, hold, html, log, message::{self, Part, flat, people, words}, now};
use flate2::{Compression, read::ZlibDecoder, write::ZlibEncoder};
use rusqlite::{Connection, OptionalExtension, Row as Raw, ToSql, params, types::ValueRef};
use serde_json::{Map, Value};
use std::io::{Read, Write};
use std::os::unix::fs::PermissionsExt;
use std::sync::{Mutex, MutexGuard};

const SCHEMA: &str = "
create table if not exists accounts(id integer primary key, address text, name text, login text, imap_host text, imap_port int, smtp_host text,
  smtp_port int, provider text, signature text default '', enabled int default 1);
create table if not exists mailboxes(id integer primary key, account int, raw text, name text, role text, uidvalidity int default 0, uidnext int default 0,
  synced int default 0, unique(account, raw));
create table if not exists messages(id integer primary key, account int, mailbox int, uid int, msgid text, refs text, subject text, sender text, address text,
  recipients text, date int, seen int, flagged int, answered int, size int, files int default 0, preview text default '', body int default 0, hidden int default 0,
  unique(mailbox, uid));
create index if not exists by_date on messages(mailbox, hidden, date desc);
create index if not exists by_msgid on messages(msgid);
create table if not exists raw(id integer primary key, data blob);
create virtual table if not exists words using fts5(subject, sender, recipients, body, tokenize='unicode61 remove_diacritics 2', prefix='2 3');
create table if not exists work(id integer primary key, account int, what text, args text, tries int default 0);
create table if not exists outbox(id integer primary key, account int, draft text, due real, state text default 'waiting', error text default '');
create table if not exists drafts(id integer primary key, draft text, changed int);
create table if not exists pictures(address text primary key);";
/// What a list shows of a message.
pub const LIST: &str = "m.id,m.account,m.mailbox,m.msgid,m.subject,m.sender,m.address,m.recipients,m.date,m.seen,m.flagged,m.answered,m.files,m.preview";
/// An unpacked message is never larger than this, whatever its packed form says
const LARGEST: u64 = 512 << 20;

pub type Row = Map<String, Value>;
pub fn int(r: &Row, k: &str) -> i64 { r.get(k).and_then(|v| v.as_i64().or_else(|| v.as_f64().map(|f| f as i64))).unwrap_or(0) }
pub fn text<'a>(r: &'a Row, k: &str) -> &'a str { r.get(k).and_then(Value::as_str).unwrap_or("") }

fn row(r: &Raw) -> rusqlite::Result<Row> {
    let names: Vec<String> = r.as_ref().column_names().into_iter().map(|n| n.to_string()).collect(); let mut m = Map::new();
    for (i, n) in names.into_iter().enumerate() {
        m.insert(n, match r.get_ref(i)? { ValueRef::Null | ValueRef::Blob(_) => Value::Null, ValueRef::Integer(n) => n.into(), ValueRef::Real(f) => f.into(), ValueRef::Text(t) => String::from_utf8_lossy(t).into_owned().into() });
    }
    Ok(m)
}

/// The questions, short. For a connection that is held already.
pub trait Ask {
    fn all(&self, q: &str, a: &[&dyn ToSql]) -> Res<Vec<Row>>;
    fn one(&self, q: &str, a: &[&dyn ToSql]) -> Res<Option<Row>>;
    /// Gives the number of the row that was added
    fn run(&self, q: &str, a: &[&dyn ToSql]) -> Res<i64>;
    fn forget(&self, ids: &[i64]) -> Res<()>;
}
impl Ask for Connection {
    fn all(&self, q: &str, a: &[&dyn ToSql]) -> Res<Vec<Row>> { let mut s = self.prepare(q)?; let r = s.query_map(a, row)?.collect::<Result<_, _>>()?; Ok(r) }
    fn one(&self, q: &str, a: &[&dyn ToSql]) -> Res<Option<Row>> { Ok(self.query_row(q, a, row).optional()?) }
    fn run(&self, q: &str, a: &[&dyn ToSql]) -> Res<i64> { self.execute(q, a)?; Ok(self.last_insert_rowid()) }
    fn forget(&self, ids: &[i64]) -> Res<()> {
        for i in ids { self.execute("delete from messages where id=?", [i])?; self.execute("delete from raw where id=?", [i])?; self.execute("delete from words where rowid=?", [i])?; }
        Ok(())
    }
}

pub struct Store { db: Mutex<Connection> }

/// The flags of a message on the server.
#[derive(Debug, Default, Clone, Copy, PartialEq)]
pub struct Flags { pub seen: bool, pub flagged: bool, pub answered: bool }

impl Store {
    pub fn open() -> Res<Store> {
        std::fs::create_dir_all(&*DATA)?; std::fs::set_permissions(&*DATA, std::fs::Permissions::from_mode(0o700))?;
        Self::with(Connection::open(DATA.join("mail.db"))?)
    }
    pub fn with(db: Connection) -> Res<Store> {
        db.busy_timeout(std::time::Duration::from_secs(20))?;
        db.execute_batch(&format!("pragma journal_mode=wal; pragma synchronous=normal; pragma secure_delete=on;{SCHEMA}{}", super::rules::SCHEMA))?;
        // mail is 0 for an account that has only calendars. fresh is 1 until the rules looked at a message, came is when it was first seen, 0 when it was there from the beginning
        for (t, c, usual) in [("accounts", "mail", 1), ("messages", "fresh", 0), ("messages", "came", 0)] { if !db.all(&format!("pragma table_info({t})"), &[])?.iter().any(|r| text(r, "name") == c) { db.execute(&format!("alter table {t} add column {c} int default {usual}"), [])?; } }
        Ok(Store { db: Mutex::new(db) })
    }
    /// The store for several steps in a row. Nothing else of it may be called meanwhile.
    pub fn db(&self) -> MutexGuard<'_, Connection> { hold(&self.db) }
    pub fn all(&self, q: &str, a: &[&dyn ToSql]) -> Res<Vec<Row>> { self.db().all(q, a) }
    pub fn one(&self, q: &str, a: &[&dyn ToSql]) -> Res<Option<Row>> { self.db().one(q, a) }
    pub fn run(&self, q: &str, a: &[&dyn ToSql]) -> Res<i64> { self.db().run(q, a) }
    /// All of it or nothing.
    pub fn together<T>(&self, f: impl FnOnce(&Connection) -> Res<T>) -> Res<T> { let mut d = self.db(); let t = d.transaction()?; let r = f(&t)?; t.commit()?; Ok(r) }
    pub fn setting(&self, k: &str) -> Option<Value> { let r = noted("settings", self.one("select value from settings where key=?", &[&k]))??; serde_json::from_str(text(&r, "value")).ok() }
    pub fn set(&self, k: &str, v: &Value) -> Res<()> { self.run("insert or replace into settings values(?,?)", &[&k, &v.to_string()])?; Ok(()) }
    pub fn forget(&self, ids: &[i64]) -> Res<()> { self.together(|d| d.forget(ids)) }

    pub fn raw(&self, id: i64) -> Res<Option<Vec<u8>>> {
        let b: Option<Vec<u8>> = self.db().query_row("select data from raw where id=?", [id], |r| r.get(0)).optional()?;
        let Some(b) = b else { return Ok(None) }; let mut out = vec![]; ZlibDecoder::new(&b[..]).take(LARGEST).read_to_end(&mut out)?;
        Ok(Some(out))
    }
    /// What a message is about, before all of it is here.
    pub fn add_body(&self, id: i64, raw: &[u8]) -> Res<()> {
        let s = message::take_apart(&Part::read(raw));
        // the plain half often says less than the one that is shown, so the words of both are found
        let (plain, shown) = (flat(s.plain.as_deref().unwrap_or("")), flat(&html::text_of(s.markup.as_deref().unwrap_or(""))));
        let known = if shown.contains(&plain) { shown.clone() } else { format!("{plain} {shown}").trim().to_string() };
        let short = |t: &str, n: usize| t.chars().take(n).collect::<String>();
        let mut z = ZlibEncoder::new(vec![], Compression::new(6)); z.write_all(raw)?; let z = z.finish()?;
        self.together(|d| {
            if d.one("select id from messages where id=?", &[&id])?.is_none() { return Ok(()); }
            d.run("insert or replace into raw values(?,?)", &[&id, &z])?;
            d.run("update messages set preview=?, files=?, body=1 where id=?", &[&short(if plain.is_empty() { &shown } else { &plain }, 200), &(s.files.len() as i64), &id])?;
            d.run("update words set body=? where rowid=?", &[&short(&known, 200_000), &id])?; Ok(())
        })
    }
}

pub fn add_header(d: &Connection, account: i64, mailbox: i64, uid: i64, f: Flags, size: i64, raw: &[u8]) -> Res<i64> {
    if let Some(o) = d.one("select id from messages where mailbox=? and uid=?", &[&mailbox, &uid])? { return Ok(int(&o, "id")); }
    let p = Part::read(raw); let h = |k| p.header(k).unwrap_or("");
    let who = people(h("from")).into_iter().next().unwrap_or_default(); let mut to = people(h("to")); to.extend(people(h("cc")));
    let today = now() as i64; let when = message::when(h("date")).unwrap_or(today).min(today + 86400);
    let subject = words(h("subject")); let names = to.iter().map(|p| if p.name.is_empty() { &p.address } else { &p.name }.as_str()).collect::<Vec<_>>().join(", ");
    let refs = format!("{} {}", h("references"), h("in-reply-to"));
    let i = d.run("insert into messages(account,mailbox,uid,msgid,refs,subject,sender,address,recipients,date,seen,flagged,answered,size) values(?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
        params![account, mailbox, uid, h("message-id"), refs.trim(), subject, who.name, who.address, names, when, f.seen, f.flagged, f.answered, size])?;
    d.run("insert into words(rowid,subject,sender,recipients,body) values(?,?,?,?,'')", params![i, subject, format!("{} {}", who.name, who.address), to.iter().map(|p| format!("{} {}", p.name, p.address)).collect::<Vec<_>>().join(" ")])?;
    Ok(i)
}

/// For what may fail without anybody waiting for it.
pub fn noted<T>(what: &str, r: Res<T>) -> Option<T> { r.map_err(|e| log(&format!("{what}: {e}"))).ok() }
