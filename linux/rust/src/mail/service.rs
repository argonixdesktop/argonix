// What Mail and other programs ask for
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{Bell, No, Res, accounts::{self, discover, keep_password}, compose::shown, herald::{Herald, open_app}, hold, html, log, message::{Part, Person, people, take_apart}, now, post, refused, smtp::Smtp, socket_path, store::{Ask, LIST, Row, Store, int, noted, text}, worker::{Worker, connect, order}};
use crate::assistant::{HOME, stamp};
use crate::calendar::Book;
use regex_lite::Regex;
use rusqlite::ToSql;
use serde_json::{Map, Value, json};
use std::collections::{BTreeMap, HashSet};
use std::io::{BufRead, BufReader, Read, Write};
use std::os::unix::{fs::OpenOptionsExt, net::UnixStream};
use std::path::{Path, PathBuf};
use std::sync::{Arc, LazyLock, Mutex, OnceLock, atomic::Ordering::SeqCst, mpsc};
use std::time::Duration;

const UNDO_SECONDS: f64 = 10.;
/// What a program may ask in one line
const LONGEST: u64 = 64 << 20;
const HELP: [(&str, &str); 35] = [
    ("accounts", "Every account with its state: connecting, checking, ready, offline, password. With all also those without mail."), ("discover", "The servers of an address, or null when they have to be asked for."),
    ("add_account", "Signs in to both servers and keeps the account when both agree."), ("set_password", "A new password for an account, tried first."), ("edit_account", ""), ("remove_account", "Takes the account and its mail off this computer. The server keeps everything."),
    ("mailboxes", "Every mailbox with the number of unread and of all messages."), ("list", "The newest messages of a mailbox, or of all mailboxes with a role such as inbox."), ("search", "Messages by words anywhere in them. Also from:, to:, subject:, is:unread, is:flagged, has:attachment."),
    ("get", "A message to show: its people, its attachments, and a page of HTML without anything that acts."), ("thread", "The other messages of the same conversation, oldest first."), ("save_attachment", "Writes an attachment into a folder, Downloads by default, and says where."),
    ("trust_pictures", "Shows the pictures of this sender from now on."), ("flag", "flag: seen or flagged."), ("move", "To a mailbox, or to the one with a role: archive, trash, junk, inbox."), ("delete", "For good. Only from Trash and Junk."), ("check", "Looks for new mail now."),
    ("reply", "A draft that answers or forwards a message. Nothing is sent."), ("send", "Puts a draft into the outbox. It leaves after the delay, until then unsend takes it back."), ("unsend", "Takes a message back out of the outbox and returns it as a draft."), ("outbox", ""), ("save_draft", "Keeps a draft on this computer."), ("drafts", ""), ("delete_draft", ""),
    ("show", "Opens Mail, at a message, at a search, or with a new message to an address."), ("people", "Addresses that were written to or heard from, for completion."), ("rules", "What is done by itself with mail that arrives in the inbox."), ("try_rule", "The messages in the inbox now that a rule would take. Nothing is changed."), ("add_rule", "field: sender, subject or words. act: delete, archive, move or read. With now also for what is there already. What is deleted goes to Trash."), ("edit_rule", ""), ("remove_rule", ""),
    ("empty", "role: junk or trash. Deletes all of it for good."), ("mail_settings", "junk_days: after how many days junk is deleted for good, 0 for never."), ("help", ""), ("subscribe", "From now on events come too. app: mail or calendar."),
];

/// A program that listens.
pub struct Client { to: Mutex<UnixStream>, app: String, id: u64 }
pub struct Service { pub store: Store, pub workers: Mutex<BTreeMap<i64, Arc<Worker>>>, clients: Mutex<Vec<Arc<Client>>>, pub post: Bell, herald: OnceLock<Herald>, book: OnceLock<Arc<Book>> }

/// What came with a question.
pub struct Given<'a>(pub &'a Value);
/// A number, also one that was written as a text.
pub fn number(v: &Value) -> Option<i64> { v.as_i64().or_else(|| v.as_f64().map(|f| f as i64)).or_else(|| v.as_str()?.trim().parse().ok()) }
impl<'a> Given<'a> {
    pub fn text(&self, k: &str) -> Option<&'a str> { self.0[k].as_str() }
    pub fn need(&self, k: &str) -> Res<&'a str> { self.text(k).ok_or_else(|| No::Refused(format!("{k} is missing."))) }
    pub fn int(&self, k: &str) -> Option<i64> { number(&self.0[k]) }
    pub fn id(&self, k: &str) -> Res<i64> { self.int(k).ok_or_else(|| No::Refused(format!("{k} is missing."))) }
    pub fn on(&self, k: &str) -> bool { match &self.0[k] { Value::Bool(b) => *b, Value::Number(n) => n.as_i64() != Some(0), _ => false } }
    fn ids(&self) -> Res<Vec<i64>> { self.0["ids"].as_array().map(|a| a.iter().filter_map(Value::as_i64).collect()).ok_or_else(|| No::Refused("ids is missing.".into())) }
    fn port(&self, k: &str, usual: u16) -> Res<u16> { match self.0[k].as_i64().or_else(|| self.0[k].as_str()?.trim().parse().ok()) { None => Ok(usual), Some(p) => u16::try_from(p).or_else(|_| refused("That is no port.")) } }
}
fn list(p: &[Person]) -> Value { p.iter().map(|p| json!({"name": p.name, "address": p.address})).collect() }
fn full(address: &str) -> bool { address.split_once('@').is_some_and(|(a, b)| !a.is_empty() && !b.contains('@') && b.rsplit_once('.').is_some_and(|(a, b)| !a.is_empty() && !b.is_empty())) && !address.contains(|c: char| c.is_whitespace() || c.is_control() || "<>".contains(c)) }

