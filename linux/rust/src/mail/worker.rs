// One account's connection: brings its mailboxes up to date, and does on the server what the person did here
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{Bell, No, Res, accounts::password_of, hold, imap::{self, Imap, Say::{Name, Word}, flags, listed, number, readable}, log, now, rules::leave_alone, service::Service, store::{Ask, Flags, Row, add_header, int, noted, text}};
use jiff::{Timestamp, tz::TimeZone};
use serde_json::{Value, json};
use std::collections::{HashMap, HashSet, VecDeque};
use std::net::{Shutdown, TcpStream};
use std::sync::{Arc, Mutex, atomic::{AtomicBool, Ordering::SeqCst}, mpsc::Sender};
use std::time::{Duration, Instant};

/// Of a mailbox seen for the first time, the newest
const FIRST_HEADERS: usize = 2000;
const FIRST_BODIES: i64 = 400;
/// What is bigger is fetched when it is opened
const LARGEST_AHEAD: i64 = 4 << 20;
const ROLES: [(&str, &str); 7] = [("\\sent", "sent"), ("\\drafts", "drafts"), ("\\trash", "trash"), ("\\junk", "junk"), ("\\archive", "archive"), ("\\all", "all"), ("\\flagged", "flagged")];
fn guess(name: &str) -> Option<&'static str> {
    Some(match name { "sent" | "sent items" | "sent messages" | "sent mail" => "sent", "drafts" => "drafts", "trash" | "deleted messages" | "deleted items" | "bin" => "trash", "junk" | "spam" | "junk e-mail" | "bulk mail" => "junk", "archive" => "archive", _ => return None })
}
pub fn order(role: &str) -> i32 { match role { "inbox" => 0, "sent" => 1, "drafts" => 2, "archive" => 3, "junk" => 5, "trash" => 6, "all" => 7, "flagged" => 8, _ => 4 } }

type Job = (i64, Sender<Res<()>>);
pub struct Worker {
    pub account: Row, pub bell: Bell, stop: AtomicBool, jobs: Mutex<VecDeque<Job>>, state: Mutex<(String, String)>,
    /// something came into the inbox, and: every mailbox is to be looked at
    news: AtomicBool, pub round: AtomicBool, watched: AtomicBool, lines: Mutex<[Option<TcpStream>; 2]>,
}
/// What only its thread has.
struct Line { imap: Imap, open: Option<String>, /// which numbers the open mailbox goes by
    valid: i64 }

pub fn connect(a: &Row, password: Option<&str>) -> Res<Imap> {
    let own; let p = match password { Some(p) => p, None => { own = password_of(int(a, "id"))?; &own } };
    Imap::open(text(a, "imap_host"), int(a, "imap_port") as u16, text(a, "login"), p)
}
pub fn boxes(s: &Service, account: i64) -> Res<Vec<Row>> {
    let mut b = s.store.all("select * from mailboxes where account=?", &[&account])?; b.sort_by(|a, b| (order(text(a, "role")), text(a, "name")).cmp(&(order(text(b, "role")), text(b, "name")))); Ok(b)
}
fn ids(args: &Value) -> Vec<i64> { args["ids"].as_array().into_iter().flatten().filter_map(Value::as_i64).collect() }

impl Worker {
    pub fn start(s: &Arc<Service>, account: Row) -> Arc<Worker> {
        let w = Arc::new(Worker { account, bell: Bell::default(), stop: false.into(), jobs: Mutex::default(), state: Mutex::new(("connecting".into(), String::new())), news: false.into(), round: true.into(), watched: false.into(), lines: Mutex::default() });
        let (me, s) = (w.clone(), s.clone()); std::thread::spawn(move || me.run(&s)); w
    }
    pub fn id(&self) -> i64 { int(&self.account, "id") }
    pub fn state(&self) -> (String, String) { hold(&self.state).clone() }
    /// Ends it for good. What it is doing on the line breaks off.
    pub fn end(&self) { self.stop.store(true, SeqCst); self.cut(); self.bell.ring(); }
    fn cut(&self) { for l in hold(&self.lines).iter_mut() { if let Some(l) = l.take() { let _ = l.shutdown(Shutdown::Both); } } }
    /// Asks for a message that is not here yet.
    pub fn want(&self, message: i64, done: Sender<Res<()>>) { hold(&self.jobs).push_back((message, done)); self.bell.ring(); }
    fn stopped(&self) -> bool { self.stop.load(SeqCst) }
    fn set_state(&self, s: &Service, state: &str, error: &str) {
        let new = (state.to_string(), error.to_string()); let mut old = hold(&self.state); if *old == new { return; } *old = new; drop(old);
        s.tell(&json!({"event": "state", "account": self.id(), "state": state, "error": error}), "mail");
    }