impl Service {
    pub fn begin() -> Res<Arc<Service>> {
        let s = Arc::new(Service { store: Store::open()?, workers: Mutex::default(), clients: Mutex::default(), post: Bell::default(), herald: OnceLock::new(), book: OnceLock::new() });
        let me = Arc::downgrade(&s);
        let _ = s.herald.set(Herald::new(Arc::new(move |k, a, t| if let Some(s) = me.upgrade() { noted("answer to a notification", s.answered(k, a, t)); })));
        let me = s.clone(); std::thread::spawn(move || post::run(&me));
        for a in s.store.all("select * from accounts where enabled=1 and mail=1", &[])? { s.start(a); }
        let _ = s.book.set(Book::begin(s.clone())?); Ok(s)
    }
    fn start(self: &Arc<Self>, a: Row) { let i = int(&a, "id"); let w = Worker::start(self, a); if let Some(o) = hold(&self.workers).insert(i, w) { o.end(); } }
    fn book(&self) -> Res<&Arc<Book>> { self.book.get().ok_or_else(|| No::Refused("The calendars are not ready yet.".into())) }
    pub fn worker(&self, account: i64) -> Option<Arc<Worker>> { hold(&self.workers).get(&account).cloned() }

    // --- telling

    /// To the programs of one kind and to those that never said which they are. What happens to accounts concerns all.
    pub fn tell(&self, event: &Value, app: &str) {
        let line = event.to_string() + "\n"; let to: Vec<Arc<Client>> = hold(&self.clients).iter().filter(|c| c.app == app || c.app.is_empty() || event["event"] == "accounts").cloned().collect();
        for c in to { if hold(&c.to).write_all(line.as_bytes()).is_err() { hold(&self.clients).retain(|x| x.id != c.id); } }
    }
    /// Whether a program of this kind is open.
    pub fn listens(&self, app: &str) -> bool { hold(&self.clients).iter().any(|c| c.app == app) }
    /// Brings it to the front, if it is open.
    pub fn show_in(&self, app: &str, args: &[String]) -> bool { let c = hold(&self.clients).iter().find(|c| c.app == app).cloned(); c.is_some_and(|c| hold(&c.to).write_all((json!({"event": "show", "args": args}).to_string() + "\n").as_bytes()).is_ok()) }
    pub fn say(&self, key: &str, title: &str, body: &str, actions: &str) { if let Some(h) = self.herald.get() { h.say(key, title, body, actions); } }
    pub fn not_sent(&self, id: i64, t: &str) { self.say(&format!("o{id}"), "Message not sent", t, "open"); }
    /// For the server, as soon as there is a line to it.
    pub fn later(&self, account: i64, what: &str, args: &Value) -> Res<()> { self.store.run("insert into work(account,what,args) values(?,?,?)", &[&account, &what, &args.to_string()])?; if let Some(w) = self.worker(account) { w.bell.ring(); } Ok(()) }
    pub fn announce(&self, ids: &[i64]) {
        let ms: Vec<Row> = ids.iter().filter_map(|i| noted("announcing", self.store.one(&format!("select {LIST} from messages m where id=? and seen=0 and hidden=0"), &[i])).flatten()).collect(); if ms.is_empty() { return; }
        // first the window, it is quicker than a notification
        self.tell(&json!({"event": "new", "ids": ms.iter().map(|m| int(m, "id")).collect::<Vec<_>>()}), "mail");
        for m in &ms[ms.len().saturating_sub(4)..] {
            let or = |a: &'static str, b: &'static str| { let t = text(m, a); if t.is_empty() { text(m, b).to_string() } else { t.to_string() } }; let (s, p) = (text(m, "subject"), text(m, "preview"));
            self.say(&format!("m{}", int(m, "id")), &or("sender", "address"), &format!("{}{}{p}", if s.is_empty() { "No subject" } else { s }, if p.is_empty() { "" } else { " - " }), "mail");
        }
        if ms.len() > 4 { self.say("all", "Mail", &format!("{} more new messages", ms.len() - 4), "open"); }
    }
    fn answered(self: &Arc<Self>, key: &str, action: &str, written: &str) -> Res<()> {
        let i: i64 = key.get(1..).and_then(|n| n.parse().ok()).unwrap_or(0); if key.starts_with('c') { return self.book()?.answered(i, action); } let mail = key.starts_with('m'); let seen = || json!({"ids": [i], "flag": "seen"});
        match action {
            "default" => self.open_mail(if mail { vec!["--message".into(), i.to_string()] } else { vec![] }),
            "read" if mail => { self.flag(&Given(&seen()))?; } "trash" if mail => { self.moved(&Given(&json!({"ids": [i], "role": "trash"})))?; }
            "inline-reply" if mail && !written.trim().is_empty() => {
                let mut d = self.reply(&Given(&json!({"id": i})))?; let quoted = d["text"].as_str().unwrap_or("").to_string(); d["text"] = format!("{}\n{}{quoted}", written.trim(), if quoted.is_empty() { "" } else { "\n" }).into();
                self.send(&json!({"draft": d, "delay": 0}))?; self.flag(&Given(&seen()))?;
            }
            _ => {}
        }
        Ok(())
    }
    fn open_mail(&self, args: Vec<String>) {
        if !self.show_in("mail", &args) { open_app("Mail", &args); }
    }

    // --- accounts

    fn accounts(&self, g: &Given) -> Res<Value> {
        let mut out = self.store.all(&format!("select id,address,name,login,imap_host,imap_port,smtp_host,smtp_port,provider,signature,mail from accounts {} order by id", if g.on("all") { "" } else { "where mail=1" }), &[])?;
        for a in &mut out { let (s, e) = self.worker(int(a, "id")).map_or(("off".into(), String::new()), |w| w.state()); a.insert("state".into(), s.into()); a.insert("error".into(), e.into()); }
        Ok(json!(out))
    }
    fn add_account(self: &Arc<Self>, g: &Given) -> Res<Value> {
        let address = g.need("address")?.trim(); let mut password = g.need("password")?.to_string(); let mut login = g.text("login").filter(|l| !l.is_empty()).map(str::to_string);
        let (ih, ip, sh, sp, provider) = if let Some(h) = g.text("imap_host").filter(|h| !h.is_empty()) { (h.to_string(), g.port("imap_port", 993)?, g.text("smtp_host").filter(|h| !h.is_empty()).unwrap_or(h).to_string(), g.port("smtp_port", 465)?, g.text("provider").unwrap_or("").to_string()) } else {
            let Some(d) = discover(address)? else { return refused("The servers of this address could not be found. Fill them in by hand.") };
            login = login.or_else(|| Some(if d.user == "local" { address.split('@').next().unwrap_or("") } else { address }.into()));
            // Google and Apple show the password in groups, the spaces are not part of it
            if d.note.is_some_and(|n| n.starts_with("app-password")) { password = password.replace(' ', ""); }
            (d.imap_host, d.imap_port, d.smtp_host, d.smtp_port, d.provider.unwrap_or_default())
        };
        let (ih, sh, login, name) = (ih.trim().to_string(), sh.trim().to_string(), login.unwrap_or_else(|| address.into()), g.text("name").unwrap_or("").trim().to_string());
        if self.store.one("select id from accounts where address=? collate nocase", &[&address])?.is_some() { return refused("This account is already set up."); }
        let a: Row = [("id", json!(0)), ("imap_host", json!(ih)), ("imap_port", json!(ip)), ("login", json!(login))].into_iter().map(|(k, v)| (k.to_string(), v)).collect();
        for (host, mail) in [(&ih, true), (&sh, false)] {
            let r = if mail { connect(&a, Some(&password)).map(super::imap::Imap::good_bye) } else { Smtp::open(host, sp, &login, &password).map(Smtp::quit) };
            match r {
                Ok(()) => {}
                Err(No::Password) => return refused(match provider.as_str() { "Gmail" => "Google did not accept the password. It has to be an app password, not the one of the Google account.", "iCloud" => "Apple did not accept the password. It has to be an app-specific password, not the one of the Apple account.", _ => "The server did not accept the name or the password." }),
                Err(No::Stranger) => return refused(format!("{host} could not prove that it is the right server, so nothing was sent to it.")),
                Err(e) => { log(&format!("trying {host}: {e}")); return refused(format!("{host} cannot be reached.")); }
            }
        }
        let i = self.store.run("insert into accounts(address,name,login,imap_host,imap_port,smtp_host,smtp_port,provider) values(?,?,?,?,?,?,?,?)", &[&address, &name, &login, &ih, &ip, &sh, &sp, &provider])?;
        if let Err(e) = keep_password(i, &password) { self.store.run("delete from accounts where id=?", &[&i])?; return Err(e); }
        if let Some(a) = self.store.one("select * from accounts where id=?", &[&i])? { self.start(a); }
        self.book()?.account_changed(i)?; self.tell(&json!({"event": "accounts"}), "mail"); Ok(json!({"id": i}))
    }
    fn set_password(&self, g: &Given) -> Res<Value> {
        let i = g.id("account")?; let mut p = g.need("password")?.to_string(); let Some(a) = self.store.one("select * from accounts where id=?", &[&i])? else { return refused("There is no such account.") };
        if ["Gmail", "iCloud", "Yahoo"].contains(&text(&a, "provider")) { p = p.replace(' ', ""); }
        if int(&a, "mail") != 0 { match connect(&a, Some(&p)) { Ok(c) => c.good_bye(), Err(No::Password) => return refused("The server did not accept the password."), Err(_) => return refused(format!("{} cannot be reached.", text(&a, "imap_host"))) } }
        keep_password(i, &p)?; if let Some(w) = self.worker(i) { w.bell.ring(); } self.book()?.account_changed(i)?; Ok(Value::Null)
    }
    fn edit_account(&self, g: &Given) -> Res<Value> {
        let i = g.id("account")?;
        if let Some(v) = g.text("name") { self.store.run("update accounts set name=? where id=?", &[&v, &i])?; } if let Some(v) = g.text("signature") { self.store.run("update accounts set signature=? where id=?", &[&v, &i])?; }
        self.tell(&json!({"event": "accounts"}), "mail"); Ok(Value::Null)
    }
    fn remove_account(&self, g: &Given) -> Res<Value> {
        let i = g.id("account")?; let w = hold(&self.workers).remove(&i);
        if let Some(w) = w { w.end(); for _ in 0..100 { if Arc::strong_count(&w) == 1 { break; } std::thread::sleep(Duration::from_millis(50)); } }
        self.store.together(|d| {
            let m: Vec<i64> = d.all("select id from messages where account=?", &[&i])?.iter().map(|r| int(r, "id")).collect(); d.forget(&m)?;
            for t in ["mailboxes", "work", "outbox", "rules"] { d.run(&format!("delete from {t} where account=?"), &[&i])?; }
            d.run("delete from accounts where id=?", &[&i])
        })?;
        let _ = std::fs::remove_file(accounts::key_file(i)); let b = self.book()?; b.account_changed(i)?; b.account_gone(i)?; self.tell(&json!({"event": "accounts"}), "mail"); Ok(Value::Null)
    }