    fn run(self: Arc<Self>, s: &Arc<Service>) {
        let (mut line, mut fails, mut looked) = (None::<Line>, 0u32, 0f64);
        while !self.stopped() {
            self.bell.clear();
            let r = self.once(s, &mut line, &mut looked);
            if self.stopped() { break; }
            let wait = match r {
                Ok(()) => {
                    fails = 0; self.set_state(s, "ready", "");
                    if !self.watched.swap(true, SeqCst) { let (me, s) = (self.clone(), s.clone()); std::thread::spawn(move || { if let Err(e) = me.watch(&s) { log(&format!("{} watch ended: {e}", text(&me.account, "address"))); } hold(&me.lines)[1] = None; me.watched.store(false, SeqCst); me.bell.ring(); }); }
                    300
                }
                Err(No::Password) => { log(&format!("{} login refused", text(&self.account, "address"))); line = None; self.set_state(s, "password", "The server did not accept the password."); self.give_up(); 1800 }
                Err(e) => { log(&format!("{} {e}", text(&self.account, "address"))); line = None; fails += 1; self.set_state(s, "offline", &e.to_string()); self.give_up(); (5 * 2u64.pow(fails.min(6))).min(300) }
            };
            if self.rest(Duration::from_secs(wait)) { line = None; looked = 0.; fails = 0; }
        }
    }
    fn give_up(&self) { for (_, d) in hold(&self.jobs).drain(..) { let _ = d.send(Err(No::Refused("The message could not be loaded. Is the network there?".into()))); } }
    fn once(&self, s: &Arc<Service>, line: &mut Option<Line>, looked: &mut f64) -> Res<()> {
        if line.is_none() {
            self.set_state(s, "connecting", ""); let i = connect(&self.account, None)?; hold(&self.lines)[0] = i.tcp.try_clone().ok();
            let l = line.insert(Line { imap: i, open: None, valid: 0 }); self.round.store(true, SeqCst); self.folders(s, l)?;
        }
        let Some(l) = line else { return Ok(()) };
        self.errands(s, l)?; let mut all = boxes(s, self.id())?;
        // news from the inbox alone, or something the person did, does not mean a round through every mailbox
        let (news, round) = (self.news.swap(false, SeqCst), self.round.swap(false, SeqCst));
        if now() - *looked < 280. && !round { all.retain(|b| news && text(b, "role") == "inbox"); }
        else { self.set_state(s, "checking", ""); *looked = now(); }
        for b in all { if self.stopped() { return Ok(()); } self.sync(s, l, int(&b, "id"))?; self.errands(s, l)?; }
        if let Some(days) = s.junk_due(self.id()) { match self.old_junk(s, l, days) { Err(No::Server(e)) => { log(&format!("old junk stays: {e}")); l.open = None; s.junk_done(self.id(), 0)?; } r => r? } }
        Ok(())
    }
    /// Waits for something to do. After the computer slept both connections are dead without knowing it, so they begin anew: then it says true.
    fn rest(&self, d: Duration) -> bool {
        let end = Instant::now() + d;
        while let Some(left) = end.checked_duration_since(Instant::now()).filter(|l| !l.is_zero()) {
            let (wall, mono) = (now(), Instant::now());
            if self.bell.wait(left.min(Duration::from_secs(10))) { return false; }
            if now() - wall - mono.elapsed().as_secs_f64() > 20. { log(&format!("{} awake again", text(&self.account, "address"))); self.cut(); return true; }
        }
        false
    }
    /// A second connection that only waits for news in the inbox.
    fn watch(&self, _s: &Service) -> Res<()> {
        let mut c = connect(&self.account, None)?; hold(&self.lines)[1] = c.tcp.try_clone().ok();
        // without it the rounds have to do. It is not tried again each time
        if !c.able("IDLE") { while !self.stopped() { std::thread::sleep(Duration::from_secs(5)); } return Ok(()); }
        c.select("INBOX", true)?;
        // what came between the last look and now is not announced here
        self.news.store(true, SeqCst); self.bell.ring();
        while !self.stopped() {
            c.idle(Duration::from_secs(20 * 60), &mut |k| { if k.is_some_and(|k| ["EXISTS", "EXPUNGE", "FETCH"].contains(&k)) { self.news.store(true, SeqCst); self.bell.ring(); } !self.stopped() })?;
        }
        Ok(())
    }

    fn select(&self, l: &mut Line, raw: &str) -> Res<()> { if l.open.as_deref() != Some(raw) { l.open = None; l.valid = l.imap.select(raw, false)?.1; l.open = Some(raw.into()); } Ok(()) }
    fn folders(&self, s: &Service, l: &mut Line) -> Res<()> {
        let mut found = vec![];
        for (f, between, raw) in l.imap.ask(&[Word("LIST \"\" \"*\"")])?.iter().filter_map(listed) {
            if f.iter().any(|f| f == "\\noselect" || f == "\\nonexistent") { continue; }
            let name = readable(&raw); let role = if raw.eq_ignore_ascii_case("INBOX") { Some("inbox") } else { f.iter().find_map(|f| ROLES.iter().find(|(k, _)| k == f).map(|(_, r)| *r)) };
            found.push((raw, name, between, role));
        }
        let mut have: HashSet<&str> = found.iter().filter_map(|f| f.3).collect();
        for f in &mut found { let last = f.2.map_or(f.1.as_str(), |b| f.1.rsplit(b).next().unwrap_or("")).to_lowercase(); if f.3.is_none() && let Some(g) = guess(&last) && have.insert(g) { f.3 = Some(g); } }
        let gone: Vec<i64> = boxes(s, self.id())?.iter().filter(|b| !found.iter().any(|f| f.0 == text(b, "raw"))).map(|b| int(b, "id")).collect();
        s.store.together(|d| {
            for (raw, name, between, role) in &found {
                // Gmail's Starred, the flag says the same
                if *role == Some("flagged") { continue; }
                let shown = between.map_or(name.clone(), |b| name.replace(b, "/"));
                let shown = if *role == Some("inbox") { "Inbox" } else { ["[Gmail]/", "[Google Mail]/", "INBOX/"].iter().fold(shown.as_str(), |n, p| n.strip_prefix(p).unwrap_or(n)) };
                d.run("insert into mailboxes(account,raw,name,role) values(?,?,?,?) on conflict(account,raw) do update set name=excluded.name, role=excluded.role", &[&self.id(), raw, &shown, role])?;
            }
            for b in gone { empty(d, b)?; d.run("delete from mailboxes where id=?", &[&b])?; }
            Ok(())
        })
    }