    // --- reading

    fn message(&self, i: i64) -> Res<Row> { self.store.one(&format!("select {LIST},m.body,m.refs,b.role from messages m join mailboxes b on b.id=m.mailbox where m.id=?"), &[&i])?.ok_or_else(|| No::Refused("That message is gone.".into())) }
    fn raw(&self, i: i64) -> Res<Vec<u8>> {
        let m = self.message(i)?;
        if int(&m, "body") == 0 {
            let w = self.worker(int(&m, "account")).filter(|w| !["offline", "password"].contains(&w.state().0.as_str())).ok_or_else(|| No::Refused("The message has not been loaded yet, and there is no connection.".into()))?;
            let (to, from) = mpsc::channel(); w.want(i, to); from.recv_timeout(Duration::from_secs(60)).map_err(|_| No::Refused("The server takes too long.".into()))??;
        }
        self.store.raw(i)?.ok_or_else(|| No::Refused("That message is gone.".into()))
    }
    fn mailboxes(&self) -> Res<Value> {
        let mut b = self.store.all("select b.id,b.account,b.name,b.role,b.synced,(select count(*) from messages m where m.mailbox=b.id and hidden=0) as total,(select count(*) from messages m where m.mailbox=b.id and hidden=0 and seen=0) as unread from mailboxes b", &[])?;
        b.sort_by_key(|b| (int(b, "account"), order(text(b, "role")), text(b, "name").to_lowercase())); Ok(json!(b))
    }
    fn list(&self, g: &Given) -> Res<Value> {
        let mut q = format!("select {LIST} from messages m join mailboxes b on b.id=m.mailbox where m.hidden=0"); let (mailbox, role, before, limit) = (g.int("mailbox"), g.text("role"), g.int("before"), g.int("limit").unwrap_or(200).clamp(0, 5000)); let mut a: Vec<&dyn ToSql> = vec![];
        if let Some(v) = &mailbox { q += " and m.mailbox=?"; a.push(v); } if let Some(v) = &role { q += " and b.role=?"; a.push(v); } if let Some(v) = &before { q += " and m.date<?"; a.push(v); }
        if g.on("unread") { q += " and m.seen=0"; } if g.on("flagged") { q += " and m.flagged=1 and ifnull(b.role,'') not in ('trash','junk','all')"; }
        a.push(&limit); Ok(json!(self.store.all(&(q + " order by m.date desc, m.id desc limit ?"), &a)?))
    }
    fn search(&self, g: &Given) -> Res<Value> {
        let (words, extra) = asked(g.need("query")?); let limit = g.int("limit").unwrap_or(50).clamp(0, 5000); if words.is_empty() && extra.is_empty() { return Ok(json!([])); }
        let (mailbox, most) = (g.int("mailbox"), limit * 3); let mut a: Vec<&dyn ToSql> = vec![]; if !words.is_empty() { a.push(&words); }
        let mut q = format!("select {LIST},b.name as box,b.role from messages m join mailboxes b on b.id=m.mailbox {} and m.hidden=0{extra}", if words.is_empty() { "where 1" } else { "join words w on w.rowid=m.id where words match ?" });
        if let Some(b) = &mailbox { q += " and m.mailbox=?"; a.push(b); } else { q += " and ifnull(b.role,'') not in ('trash','junk')"; } a.push(&most);
        let mut all = self.store.all(&(q + " order by m.date desc limit ?"), &a)?; all.sort_by_key(|m| (-int(m, "date"), text(m, "role") == "all"));
        // the copy in All Mail is the same message again
        let mut seen = HashSet::new(); all.retain(|m| { let k = text(m, "msgid"); seen.insert(if k.is_empty() { int(m, "id").to_string() } else { k.to_string() }) }); all.truncate(limit as usize); Ok(json!(all))
    }
    fn get(&self, g: &Given) -> Res<Value> {
        let i = g.id("id")?; let raw = self.raw(i)?; let mut m = self.message(i)?; let p = Part::read(&raw); let s = take_apart(&p);
        let pictures = g.on("images") || self.store.one("select 1 from pictures where address=? collate nocase", &[&text(&m, "address")])?.is_some();
        let policy = format!("default-src 'none'; style-src 'unsafe-inline'; font-src data:; img-src data:{}", if pictures { " https: http:" } else { "" });
        let head = format!("<!doctype html><html><head><meta charset=\"utf-8\"><meta http-equiv=\"Content-Security-Policy\" content=\"{policy}\"><meta name=\"viewport\" content=\"width=device-width\">"); let mut remote = false;
        let markup = s.markup.as_deref().filter(|t| !t.trim().is_empty());
        let page = if let Some(t) = markup {
            let c = html::clean(t, &s.inline); remote = c.remote;
            format!("{head}<style>body{{margin:16px 20px;font:14px/1.5 Inter,sans-serif;color:#1d1d1f;background:#fff;overflow-wrap:break-word}}img{{max-width:100%}}</style></head><body{}>{}</body></html>", c.body, c.page)
        } else {
            let (ink, paper, line, link, kind) = if g.on("dark") { ("#e8e8ea", "#1f1f21", "#4a4a4e", "#6cb0ff", "dark") } else { ("#1d1d1f", "#ffffff", "#c8c8cc", "#0a63d8", "light") };
            format!("{head}<style>:root{{color-scheme:{kind}}}body{{margin:16px 20px;font:14px/1.55 Inter,sans-serif;white-space:pre-wrap;overflow-wrap:anywhere;color:{ink};background:{paper}}}blockquote{{margin:4px 0;padding-left:12px;border-left:3px solid {line};opacity:.8}}a{{color:{link}}}</style></head><body>{}</body></html>", html::page_of_text(s.plain.as_deref().unwrap_or("")))
        };
        static LINES: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"[ \t]*\n\s*").expect("fixed"));
        let words = match &s.plain { Some(t) if !t.trim().is_empty() => t.clone(), _ => LINES.replace_all(&html::text_of(s.markup.as_deref().unwrap_or("")), "\n").trim().to_string() };
        let who = |k| list(&people(p.header(k).unwrap_or("")));
        for (k, v) in [("to", who("to")), ("cc", who("cc")), ("reply_to", who("reply-to")), ("attachments", s.files.iter().map(|f| json!({"index": f.index, "name": f.name, "type": f.kind, "size": f.size})).collect()), ("html", page.into()), ("remote", remote.into()), ("images", pictures.into()), ("plain", markup.is_none().into()), ("text", words.into())] { m.insert(k.into(), v); }
        Ok(Value::Object(m))
    }
    fn thread(&self, g: &Given) -> Res<Value> {
        let m = self.message(g.id("id")?)?; let split = |r: &Row| format!("{} {}", text(r, "refs"), text(r, "msgid")).split_whitespace().map(str::to_string).collect::<Vec<_>>(); let mut known = split(&m); let mut found: Vec<Row> = vec![];
        for _ in 0..3 {
            let before = known.len();
            for k in known.clone().iter().take(60) {
                for r in self.store.all(&format!("select {LIST},m.refs from messages m where hidden=0 and account=? and (msgid=? or instr(refs,?))"), &[&int(&m, "account"), k, k])? {
                    if found.iter().any(|f| text(f, "msgid") == text(&r, "msgid")) { continue; }
                    for x in split(&r) { if !known.contains(&x) { known.push(x); } } found.push(r);
                }
            }
            if known.len() == before { break; }
        }
        found.sort_by_key(|r| int(r, "date")); Ok(json!(found))
    }
    fn save_attachment(&self, g: &Given) -> Res<Value> {
        let raw = self.raw(g.id("id")?)?; let index = g.id("index")? as usize; let p = Part::read(&raw); let s = take_apart(&p); let Some(f) = s.files.iter().find(|f| f.index == index) else { return refused("That attachment is not there.") };
        let to = g.text("folder").filter(|f| !f.is_empty()).unwrap_or("~/Downloads"); let folder: PathBuf = to.strip_prefix("~/").map_or_else(|| to.into(), |r| HOME.join(r)); let bad = |e: std::io::Error| No::Refused(format!("It cannot be saved there: {e}")); std::fs::create_dir_all(&folder).map_err(bad)?;
        let name: String = f.name.chars().map(|c| if c.is_control() || matches!(c, '/' | '\\') { '_' } else { c }).collect(); let name = name.trim_start_matches('.').trim(); let name: String = name.chars().skip(name.chars().count().saturating_sub(120)).collect(); let mut name = if name.is_empty() { "Attachment".to_string() } else { name };
        // 120 letters can be more bytes than a name may have
        while name.len() > 240 { name.remove(0); }
        for n in 1..10_000 {
            let path = folder.join(match name.rsplit_once('.').filter(|(a, _)| !a.is_empty()) { _ if n == 1 => name.clone(), Some((a, b)) => format!("{a} {n}.{b}"), None => format!("{name} {n}") });
            match std::fs::OpenOptions::new().write(true).create_new(true).mode(0o600).open(&path) {
                Ok(mut o) => { o.write_all(&p.leaves()[index].data()).map_err(bad)?; return Ok(json!({"path": path})); } Err(e) if e.kind() == std::io::ErrorKind::AlreadyExists => {} Err(e) => return Err(bad(e)),
            }
        }
        refused("There are too many files of that name.")
    }

    // --- changing

    pub fn flag(&self, g: &Given) -> Res<Value> {
        let (ids, flag, on) = (g.ids()?, g.need("flag")?, g.0["on"].is_null() || g.on("on")); let name = match flag { "seen" => "\\Seen", "flagged" => "\\Flagged", _ => return refused("Only seen and flagged can be set.") }; let mut by: BTreeMap<i64, Vec<i64>> = BTreeMap::new();
        for &i in &ids { by.entry(int(&self.message(i)?, "account")).or_default().push(i); }
        self.store.together(|d| { for i in &ids { d.run(&format!("update messages set {flag}=? where id=?"), &[&on, i])?; } Ok(()) })?;
        for (a, l) in by { self.later(a, "flag", &json!({"ids": l, "flag": name, "on": on}))?; }
        self.tell(&json!({"event": "changed"}), "mail"); Ok(Value::Null)
    }
    pub fn moved(&self, g: &Given) -> Res<Value> {
        let (mailbox, role) = (g.int("mailbox"), g.text("role")); let mut by: BTreeMap<(i64, i64), Vec<i64>> = BTreeMap::new(); let mut boxes: BTreeMap<i64, Vec<Row>> = BTreeMap::new();
        for i in g.ids()? {
            let m = self.message(i)?; let a = int(&m, "account"); if let std::collections::btree_map::Entry::Vacant(e) = boxes.entry(a) { e.insert(self.store.all("select * from mailboxes where account=?", &[&a])?); } let b = &boxes[&a];
            let to = b.iter().find(|b| if let Some(x) = mailbox { int(b, "id") == x } else { role.is_some_and(|r| text(b, "role") == r) }).or_else(|| b.iter().find(|b| mailbox.is_none() && role == Some("archive") && text(b, "role") == "all"));
            let Some(to) = to else { return refused(format!("This account has no mailbox for that ({}).", role.map_or_else(|| mailbox.unwrap_or(0).to_string(), str::to_string))) };
            if int(to, "id") != int(&m, "mailbox") { by.entry((a, int(to, "id"))).or_default().push(i); }
        }
        for ((a, to), l) in by { self.hide(&l)?; self.later(a, "move", &json!({"ids": l, "to": to}))?; }
        self.tell(&json!({"event": "changed"}), "mail"); Ok(Value::Null)
    }
    fn hide(&self, l: &[i64]) -> Res<()> { self.store.together(|d| { for i in l { d.run("update messages set hidden=1 where id=?", &[i])?; } Ok(()) }) }
    fn delete(&self, g: &Given) -> Res<Value> {
        let mut by: BTreeMap<i64, Vec<i64>> = BTreeMap::new();
        for i in g.ids()? { let m = self.message(i)?; if !["trash", "junk"].contains(&text(&m, "role")) { return refused("Only what is in Trash or Junk can be deleted for good."); } by.entry(int(&m, "account")).or_default().push(i); }
        for (a, l) in by { self.hide(&l)?; self.later(a, "delete", &json!({"ids": l}))?; }
        self.tell(&json!({"event": "changed"}), "mail"); Ok(Value::Null)
    }

    // --- writing

    fn reply(&self, g: &Given) -> Res<Value> {
        static RE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"(?i)^((re|fwd?|aw|wg)\s*:\s*)+").expect("fixed"));
        let id = g.id("id")?; let v = self.get(&Given(&json!({"id": id})))?; let Value::Object(m) = &v else { return refused("That message is gone.") }; let a = self.store.one("select * from accounts where id=?", &[&int(m, "account")])?.unwrap_or_default(); let mine = text(&a, "address").to_lowercase();
        let who = |k: &str| -> Vec<Person> { v[k].as_array().into_iter().flatten().map(|p| Person { name: p["name"].as_str().unwrap_or("").into(), address: p["address"].as_str().unwrap_or("").into() }).collect() };
        let (sender, address, words) = (text(m, "sender"), text(m, "address"), text(m, "text")); let from = if sender.is_empty() { address } else { sender }; let when = stamp("%b %-d, %Y at %-I:%M %p", int(m, "date") as f64);
        let sign = if text(&a, "signature").is_empty() { String::new() } else { format!("\n\n{}", text(&a, "signature")) }; let subject = RE.replace(text(m, "subject"), "").into_owned();
        if g.on("forward") { return Ok(json!({"account": int(&a, "id"), "to": "", "cc": "", "subject": format!("Fwd: {subject}"), "files": [], "forward_id": id, "text": format!("{sign}\n\nForwarded message\nFrom: {from} <{address}>\nDate: {when}\nSubject: {}\nTo: {}\n\n{words}", text(m, "subject"), shown(&who("to")))})); }
        let mut to = who("reply_to"); if to.is_empty() { to = vec![Person { name: sender.into(), address: address.into() }]; } if address.to_lowercase() == mine { to = who("to"); }
        let mut have: HashSet<String> = to.iter().map(|p| p.address.to_lowercase()).collect(); have.insert(mine); let mut cc = vec![]; if g.on("all") { for p in who("to").into_iter().chain(who("cc")) { if have.insert(p.address.to_lowercase()) { cc.push(p); } } }
        let mut refs: Vec<&str> = vec![]; for r in text(m, "refs").split_whitespace().chain(text(m, "msgid").split_whitespace()) { if !refs.contains(&r) { refs.push(r); } }
        let quoted = words.lines().map(|l| if l.starts_with('>') { format!(">{l}") } else { format!("> {l}") }).collect::<Vec<_>>().join("\n");
        Ok(json!({"account": int(&a, "id"), "to": shown(&to), "cc": shown(&cc), "subject": format!("Re: {subject}"), "files": [], "reply_id": id, "reply_msgid": text(m, "msgid"), "refs": refs.join(" "), "text": format!("{sign}\n\nOn {when}, {from} wrote:\n{quoted}")}))
    }
    fn send(&self, p: &Value) -> Res<Value> {
        let d = &p["draft"]; let delay = p["delay"].as_f64().unwrap_or(UNDO_SECONDS).clamp(0., 86400. * 365.);
        let a = match self.store.one("select * from accounts where id=?", &[&d["account"].as_i64().unwrap_or(0)])? { Some(a) => Some(a), None => self.store.one("select * from accounts order by id limit 1", &[])? }; let Some(a) = a else { return refused("Set up an account first.") };
        let field = |h: &str| d[h].as_str().unwrap_or("").to_string(); let to: Vec<Person> = ["to", "cc", "bcc"].iter().flat_map(|h| people(&field(h))).collect(); if to.is_empty() { return refused("Say who it is for."); }
        // each one that was written has to be an address, also those nothing could be made of
        let given: usize = ["to", "cc", "bcc"].iter().map(|h| { let (mut q, mut n, mut some) = (false, 0, false); for c in field(h).chars() { match c { '"' => q = !q, ',' | ';' if !q => { n += usize::from(some); some = false; } c if !c.is_whitespace() => some = true, _ => {} } } n + usize::from(some) }).sum();
        let bad = to.iter().find(|p| !full(&p.address)); if bad.is_some() || given > to.len() { return refused(format!("{} is not a full email address.", bad.map_or("One of the addresses", |p| &p.address))); }
        let mut size = 0; for f in d["files"].as_array().into_iter().flatten().filter_map(Value::as_str).map(Path::new) { match f.metadata() { Ok(m) if m.is_file() => size += m.len(), _ => return refused(format!("The attachment {} is not there any more.", f.file_name().unwrap_or_default().to_string_lossy())) } }
        if size > 24 << 20 { return refused("The attachments are larger than 24 MB together, most servers do not take that."); }
        let i = self.store.run("insert into outbox(account,draft,due) values(?,?,?)", &[&int(&a, "id"), &d.to_string(), &(now() + delay)])?; self.post.ring(); Ok(json!({"id": i, "delay": delay}))
    }
    fn unsend(&self, g: &Given) -> Res<Value> {
        let i = g.id("id")?; let d = self.store.db(); let Some(o) = d.one("select * from outbox where id=? and state!='sending'", &[&i])? else { return refused("It has already been sent.") };
        d.run("delete from outbox where id=?", &[&i])?; Ok(serde_json::from_str(text(&o, "draft")).unwrap_or_default())
    }
    fn drafted(rows: Vec<Row>) -> Value { rows.into_iter().map(|mut r| { let d = serde_json::from_str(text(&r, "draft")).unwrap_or_default(); r.insert("draft".into(), d); Value::Object(r) }).collect() }
    fn save_draft(&self, g: &Given) -> Res<Value> {
        let mut d = g.0["draft"].clone(); if !d.is_object() { return refused("draft is missing."); } let i = g.int("id").filter(|&i| i != 0).or(d["draft"].as_i64());
        let i = self.store.together(|t| { let i = t.run("insert or replace into drafts(id,draft,changed) values(?,?,?)", &[&i, &"{}", &(now() as i64)])?; d["draft"] = i.into(); t.run("update drafts set draft=? where id=?", &[&d.to_string(), &i])?; Ok(i) })?;
        self.tell(&json!({"event": "drafts"}), "mail"); Ok(json!({"id": i}))
    }
    fn people(&self, g: &Given) -> Res<Value> {
        let q: String = g.need("query")?.chars().flat_map(|c| if "%_\\".contains(c) { vec!['\\', c] } else { vec![c] }).collect(); let q = format!("%{q}%");
        Ok(json!(self.store.all("select sender as name, address, count(*) as n from messages where (sender like ? escape '\\' or address like ? escape '\\') and address!='' group by address collate nocase order by n desc limit ?", &[&q, &q, &g.int("limit").unwrap_or(8)])?))
    }

    pub fn ask(self: &Arc<Self>, method: &str, p: &Value) -> Res<Value> {
        let g = &Given(p);
        match method {
            "accounts" => self.accounts(g), "discover" => Ok(discover(g.need("address")?.trim())?.map_or(Value::Null, |s| s.json())), "add_account" => self.add_account(g), "set_password" => self.set_password(g), "edit_account" => self.edit_account(g), "remove_account" => self.remove_account(g),
            "mailboxes" => self.mailboxes(), "list" => self.list(g), "search" => self.search(g), "get" => self.get(g), "thread" => self.thread(g), "save_attachment" => self.save_attachment(g),
            "trust_pictures" => { self.store.run("insert or ignore into pictures values(?)", &[&g.need("address")?])?; Ok(Value::Null) }
            "flag" => self.flag(g), "move" => self.moved(g), "delete" => self.delete(g),
            "check" => { for w in hold(&self.workers).values() { w.round.store(true, SeqCst); w.bell.ring(); } Ok(Value::Null) }
            "rules" => self.rules(), "try_rule" => self.try_rule(g), "add_rule" => self.add_rule(g), "edit_rule" => self.edit_rule(g), "remove_rule" => self.remove_rule(g), "empty" => self.empty(g), "mail_settings" => self.mail_settings(g),
            "reply" => self.reply(g), "send" => self.send(p), "unsend" => self.unsend(g), "outbox" => Ok(Self::drafted(self.store.all("select * from outbox order by id", &[])?)),
            "save_draft" => self.save_draft(g), "drafts" => Ok(Self::drafted(self.store.all("select id,changed,draft from drafts order by changed desc", &[])?)), "delete_draft" => { self.store.run("delete from drafts where id=?", &[&g.id("id")?])?; self.tell(&json!({"event": "drafts"}), "mail"); Ok(Value::Null) }
            "show" => { self.open_mail(if let Some(m) = g.int("message") { vec!["--message".into(), m.to_string()] } else if let Some(m) = g.text("mailto") { vec!["--mailto".into(), m.into()] } else if let Some(q) = g.text("search") { vec!["--search".into(), q.into()] } else { vec![] }); Ok(Value::Null) }
            "people" => self.people(g), "help" => Ok(Value::Object(HELP.iter().map(|(k, v)| ((*k).to_string(), json!(v))).collect::<Map<_, _>>())),
            m if m.starts_with("cal_") => self.book()?.ask(m, p), _ => refused(format!("There is no method {method}.")),
        }
    }

    /// One program that asks, until it hangs up.
    pub fn serve(self: Arc<Self>, c: UnixStream) {
        static COUNT: std::sync::atomic::AtomicU64 = std::sync::atomic::AtomicU64::new(0); let id = COUNT.fetch_add(1, SeqCst);
        // one that reads no more does not hold up the others for long
        let _ = c.set_write_timeout(Some(Duration::from_secs(10))); let Ok(w) = c.try_clone() else { return }; let to = Arc::new(Mutex::new(w)); let mut from = BufReader::new(c);
        loop {
            let mut l = vec![]; match (&mut from).take(LONGEST).read_until(b'\n', &mut l) { Ok(n) if n > 0 => {} _ => break }
            let Ok(q) = serde_json::from_slice::<Value>(&l) else { break }; let (i, Some(method)) = (q["id"].clone(), q["method"].as_str().map(str::to_string)) else { break }; let p = if q["params"].is_object() { q["params"].clone() } else { json!({}) };
            if method == "subscribe" {
                let app = match &p["app"] { Value::Bool(true) => "mail".into(), Value::String(s) => s.clone(), _ => String::new() }; let Ok(t) = hold(&to).try_clone() else { break };
                if hold(&to).write_all((json!({"id": i, "result": true}).to_string() + "\n").as_bytes()).is_err() { break; }
                let mut c = hold(&self.clients); c.retain(|c| c.id != id); c.push(Arc::new(Client { to: Mutex::new(t), app, id })); continue;
            }
            // each on its own, a slow server does not hold up the list
            let (s, to) = (self.clone(), to.clone());
            std::thread::spawn(move || {
                let r = match s.ask(&method, &p) { Ok(r) => json!({"id": i, "result": r}), Err(No::Refused(e)) => json!({"id": i, "error": e}), Err(e) => { log(&format!("{method}: {e}")); json!({"id": i, "error": "Something went wrong in the mail service."}) } };
                let _ = hold(&to).write_all((r.to_string() + "\n").as_bytes());
            });
        }
        hold(&self.clients).retain(|c| c.id != id);
    }
}

/// What was typed into the search made into a question for the index, and the rest of it for the table.
fn asked(t: &str) -> (String, String) {
    static WORD: LazyLock<Regex> = LazyLock::new(|| Regex::new(r#"(?:([A-Za-z0-9_]+):)?(?:"([^"]*)"|(\S+))"#).expect("fixed")); let (mut m, mut extra) = (vec![], String::new());
    for c in WORD.captures_iter(t) {
        let field = c.get(1).map_or(String::new(), |f| f.as_str().to_lowercase()); let whole = c.get(2).map(|w| w.as_str()).filter(|w| !w.is_empty()); let mut w = whole.or(c.get(3).map(|w| w.as_str())).unwrap_or("").to_string();
        match (field.as_str(), w.to_lowercase().as_str()) { ("is", "unread") => { extra += " and m.seen=0"; continue; } ("is", "flagged") => { extra += " and m.flagged=1"; continue; } ("has", "attachment") => { extra += " and m.files>0"; continue; } _ => {} }
        let column = match field.as_str() { "from" => "sender:", "to" => "recipients:", "subject" => "subject:", "" => "", f => { w = format!("{f} {w}"); "" } };
        let w = w.split(|c: char| !(c.is_alphanumeric() || c == '_')).filter(|w| !w.is_empty()).collect::<Vec<_>>().join(" "); if !w.is_empty() { m.push(format!("{column}\"{w}\"{}", if whole.is_some() { "" } else { "*" })); }
    }
    (m.join(" AND "), extra)
}

/// A question from another program of ours, over the socket.
pub fn call(method: &str, params: &Value) -> std::io::Result<Result<Value, String>> {
    let mut s = UnixStream::connect(socket_path())?; s.write_all((json!({"id": 1, "method": method, "params": params}).to_string() + "\n").as_bytes())?; let mut l = String::new(); BufReader::new(s).read_line(&mut l)?;
    let mut r: Value = serde_json::from_str(&l)?; Ok(match r["error"].as_str() { Some(e) => Err(e.to_string()), None => Ok(r["result"].take()) })
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn searches() {
        assert_eq!(asked("from:jürgen is:unread \"two words\" x"), ("sender:\"jürgen\"* AND \"two words\" AND \"x\"*".into(), " and m.seen=0".into())); assert_eq!(asked("\" * ( - :"), (String::new(), String::new())); assert_eq!(asked("re:zebra").0, "\"re zebra\"*");
    }
    #[test]
    fn addresses() { assert!(full("a@b.c") && !full("a@b") && !full("@b.c") && !full("a@b.") && !full("a@b@c.d") && !full("a b@c.d")); }
}