    /// A mailbox brought up to date.
    fn sync(&self, s: &Arc<Service>, l: &mut Line, mailbox: i64) -> Res<()> {
        let Some(b) = s.store.one("select * from mailboxes where id=?", &[&mailbox])? else { return Ok(()) }; let (raw, inbox) = (text(&b, "raw"), text(&b, "role") == "inbox");
        // opened again each time: of a mailbox that is already open, STATUS and FETCH tell what was there before the news
        l.open = None; let (count, valid, mut next) = l.imap.select(raw, false)?; l.open = Some(raw.into()); l.valid = valid;
        if count > 0 && next == 0 { next = l.imap.fetch("*", "(UID)")?.iter().map(|f| number("UID", &f.text)).max().unwrap_or(0) + 1; }
        let same = valid == int(&b, "uidvalidity"); let first = int(&b, "synced") == 0 || !same; let was = if same { int(&b, "uidnext") } else { 0 };
        if !same { s.store.together(|d| empty(d, mailbox))?; }
        let mut changed = false;
        // what was here before: read or deleted elsewhere
        let low = s.store.one("select min(uid) as low from messages where mailbox=?", &[&mailbox])?.map_or(0, |r| int(&r, "low"));
        let there: Option<HashMap<i64, Flags>> = if count == 0 { Some(HashMap::new()) } else if low > 0 { Some(l.imap.fetch(&format!("{low}:*"), "(UID FLAGS)")?.iter().map(|f| (number("UID", &f.text), flags(&f.text))).collect()) } else { None };
        if let Some(there) = there {
            changed |= s.store.together(|d| {
                let busy: HashSet<i64> = d.all("select args from work where account=?", &[&self.id()])?.iter().flat_map(|w| ids(&serde_json::from_str(text(w, "args")).unwrap_or_default())).collect(); let mut any = false;
                for m in d.all("select id,uid,seen,flagged,answered from messages where mailbox=?", &[&mailbox])? {
                    let i = int(&m, "id"); if busy.contains(&i) { continue; }
                    match there.get(&int(&m, "uid")) {
                        None => { d.forget(&[i])?; any = true; }
                        Some(f) => if *f != (Flags { seen: int(&m, "seen") != 0, flagged: int(&m, "flagged") != 0, answered: int(&m, "answered") != 0 }) { d.run("update messages set seen=?,flagged=?,answered=? where id=?", &[&f.seen, &f.flagged, &f.answered, &i])?; any = true; }
                    }
                }
                Ok(any)
            })?;
        }
        // what is new
        if count > 0 && next != was {
            let want = if was > 0 { Some(was) } else {
                let mut u = Self::numbers(l, "ALL")?; u.sort_unstable(); u.get(u.len().saturating_sub(FIRST_HEADERS)).copied()
            };
            if let Some(from) = want {
                let rows = l.imap.fetch(&format!("{from}:*"), "(UID FLAGS RFC822.SIZE BODY.PEEK[HEADER])")?;
                let any = s.store.together(|d| {
                    let mut any = false;
                    for r in &rows {
                        let (uid, f) = (number("UID", &r.text), flags(&r.text)); let Some(h) = r.data.first() else { continue }; if uid < was || uid == 0 { continue; }
                        next = next.max(uid + 1); any = true; let i = add_header(d, self.id(), mailbox, uid, f, number("RFC822.SIZE", &r.text), h)?;
                        if !first { d.run("update messages set came=?, fresh=? where id=?", &[&(now() as i64), &(inbox && !f.seen), &i])?; }
                    }
                    Ok(any)
                })?;
                changed |= any;
            }
        }
        s.store.run("update mailboxes set uidvalidity=?, uidnext=?, synced=1 where id=?", &[&valid, &next, &mailbox])?;
        if changed { s.tell(&json!({"event": "changed", "mailbox": mailbox}), "mail"); }
        self.bodies(s, l, mailbox, raw)?;
        if inbox { s.arrived(self.id(), mailbox)?; }
        Ok(())
    }
    fn bodies(&self, s: &Arc<Service>, l: &mut Line, mailbox: i64, raw: &str) -> Res<()> {
        let mut todo = s.store.all("select id,uid,size,body from messages where mailbox=? order by date desc limit ?", &[&mailbox, &FIRST_BODIES])?; todo.retain(|m| int(m, "body") == 0 && int(m, "size") <= LARGEST_AHEAD);
        for some in todo.chunks(20) {
            if self.stopped() { return Ok(()); }
            let at: HashMap<i64, i64> = some.iter().map(|m| (int(m, "uid"), int(m, "id"))).collect(); self.select(l, raw)?;
            let list = some.iter().map(|m| int(m, "uid").to_string()).collect::<Vec<_>>().join(",");
            for f in l.imap.fetch(&list, "(UID BODY.PEEK[])")? { if let (Some(b), Some(i)) = (f.data.first(), at.get(&number("UID", &f.text))) { s.store.add_body(*i, b)?; } }
            s.tell(&json!({"event": "changed", "mailbox": mailbox}), "mail"); self.errands(s, l)?;
        }
        Ok(())
    }
    fn fetch_one(&self, s: &Service, l: &mut Line, i: i64) -> Res<()> {
        let Some(m) = s.store.one("select m.uid, b.raw from messages m join mailboxes b on b.id=m.mailbox where m.id=?", &[&i])? else { return super::refused("That message is gone.") };
        self.select(l, text(&m, "raw"))?;
        for f in l.imap.fetch(&int(&m, "uid").to_string(), "(UID BODY.PEEK[])")? { if let Some(b) = f.data.first() { return s.store.add_body(i, b); } }
        super::refused("The server no longer has that message.")
    }
    /// What the person did, carried out on the server in order.
    fn errands(&self, s: &Arc<Service>, l: &mut Line) -> Res<()> {
        loop {
            let Some((i, done)) = hold(&self.jobs).pop_front() else { break };
            match self.fetch_one(s, l, i) { r @ (Ok(()) | Err(No::Refused(_))) => { let _ = done.send(r); } Err(e) => { let _ = done.send(super::refused("The message could not be loaded. Is the network there?")); return Err(e); } }
        }
        while let Some(w) = s.store.one("select * from work where account=? order by id limit 1", &[&self.id()])? {
            let args: Value = serde_json::from_str(text(&w, "args")).unwrap_or_default();
            match self.carry_out(s, l, text(&w, "what"), &args) {
                Err(No::Server(e)) => {
                    log(&format!("refused by the server: {} {e}", text(&w, "what"))); l.open = None;
                    // not done there, so not done here either
                    s.store.together(|d| { for i in ids(&args) { d.run("update messages set hidden=0 where id=?", &[&i])?; } Ok(()) })?;
                    s.tell(&json!({"event": "problem", "account": self.id(), "text": "The server refused a change, it was taken back."}), "mail");
                }
                r => r?,
            }
            s.store.run("delete from work where id=?", &[&int(&w, "id")])?;
        }
        Ok(())
    }
    fn delete_there(l: &mut Line, uids: &str) -> Res<()> {
        l.imap.ask(&[Word(&format!("UID STORE {uids} +FLAGS.SILENT (\\Deleted)"))])?;
        // without UIDPLUS a plain EXPUNGE would also take what another program marked
        if l.imap.able("UIDPLUS") { l.imap.ask(&[Word(&format!("UID EXPUNGE {uids}"))])?; } Ok(())
    }
    fn numbers(l: &mut Line, what: &str) -> Res<Vec<i64>> { Ok(l.imap.ask(&[Word(&format!("UID SEARCH {what}"))])?.iter().filter_map(|a| a.text.strip_prefix("SEARCH")).flat_map(|t| t.split(' ').filter_map(|n| n.parse().ok()).collect::<Vec<i64>>()).collect()) }
    /// Deletes for good what the server got more than so many days ago, except what came into Junk later than that.
    fn old_junk(&self, s: &Arc<Service>, l: &mut Line, days: i64) -> Res<()> {
        let mut n = 0; let since = now() as i64 - days * 86400;
        for b in boxes(s, self.id())?.iter().filter(|b| text(b, "role") == "junk") {
            let id = int(b, "id"); self.select(l, text(b, "raw"))?; if l.valid != int(b, "uidvalidity") { return Ok(()); }
            let day = TimeZone::UTC.to_datetime(Timestamp::from_second(since).unwrap_or(Timestamp::UNIX_EPOCH)); let day = format!("{}-{}-{}", day.day(), ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"][day.month() as usize - 1], day.year());
            let later: HashSet<i64> = s.store.all("select uid from messages where mailbox=? and (came>? or hidden=1)", &[&id, &since])?.iter().map(|m| int(m, "uid")).collect(); let old: Vec<i64> = Self::numbers(l, &format!("BEFORE {day}"))?.into_iter().filter(|u| !later.contains(u)).collect(); n += old.len();
            for some in old.chunks(200) { Self::delete_there(l, &some.iter().map(i64::to_string).collect::<Vec<_>>().join(","))?; self.forget(s, id, some)?; }
        }
        if n > 0 { s.tell(&json!({"event": "changed"}), "mail"); } s.junk_done(self.id(), n)
    }
    fn forget(&self, s: &Service, mailbox: i64, uids: &[i64]) -> Res<()> { s.store.together(|d| { for u in uids { if let Some(m) = d.one("select id from messages where mailbox=? and uid=?", &[&mailbox, u])? { d.forget(&[int(&m, "id")])?; } } Ok(()) }) }
    fn carry_out(&self, s: &Arc<Service>, l: &mut Line, what: &str, args: &Value) -> Res<()> {
        if what == "empty" {
            let id = args["mailbox"].as_i64().unwrap_or(0); let Some(b) = s.store.one("select raw from mailboxes where id=? and role in ('junk','trash')", &[&id])? else { return Ok(()) }; self.select(l, text(&b, "raw"))?;
            // numbered anew meanwhile: these are other messages now
            if Some(l.valid) != args["valid"].as_i64() { return Ok(()); } let upto = args["upto"].as_i64().unwrap_or(0); if upto < 1 { return Ok(()); }
            for some in Self::numbers(l, &format!("UID 1:{upto}"))?.into_iter().filter(|u| *u <= upto).collect::<Vec<_>>().chunks(200) { Self::delete_there(l, &some.iter().map(i64::to_string).collect::<Vec<_>>().join(","))?; self.forget(s, id, some)?; }
            return Ok(());
        }
        let mut by: Vec<(i64, Vec<(i64, i64)>)> = vec![];
        for i in ids(args) {
            if let Some(m) = s.store.one("select id,uid,mailbox from messages where id=?", &[&i])? { let b = int(&m, "mailbox"); let e = (i, int(&m, "uid")); match by.iter_mut().find(|(x, _)| *x == b) { Some((_, v)) => v.push(e), None => by.push((b, vec![e])) } }
        }
        for (b, all) in by {
            let Some(from) = s.store.one("select * from mailboxes where id=?", &[&b])? else { continue };
            // a line of a command has an end, a thousand numbers would be too much for some servers
            for ms in all.chunks(200) {
                self.select(l, text(&from, "raw"))?;
                // numbered anew meanwhile: these are other messages now, and the next look at the mailbox sorts it out
                if l.valid != int(&from, "uidvalidity") { continue; } let uids = ms.iter().map(|m| m.1.to_string()).collect::<Vec<_>>().join(","); let here: Vec<i64> = ms.iter().map(|m| m.0).collect();
                match what {
                    "flag" => { let f = args["flag"].as_str().unwrap_or(""); if !["\\Seen", "\\Flagged", "\\Answered"].contains(&f) { continue; } l.imap.ask(&[Word(&format!("UID STORE {uids} {}FLAGS.SILENT ({f})", if args["on"].as_bool() == Some(true) { '+' } else { '-' }))])?; }
                    "delete" => { Self::delete_there(l, &uids)?; s.store.forget(&here)?; }
                    "move" => {
                        let Some(to) = s.store.one("select * from mailboxes where id=?", &[&args["to"].as_i64()])?.filter(|t| int(t, "id") != b) else { continue };
                        if l.imap.able("MOVE") { l.imap.ask(&[Word(&format!("UID MOVE {uids} ")), Name(text(&to, "raw"))])?; } else { l.imap.ask(&[Word(&format!("UID COPY {uids} ")), Name(text(&to, "raw"))])?; Self::delete_there(l, &uids)?; }
                        // put back by hand, so no rule takes it away again
                        if text(&to, "role") == "inbox" { s.store.together(|d| { for i in &here { leave_alone(d, *i)?; } Ok(()) })?; }
                        s.store.forget(&here)?;
                    }
                    _ => {}
                }
            }
        }
        if what == "move" && let Some(to) = args["to"].as_i64() { self.sync(s, l, to)?; }
        Ok(())
    }
}
fn empty(d: &rusqlite::Connection, mailbox: i64) -> Res<()> { let i: Vec<i64> = d.all("select id from messages where mailbox=?", &[&mailbox])?.iter().map(|r| int(r, "id")).collect(); d.forget(&i) }

/// Files a message that was sent, on a line of its own.
pub fn file_sent(s: &Arc<Service>, account: &Row, raw: &[u8]) {
    for n in 1..=5 {
        let r = (|| -> Res<()> { let mut c: imap::Imap = connect(account, None)?; if let Some(b) = boxes(s, int(account, "id"))?.iter().find(|b| text(b, "role") == "sent") { c.append(text(b, "raw"), "(\\Seen)", raw)?; } c.good_bye(); Ok(()) })();
        if noted("filing in Sent", r).is_some() { if let Some(w) = s.worker(int(account, "id")) { w.round.store(true, SeqCst); w.bell.ring(); } return; }
        std::thread::sleep(Duration::from_secs(20 * n));
    }
}
