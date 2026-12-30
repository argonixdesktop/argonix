// The calendars of one person: kept, repeated, announced in time, and changed. The mail service keeps them too
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use crate::assistant::HOME;
use crate::mail::{Bell, No, Res, accounts::{key_file, keep_password}, herald::open_app, hold, log, now, refused, service::{Given, Service, number}, store::{Ask, Row, Store, int, noted, text}};
use dav::{Dav, Not, SPACES, escape, join, path_of};
use ical::{Bad, DAY, Event, FAR, Line, Once, Part, When, Zone, local, moment_line, new_id, of, put_moment, rule_of, span, weekday, weekdays};
use serde_json::{Map, Value, json};
use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};
use std::sync::{Arc, Mutex};
use std::time::Duration;
use sync::{Feed, Tie};

pub mod dav;
pub mod ical;
pub mod sentence;
pub mod sync;

pub const COLOURS: [&str; 8] = ["#1badf8", "#63da38", "#ff9500", "#cc73e1", "#ff2968", "#a2845e", "#5856d6", "#00c7be"];
const SCHEMA: &str = "
create table if not exists cal_servers(account integer primary key, home text, inbox int default 0, mine text default '', url text default '');
create table if not exists calendars(id integer primary key, account int, url text, name text, colour text, ctag text default '', token text default '', readonly int default 0,
  shown int default 1, place int default 0, synced int default 0, feed text default '', etag text default '', renamed int default 0);
create table if not exists items(id integer primary key, calendar int, href text, etag text default '', uid text, data text, first int, last int, ahead int, words text,
  dirty int default 0, gone int default 0, rev int default 0);
create unique index if not exists by_href on items(calendar, href);
create index if not exists by_time on items(calendar, first);
create table if not exists settings(key text primary key, value text);";
const EVERY: &str = "select * from calendars order by account,place,id";
/// What is read of a file
const LARGEST: u64 = 32 << 20;

impl From<Bad> for No { fn from(b: Bad) -> Self { No::Broken(format!("an event: {}", b.0)) } }
impl From<Bad> for Not { fn from(b: Bad) -> Self { Not::Other(b.into()) } }
pub fn is_colour(t: &str) -> bool { t.len() == 7 && t.starts_with('#') && t[1..].bytes().all(|c| c.is_ascii_hexdigit()) }

// --- what is written in an event

fn people(e: &Part) -> Vec<Value> {
    e.every("ATTENDEE").map(|l| json!({"name": l.called(), "address": l.address(), "status": l.param("PARTSTAT").unwrap_or("NEEDS-ACTION").to_uppercase(), "room": l.param("CUTYPE").is_some_and(|c| c.eq_ignore_ascii_case("ROOM") || c.eq_ignore_ascii_case("RESOURCE")), "optional": l.param("ROLE") == Some("OPT-PARTICIPANT")})).collect()
}
/// The status of the one who sits here.
fn mine_of(e: &Part, me: &HashSet<String>) -> Option<String> { e.every("ATTENDEE").find(|l| me.contains(&l.address().to_lowercase())).map(|l| l.param("PARTSTAT").unwrap_or("NEEDS-ACTION").to_uppercase()) }
/// Minutes before the beginning, for those that show something.
fn alarms_of(e: &Part, start: &When, long: i64) -> Vec<i64> {
    let shows = |a: &Part| ["DISPLAY", "AUDIO"].contains(&&a.value("ACTION").to_uppercase()[..]);
    // Apple marks the ones that are off with a year long ago
    let one = |t: &Line| { if t.value.starts_with("1976") { return None; } if t.param("VALUE") == Some("DATE-TIME") || t.value.as_bytes().get(8) == Some(&b'T') { return Some((start.stamp() - ical::moment(t, None).ok()?.stamp()) / 60); } Some(-(ical::length(&t.value).ok()? + if t.param("RELATED") == Some("END") { long } else { 0 }) / 60) };
    e.inside("VALARM").filter(|a| shows(a)).filter_map(|a| one(a.get("TRIGGER")?)).collect::<BTreeSet<_>>().into_iter().collect()
}
fn title_of(e: &Part) -> String { let t = e.text("SUMMARY"); if t.is_empty() { "New Event".into() } else { t } }
fn first_line(e: &Part, n: &str) -> String { e.text(n).split('\n').next().unwrap_or("").to_string() }
const NAMES: [&str; 7] = ["Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"];
/// How it repeats, for the editor. "other" says that there is more to it than the editor knows.
fn repeat_of(e: &Event, start: &When) -> Value {
    let Some(l) = e.main.and_then(|m| e.part(m).get("RRULE")) else { return Value::Null }; let r = rule_of(&l.value); let wd = weekdays(&r); let freq = of(&r, "FREQ").unwrap_or(""); let days: Vec<i64> = wd.iter().filter(|w| w.0 == 0).map(|w| w.1).collect(); let n = of(&r, "INTERVAL").and_then(|n| n.parse::<i64>().ok()).unwrap_or(1);
    let until = of(&r, "UNTIL").and_then(|u| Some(ical::moment(&Line::new("UNTIL", u), None).ok()?.stamp())); let (one, many) = match freq { "DAILY" => ("day", "days"), "WEEKLY" => ("week", "weeks"), "MONTHLY" => ("month", "months"), "YEARLY" => ("year", "years"), _ => ("time", "times") };
    let d = start.date(); let same = |k: &str, n: i8| of(&r, k).is_some_and(|v| v == n.to_string());
    let extra = r.iter().any(|(k, _)| match &k[..] { "FREQ" | "INTERVAL" | "BYDAY" | "COUNT" | "UNTIL" | "WKST" => false, "BYMONTHDAY" => !same(k, d.day()), "BYMONTH" => !same(k, d.month()), _ => true });
    let mut t = if n == 1 { format!("Every {one}") } else { format!("Every {n} {many}") };
    if freq == "WEEKLY" && !days.is_empty() {
        let mut s = days.clone(); s.sort_unstable(); s.dedup(); let (last, before) = (s[s.len() - 1], &s[..s.len() - 1]); let name = |d: &i64| NAMES[*d as usize];
        if n == 1 && s == [0, 1, 2, 3, 4] { t = "Every weekday".into(); } else { t += &format!(" on {}{}{}", before.iter().map(name).collect::<Vec<_>>().join(", "), if before.is_empty() { "" } else { " and " }, name(&last)); }
    } else if let [(k, w)] = wd[..] && matches!(freq, "MONTHLY" | "YEARLY") { t += &format!(" on the {} {}", match k { 1 => "first", 2 => "second", 3 => "third", 4 => "fourth", 5 => "fifth", -1 => "last", _ => "every" }, NAMES[w as usize]); }
    json!({"freq": freq.to_lowercase(), "interval": n, "days": days, "count": of(&r, "COUNT").and_then(|c| c.parse::<i64>().ok()), "until": until, "rule": l.value, "other": one == "time" || extra || !wd.is_empty() && freq != "WEEKLY", "text": t})
}
/// A rule without its end.
fn endless(rule: &str) -> String { rule.split(';').filter(|p| !p.is_empty() && !p.starts_with("COUNT=") && !p.starts_with("UNTIL=")).collect::<Vec<_>>().join(";") }
fn rule_from(r: &Value, start: &When) -> Res<Option<String>> {
    if !r.is_object() { return Ok(None); } let rule = r["rule"].as_str().unwrap_or("");
    let mut t = if r["other"] == true && !rule.is_empty() { endless(rule) } else {
        let f = match r["freq"].as_str() { Some("daily") => "DAILY", Some("weekly") => "WEEKLY", Some("monthly") => "MONTHLY", Some("yearly") => "YEARLY", _ => return refused("It cannot repeat that way.") }; let mut t = format!("FREQ={f}");
        if let Some(n) = number(&r["interval"]).filter(|n| *n > 1) { t += &format!(";INTERVAL={n}"); }
        let days: BTreeSet<usize> = r["days"].as_array().into_iter().flatten().filter_map(number).filter_map(|d| usize::try_from(d).ok().filter(|d| *d < 7)).collect(); if f == "WEEKLY" && !days.is_empty() { t += &format!(";BYDAY={}", days.iter().map(|d| ical::DAYS[*d]).collect::<Vec<_>>().join(",")); } t
    };
    if let Some(n) = number(&r["count"]).filter(|n| *n != 0) { t += &format!(";COUNT={}", n.max(1)); }
    // to the end of the day that was chosen
    else if let Some(u) = number(&r["until"]).filter(|n| *n != 0) { let d = local().clock(u).date(); t += &format!(";UNTIL={}", match start { When::Day(_) => When::Day(d), When::At(_, z) => When::At(d.at(23, 59, 59, 0), z.clone()) }.key()); }
    Ok(Some(t))
}
fn there(s: &When) -> When { match s { When::Day(_) => s.clone(), When::At(..) => { let z = local(); When::At(z.clock(s.stamp()), z) } } }
fn when_text(s: &When, long: i64) -> String {
    let today = local().clock(now() as i64).date(); let a = there(s); let d = a.date(); let n = ical::between(today.at(0, 0, 0, 0), d.at(0, 0, 0, 0)) / DAY;
    let name = match n { 0 => "Today".into(), 1 => "Tomorrow".into(), -1 => "Yesterday".into(), 2..7 => NAMES[weekday(d) as usize].to_string(), _ => d.strftime(if d.year() == today.year() { "%a, %b %-d" } else { "%b %-d, %Y" }).to_string() };
    if a.whole() { let last = a.add(long - DAY).date(); return if last == d { name } else { format!("{name} – {}", last.strftime("%b %-d")) }; }
    let how = if clock24() { "%H:%M" } else { "%-I:%M %p" }; let t = |w: &When| w.wall().strftime(how).to_string(); format!("{name} {}{}", t(&a), if long > 0 { format!(" – {}", t(&a.add(long))) } else { String::new() })
}
/// Whether the person wants to read 15:00 and not 3:00 PM.
fn clock24() -> bool { let p = std::env::var_os("XDG_CONFIG_HOME").filter(|v| !v.is_empty()).map_or_else(|| HOME.join(".config"), Into::into).join(".GlobalPreferences.plist"); std::fs::read(p).is_ok_and(|b| is_on(&b, "AppleICUForce24HourTime")) }
/// Whether a property list says yes to this, in either of the two ways they are written.
fn is_on(b: &[u8], key: &str) -> bool {
    if !b.starts_with(b"bplist00") { return String::from_utf8_lossy(b).split_once(&format!("<key>{key}</key>")).is_some_and(|(_, r)| r.trim_start().starts_with("<true/>")); }
    fn n(b: &[u8], at: usize, size: usize) -> Option<usize> { b.get(at..at.checked_add(size)?)?.iter().try_fold(0usize, |n, &c| n.checked_mul(256)?.checked_add(c.into())) }
    (|| {
        let t = b.len().checked_sub(32)?; let (wide, small, top, table) = (b[t + 6] as usize, b[t + 7] as usize, n(b, t + 16, 8)?, n(b, t + 24, 8)?); let at = |i: usize| n(b, table.checked_add(i.checked_mul(wide)?)?, wide);
        // how many there are, and where they begin
        let many = |p: usize| { let c = (b.get(p)? & 15) as usize; if c < 15 { return Some((c, p + 1)); } let w = 1usize << (b.get(p + 1)? & 15).min(3); Some((n(b, p + 2, w)?, p + 2 + w)) };
        let d = at(top)?; if b.get(d)? >> 4 != 13 { return None; } let (c, from) = many(d)?; let of = |i: usize| at(n(b, from.checked_add(i.checked_mul(small)?)?, small)?);
        for i in 0..c.min(10_000) { let k = of(i)?; if b.get(k)? >> 4 == 5 { let (l, p) = many(k)?; if b.get(p..p.checked_add(l)?)? == key.as_bytes() { return Some(*b.get(of(c + i)?)? == 9); } } }
        None
    })().unwrap_or(false)
}

// --- keeping them

/// An event as it was before a change.
#[derive(Clone)]
struct Was { calendar: i64, data: String, uid: String }
struct Step { name: String, was: Vec<Was>, new: Vec<i64> }
pub struct Book {
    service: Arc<Service>, pub feed: Feed, ties: Mutex<BTreeMap<i64, Arc<Tie>>>, done: Mutex<Vec<Step>>, undone: Mutex<Vec<Step>>, fresh: Bell,
    /// which event a notification was about, by its number
    shown: Mutex<(i64, BTreeMap<i64, Option<(i64, String)>>)>, /// one change at a time
    changing: Mutex<()>,
}
struct Fields<'a> { f: &'a Map<String, Value>, address: String, name: String }
fn before(i: &Row) -> Was { Was { calendar: int(i, "calendar"), data: text(i, "data").into(), uid: text(i, "uid").into() } }
fn stamp_now() -> String { When::At(Zone::Utc.clock(now() as i64), Zone::Utc).key() }

impl Book {
    pub fn begin(service: Arc<Service>) -> Res<Arc<Book>> {
        service.store.db().execute_batch(SCHEMA)?;
        let b = Arc::new(Book { service, feed: Feed::default(), ties: Mutex::default(), done: Mutex::default(), undone: Mutex::default(), fresh: Bell::default(), shown: Mutex::default(), changing: Mutex::default() });
        for a in b.store().all("select * from accounts where enabled=1", &[])? { b.start(a); }
        let me = b.clone(); std::thread::spawn(move || Feed::run(&me)); let me = b.clone(); std::thread::spawn(move || me.alarms()); Ok(b)
    }
    pub fn store(&self) -> &Store { &self.service.store }
    fn start(self: &Arc<Self>, a: Row) { let i = int(&a, "id"); let t = Tie::start(self, a); if let Some(o) = hold(&self.ties).insert(i, t) { o.end(); } }
    fn tie(&self, i: i64) -> Option<Arc<Tie>> { hold(&self.ties).get(&i).cloned() }
    pub fn account_changed(self: &Arc<Self>, i: i64) -> Res<()> { let old = hold(&self.ties).remove(&i); if let Some(o) = old { o.end(); for _ in 0..100 { if Arc::strong_count(&o) == 1 { break; } std::thread::sleep(Duration::from_millis(50)); } } if let Some(a) = self.store().one("select * from accounts where id=? and enabled=1", &[&i])? { self.start(a); } Ok(()) }
    pub fn account_gone(&self, i: i64) -> Res<()> { for c in self.store().all("select id from calendars where account=?", &[&i])? { self.forget_calendar(int(&c, "id"))?; } self.store().run("delete from cal_servers where account=?", &[&i])?; self.tell(&json!({"event": "calendars"})); Ok(()) }
    pub fn forget_calendar(&self, i: i64) -> Res<()> { self.store().together(|d| { d.run("delete from items where calendar=?", &[&i])?; d.run("delete from calendars where id=?", &[&i])?; Ok(()) }) }
    pub fn open(&self) -> bool { self.service.listens("calendar") }
    pub fn tell(&self, e: &Value) { self.service.tell(e, "calendar"); }
    pub fn changed(&self) { self.fresh.ring(); self.tell(&json!({"event": "events"})); }
    pub fn count(&self) -> Res<usize> { Ok(self.store().one("select count(*) as n from calendars", &[])?.map_or(0, |r| int(&r, "n") as usize)) }
    fn setting(&self, k: &str) -> Option<Value> { let r = noted("settings", self.store().one("select value from settings where key=?", &[&k]))??; serde_json::from_str(text(&r, "value")).ok() }
    fn set(&self, k: &str, v: &Value) -> Res<()> { self.store().run("insert or replace into settings values(?,?)", &[&k, &v.to_string()])?; Ok(()) }
    fn mine(&self, account: i64) -> Res<HashSet<String>> {
        if account <= 0 { return Ok(HashSet::new()); } let a = self.store().one("select address,login from accounts where id=?", &[&account])?.unwrap_or_default(); let s = self.store().one("select mine from cal_servers where account=?", &[&account])?.unwrap_or_default();
        let more: Vec<String> = serde_json::from_str(text(&s, "mine")).unwrap_or_default(); Ok(more.into_iter().chain([text(&a, "address").to_string(), text(&a, "login").to_string()]).filter(|x| !x.is_empty()).map(|x| x.to_lowercase()).collect())
    }
    /// Keeps an event as it came. None when it is none.
    pub fn take(&self, calendar: i64, href: &str, data: &str, etag: &str, dirty: i64) -> Res<Option<i64>> {
        let facts = || -> Result<_, Bad> {
            let e = Event::read(data)?; let (first, last) = e.reach()?; let (mut ahead, mut words) = (None, vec![]);
            for v in e.all().map(|i| e.part(i)) {
                let (s, d) = span(v, &e.top)?; ahead = ahead.max(alarms_of(v, &s, d).into_iter().max().map(|m| m * 60));
                let who = v.every("ATTENDEE").map(|l| format!("{} {}", l.called(), l.address())).collect::<Vec<_>>().join(", "); words.extend([v.text("SUMMARY"), v.text("LOCATION"), v.text("DESCRIPTION").chars().take(4000).collect(), who].into_iter().filter(|w| !w.is_empty()));
            }
            Ok((e.any().value("UID").to_string(), first, last, ahead, words.join("\n")))
        };
        let (uid, first, last, ahead, words) = match facts() { Ok(f) => f, Err(e) => { log(&format!("an event that cannot be read: {}", e.0)); return Ok(None); } };
        let d = self.store().db();
        if let Some(o) = d.one("select id,dirty,gone from items where calendar=? and href=?", &[&calendar, &href])? {
            if (int(&o, "dirty") != 0 || int(&o, "gone") != 0) && dirty == 0 { return Ok(None); } let i = int(&o, "id");
            d.run("update items set etag=?,uid=?,data=?,first=?,last=?,ahead=?,words=?,dirty=?,rev=rev+1 where id=?", &[&etag, &uid, &data, &first, &last, &ahead, &words, &dirty, &i])?; return Ok(Some(i));
        }
        // it may have been taken away while this was on its way
        if d.one("select id from calendars where id=?", &[&calendar])?.is_none() { return Ok(None); }
        Ok(Some(d.run("insert into items(calendar,href,etag,uid,data,first,last,ahead,words,dirty) values(?,?,?,?,?,?,?,?,?,?)", &[&calendar, &href, &etag, &uid, &data, &first, &last, &ahead, &words, &dirty])?))
    }
    fn item(&self, i: i64) -> Res<Row> { self.store().one("select i.*,c.account,c.readonly,c.feed,c.url from items i join calendars c on c.id=i.calendar where i.id=? and i.gone=0", &[&i])?.ok_or_else(|| No::Refused("That event is gone.".into())) }
    pub fn title(&self, i: &Row) -> String { Event::read(text(i, "data")).map_or_else(|_| "An event".into(), |e| title_of(e.any())) }
    fn writable(&self, i: i64) -> Res<Row> {
        let Some(c) = self.store().one("select * from calendars where id=?", &[&i])? else { return refused("That calendar is gone.") };
        if int(&c, "readonly") != 0 || !text(&c, "feed").is_empty() { return refused(format!("“{}” can only be read.", text(&c, "name"))); } Ok(c)
    }
    /// Stores what was changed and has it brought to the server.
    fn keep(&self, calendar: i64, e: &Event, item: Option<&Row>) -> Res<i64> {
        let (data, c) = (e.text(), self.writable(calendar)?); let account = int(&c, "account"); let dirty = i64::from(account != 0);
        let i = if let Some(o) = item { self.take(calendar, text(o, "href"), &data, text(o, "etag"), dirty)? } else {
            let uid = e.any().value("UID"); let plain = !uid.is_empty() && uid.len() <= 120 && uid.bytes().all(|b| b.is_ascii_alphanumeric() || b"_.@-".contains(&b)); let name = if plain { uid.replace('@', "%40") } else { new_id()? };
            let href = if account == 0 { name } else { format!("{}/{name}.ics", text(&c, "url").trim_end_matches('/')) }; self.take(calendar, &href, &data, "", dirty)?
        };
        self.push(account); i.ok_or_else(|| No::Refused("The event could not be kept.".into()))
    }
    fn remove(&self, i: &Row) -> Res<()> { if int(i, "account") != 0 && !text(i, "etag").is_empty() { self.store().run("update items set gone=1,dirty=0,rev=rev+1 where id=?", &[&int(i, "id")])?; } else { self.store().run("delete from items where id=?", &[&int(i, "id")])?; } self.push(int(i, "account")); Ok(()) }
    fn push(&self, account: i64) { self.changed(); if let Some(t) = self.tie(account) { t.bell.ring(); } }

    // --- undo

    fn did(&self, name: &str, was: Vec<Was>, mut new: Vec<i64>) { let mut seen = HashSet::new(); new.retain(|i| seen.insert(*i)); let mut d = hold(&self.done); d.push(Step { name: name.into(), was, new }); let n = d.len(); if n > 50 { d.drain(..n - 50); } hold(&self.undone).clear(); }
    fn turn(&self, one: &Mutex<Vec<Step>>, other: &Mutex<Vec<Step>>) -> Res<Value> {
        let Some(step) = hold(one).pop() else { return refused("There is nothing to undo.") }; let (mut now, mut made) = (vec![], vec![]); for i in &step.new { now.extend(self.store().one("select i.*,c.account from items i join calendars c on c.id=i.calendar where i.id=? and gone=0", &[i])?); }
        let back = now.iter().map(before).collect(); let mut left = step.was;
        for r in &now { let b = before(r); if let Some(w) = left.iter().position(|w| (w.calendar, &w.uid) == (b.calendar, &b.uid)).map(|i| left.remove(i)) { made.push(self.keep(b.calendar, &Event::read(&w.data)?, Some(r))?); } else { self.remove(r)?; } }
        for w in left {
            // it may still wait to be deleted
            let old = self.store().one("select * from items where calendar=? and uid=?", &[&w.calendar, &w.uid])?; if let Some(o) = &old { self.store().run("update items set gone=0 where id=?", &[&int(o, "id")])?; }
            made.push(self.keep(w.calendar, &Event::read(&w.data)?, old.as_ref())?);
        }
        let out = json!({"name": step.name, "items": made}); hold(other).push(Step { name: step.name, was: back, new: made }); Ok(out)
    }

    // --- notices

    pub fn herald(&self, title: &str, body: &str, kind: &str, about: Option<(i64, String)>) { let n = { let mut s = hold(&self.shown); s.0 += 1; let n = s.0; s.1.insert(n, about); while s.1.len() > 300 { s.1.pop_first(); } n }; self.service.say(&format!("c{n}"), title, body, kind); }
    pub fn answered(self: &Arc<Self>, i: i64, action: &str) -> Res<()> {
        let about = hold(&self.shown).1.get(&i).cloned().flatten();
        match (action, about) {
            ("snooze", Some((i, k))) => { let mut z = self.setting("snoozed").and_then(|v| v.as_array().cloned()).unwrap_or_default(); z.push(json!([i, k, now() as i64 + 600])); let n = z.len(); self.set("snoozed", &json!(z[n.saturating_sub(50)..]))?; self.fresh.ring(); }
            ("accept" | "decline", Some((i, k))) => { self.ask("cal_reply", &json!({"item": i, "key": k, "status": if action == "accept" { "ACCEPTED" } else { "DECLINED" }}))?; }
            ("default", a) => self.show(a.map_or(vec![], |(i, k)| vec!["--event".into(), i.to_string(), k])), _ => {}
        }
        Ok(())
    }
    fn show(&self, args: Vec<String>) { if !self.service.show_in("calendar", &args) { open_app("Calendar", &args); } }
    pub fn invited(&self, ids: &[i64], account: i64) -> Res<()> {
        let me = self.mine(account)?;
        for i in ids {
            let Some(r) = self.store().one("select data,last from items where id=?", &[i])? else { continue }; if r.get("last").and_then(Value::as_i64).is_some_and(|l| l < now() as i64) { continue; }
            let Ok(e) = Event::read(text(&r, "data")) else { continue }; let a = e.any(); let Some(who) = a.get("ORGANIZER") else { continue }; let mark = Value::from(format!("{}{}", a.value("SEQUENCE"), a.value("DTSTART"))); let told = format!("told {i}");
            if mine_of(a, &me).as_deref() != Some("NEEDS-ACTION") || a.value("STATUS") == "CANCELLED" || self.setting(&told).as_ref() == Some(&mark) { continue; }
            self.set(&told, &mark)?; let k = if e.main.is_some() { String::new() } else { e.others[0].0.clone() }; let Ok(t) = e.at(&k) else { continue }; let name = if who.called().is_empty() { who.address() } else { who.called() };
            self.herald(&Some(a.text("SUMMARY")).filter(|t| !t.is_empty()).unwrap_or_else(|| "Invitation".into()), &format!("Invitation from {name} · {}", when_text(&t.start, t.long)), "invite", Some((*i, k)));
        }
        Ok(())
    }
    /// Says it in time, also when Calendar is closed. What came due while the computer slept is said when it wakes up.
    fn alarms(&self) {
        let t = now() as i64; let mut last = self.setting("alarmed").and_then(|v| v.as_i64()).unwrap_or(t).max(t - 12 * 3600); let (mut plan, mut until) = (vec![], 0); let mut kept = 0;
        loop {
            let r = (|| -> Res<f64> {
                let t = now() as i64; let news = self.fresh.wait(Duration::ZERO);
                if news || t >= until - 60 { self.fresh.clear(); until = t + 6 * 3600; plan = self.plan(last, until)?; }
                let (mut due, mut snoozed) = (plan.iter().filter(|p: &&(i64, i64, String)| last < p.0 && p.0 <= t).cloned().collect::<Vec<_>>(), self.setting("snoozed").and_then(|v| v.as_array().cloned()).unwrap_or_default()); let n = snoozed.len();
                snoozed.retain(|z| { let at = z[2].as_i64().unwrap_or(0); if at <= t { due.push((at, z[0].as_i64().unwrap_or(0), z[1].as_str().unwrap_or("").into())); } at > t }); if snoozed.len() < n { self.set("snoozed", &json!(snoozed))?; }
                if t != last { last = t; if !due.is_empty() || t >= kept + 60 { self.set("alarmed", &t.into())?; kept = t; } }
                for (_, i, k) in &due[due.len().saturating_sub(6)..] { self.remind(*i, k, t)?; }
                Ok((plan.iter().map(|p| p.0).filter(|p| *p > t).min().unwrap_or(t + 5) as f64 - now()).clamp(0.2, 5.))
            })();
            let wait = r.unwrap_or_else(|e| { log(&format!("alarms: {e}")); last = now() as i64 - 1; 30. }); std::thread::sleep(Duration::from_secs_f64(wait));
        }
    }
    fn plan(&self, lo: i64, hi: i64) -> Res<Vec<(i64, i64, String)>> {
        let mut out = BTreeSet::new(); let back = lo - 30 * DAY;
        for r in self.store().all("select i.id,i.data,i.ahead from items i join calendars c on c.id=i.calendar where c.shown=1 and i.gone=0 and i.ahead is not null and i.first-i.ahead<=? and (i.last is null or i.last>?)", &[&hi, &back])? {
            let ahead = int(&r, "ahead"); let Ok(e) = Event::read(text(&r, "data")) else { continue };
            for t in e.times(if ahead < 0 { back } else { lo }, hi + ahead.max(0)).unwrap_or_default() { let v = e.part(t.part); if v.value("STATUS") == "CANCELLED" { continue; } let s = t.start.stamp(); for m in alarms_of(v, &t.start, t.long) { let at = s - m * 60; if lo < at && at <= hi { out.insert((at, int(&r, "id"), t.key.clone())); } } }
        }
        Ok(out.into_iter().collect())
    }
    fn remind(&self, i: i64, k: &str, t: i64) -> Res<()> {
        let Some(r) = self.store().one("select data from items where id=? and gone=0", &[&i])? else { return Ok(()) }; let e = Event::read(text(&r, "data"))?; let Ok(o) = e.at(k) else { return Ok(()) }; let (a, b, v) = (o.start.stamp(), o.start.end(o.long), e.part(o.part));
        // nobody needs to hear of what is long over
        if b < t - 3600 && a < t - 3600 { return Ok(()); } let m = (a - t + 30).div_euclid(60); let s = |n: i64| if n == 1 { "" } else { "s" };
        let soon = match m { _ if o.start.whole() => String::new(), 0 => "Now".into(), 1..60 => format!("In {m} minute{}", s(m)), 60..180 => format!("In {} hour{}{}", m / 60, s(m / 60), if m % 60 > 0 { format!(" {} min", m % 60) } else { String::new() }), _ => String::new() };
        self.herald(&title_of(v), &[soon, when_text(&o.start, o.long), first_line(v, "LOCATION")].into_iter().filter(|t| !t.is_empty()).collect::<Vec<_>>().join(" · "), "event", Some((i, k.into()))); Ok(())
    }

    // --- what is shown

    fn usual(&self) -> Res<i64> {
        let can: Vec<Row> = self.store().all(EVERY, &[])?.into_iter().filter(|c| int(c, "readonly") == 0 && text(c, "feed").is_empty()).collect(); if let Some(u) = self.setting("usual").and_then(|v| v.as_i64()) && can.iter().any(|c| int(c, "id") == u) { return Ok(u); }
        let far: Vec<&Row> = can.iter().filter(|c| int(c, "account") > 0).collect(); let first = if far.is_empty() { can.iter().collect() } else { far };
        Ok(first.iter().find(|c| ["home", "calendar", "personal"].contains(&&text(c, "name").to_lowercase()[..]) || path_of(text(c, "url")).trim_end_matches('/').ends_with("/events")).or(first.first()).map_or(0, |c| int(c, "id")))
    }
    fn calendars(&self) -> Res<Value> {
        let s = self.store();
        s.together(|d| { if d.one("select id from calendars", &[])?.is_none() && d.one("select id from accounts where enabled=1", &[])?.is_none() { for (n, c) in [("Home", COLOURS[0]), ("Work", COLOURS[1])] { d.run("insert into calendars(account,url,name,colour,synced) values(0,'',?,?,1)", &[&n, &c])?; } } Ok(()) })?;
        let mut every = s.all("select id,account,name,colour,readonly,shown,feed,url from calendars order by account,place,id", &[])?; let usual = self.usual()?;
        for c in &mut every { let only = int(c, "readonly") != 0 || !text(c, "feed").is_empty(); let new = [("usual", json!(int(c, "id") == usual)), ("readonly", json!(i64::from(only))), ("invites", json!(int(c, "account") > 0))]; for (k, v) in new { c.insert(k.into(), v); } }
        let of = |i: i64| every.iter().filter(|c| int(c, "account") == i).cloned().collect::<Vec<_>>(); let mut out = vec![];
        for (i, n) in [(0, "On This Computer"), (-1, "Subscribed")] { let c = of(i); if !c.is_empty() { out.push(json!({"id": i, "name": n, "state": "ready", "error": "", "calendars": c})); } }
        let accounts = s.all("select id,address,provider from accounts where enabled=1 order by id", &[])?;
        for a in &accounts {
            let (i, p) = (int(a, "id"), text(a, "provider")); let (state, error) = self.tie(i).map_or(("off".into(), String::new()), |t| t.state()); let alone = matches!(p, "Gmail" | "iCloud") && accounts.iter().filter(|b| text(b, "provider") == p).count() == 1;
            out.push(json!({"id": i, "name": if alone { p } else { text(a, "address") }, "address": text(a, "address"), "provider": p, "state": state, "error": error, "calendars": of(i)}));
        }
        let last = |s: &Mutex<Vec<Step>>| hold(s).last().map(|s| s.name.clone()); Ok(json!({"accounts": out, "alert": self.setting("alert").unwrap_or(15.into()), "dayalert": self.setting("dayalert"), "undo": last(&self.done), "redo": last(&self.undone)}))
    }
    fn events(&self, start: i64, end: i64, all: bool) -> Res<Value> {
        if end.saturating_sub(start) > 800 * DAY { return refused("That is too long a time."); } let (start, end) = (start.clamp(-FAR, FAR), end.clamp(-FAR, FAR)); let mut own: HashMap<i64, HashSet<String>> = HashMap::new(); let declined = self.setting("declined") == Some(true.into()); let mut out: Vec<(i64, bool, i64, String, Value)> = vec![];
        for r in self.store().all(&format!("select i.id,i.data,i.calendar,c.account,c.colour,c.readonly,c.feed from items i join calendars c on c.id=i.calendar where {} and i.gone=0 and i.first<? and (i.last is null or i.last>?)", if all { "1" } else { "c.shown=1" }), &[&end, &start])? {
            let a = int(&r, "account"); if let std::collections::hash_map::Entry::Vacant(e) = own.entry(a) { e.insert(self.mine(a)?); }
            let (e, found) = match Event::read(text(&r, "data")).and_then(|e| { let t = e.times(start, end)?; Ok((e, t)) }) { Ok(x) => x, Err(x) => { log(&format!("event {}: {}", int(&r, "id"), x.0)); continue; } };
            for t in found {
                let v = e.part(t.part); let status = mine_of(v, &own[&a]).unwrap_or_default(); if status == "DECLINED" && !declined { continue; }
                let mut j = seen(&r, &e, &t); let (s, x) = (t.start.stamp(), t.start.end(t.long)); for (k, w) in [("status", json!(status)), ("off", json!(v.value("STATUS") == "CANCELLED")), ("readonly", json!(int(&r, "readonly") != 0 || !text(&r, "feed").is_empty())), ("free", json!(v.value("TRANSP") == "TRANSPARENT"))] { j[k] = w; }
                out.push((s, !t.start.whole(), s - x, title_of(v), j));
            }
        }
        out.sort_by(|a, b| (a.0, a.1, a.2, &a.3).cmp(&(b.0, b.1, b.2, &b.3))); Ok(out.into_iter().map(|o| o.4).collect())
    }
    fn get(&self, g: &Given) -> Res<Value> {
        let i = self.item(g.id("item")?)?; let key = g.text("key").unwrap_or(""); let e = Event::read(text(&i, "data"))?; let t = e.at(key)?; let v = e.part(t.part); let me = self.mine(int(&i, "account"))?; let boss = v.get("ORGANIZER");
        let zone = match &t.start { When::At(_, z) => z.name().filter(|z| local().name() != Some(z)).unwrap_or("").to_string(), When::Day(_) => String::new() }; let mut notes = v.text("DESCRIPTION");
        if notes.contains('<') { static BR: std::sync::LazyLock<regex_lite::Regex> = std::sync::LazyLock::new(|| regex_lite::Regex::new(r"(?i)<br\s*/?>").expect("fixed")); notes = BR.replace_all(&notes, "\n").into_owned(); }
        Ok(json!({"item": int(&i, "id"), "key": key, "calendar": int(&i, "calendar"), "title": v.text("SUMMARY"), "place": v.text("LOCATION"), "notes": notes, "url": v.value("URL"), "start": t.start.stamp(), "end": t.start.end(t.long), "allday": t.start.whole(), "zone": zone,
            "repeat": repeat_of(&e, &t.start), "repeats": e.repeats(), "alarms": alarms_of(v, &t.start, t.long), "people": people(v), "organiser": boss.map(|o| json!({"name": o.called(), "address": o.address()})), "mine": mine_of(v, &me).unwrap_or_default(),
            "guest": boss.is_some_and(|o| !me.contains(&o.address().to_lowercase())), "readonly": int(&i, "readonly") != 0 || !text(&i, "feed").is_empty(), "first": e.first_key() == key}))
    }
    /// Events with all these words, each at its next time or its last one.
    fn search(&self, query: &str, limit: usize) -> Res<Value> {
        let words: Vec<String> = query.to_lowercase().split_whitespace().map(str::to_string).collect(); if words.is_empty() { return Ok(json!([])); } let n = now() as i64; let year = 400 * DAY; let mut out: Vec<(bool, i64, Value)> = vec![]; let has = |t: &str| { let t = t.to_lowercase(); words.iter().all(|w| t.contains(w)) };
        for r in self.store().all("select i.id,i.data,i.words,i.calendar,i.last,c.colour from items i join calendars c on c.id=i.calendar where c.shown=1 and i.gone=0", &[])? {
            if !has(text(&r, "words")) { continue; } let Ok(e) = Event::read(text(&r, "data")) else { continue }; let last = r.get("last").and_then(Value::as_i64).unwrap_or(n); let mut near = e.times(n, n + year).unwrap_or_default(); if near.is_empty() { near = e.times(last - year, last + 1).unwrap_or_default(); }
            let said = |t: &Once| { let v = e.part(t.part); has(&[v.text("SUMMARY"), v.text("LOCATION"), v.text("DESCRIPTION"), v.every("ATTENDEE").map(|l| format!("{} {}", l.called(), l.address())).collect()].join(" ")) }; if near.iter().any(said) { near.retain(said); }
            let Some(t) = near.first().filter(|t| t.start.end(t.long) > n).or(near.last()) else { continue }; let mut j = seen(&r, &e, t); j["when"] = when_text(&t.start, t.long).into(); out.push((t.start.end(t.long) <= n, (t.start.stamp() - n).abs(), j));
        }
        out.sort_by_key(|o| (o.0, o.1)); Ok(out.into_iter().take(limit).map(|o| o.2).collect())
    }

    // --- changes

    /// Writes the fields that were given into the part `i` of an event.
    fn fill(&self, e: &mut Event, i: usize, s: &When, d: i64, g: &Fields, series: bool) -> Res<()> {
        let f = g.f; let given = |k: &str| f.get(k).and_then(Value::as_str); let main = e.main == Some(i);
        for (k, n) in [("title", "SUMMARY"), ("place", "LOCATION"), ("notes", "DESCRIPTION")] { if let Some(t) = given(k) && t != e.part(i).text(n) { e.change(i).put_or_drop(n, &ical::quote(t)); } }
        if f.contains_key("place") && let Some(w) = given("was_place") && e.part(i).text("LOCATION") != w { e.change(i).drop(&["X-APPLE-STRUCTURED-LOCATION"]); }
        if let Some(u) = given("url") { e.change(i).put_or_drop("URL", &u.chars().filter(|c| *c > ' ').collect::<String>()); }
        if let Some(a) = f.get("start").and_then(number) {
            let here = local(); let day = f.get("allday").and_then(Value::as_bool).unwrap_or(s.whole()); let b = f.get("end").and_then(number).unwrap_or(a.saturating_add(d)).max(a); let long;
            let to = if day { let first = here.clock(a).date(); let last = here.clock(if b > a { b - 1 } else { b }).date().max(first); long = ical::between(first.at(0, 0, 0, 0), last.at(0, 0, 0, 0)) + DAY; When::Day(first) }
                else { let z = match s { When::At(_, z) if z.name().is_some_and(|n| n != "UTC" || !e.repeats()) => z.clone(), _ => here }; long = b - a; When::At(z.clock(a), z) };
            let moved = ical::between(s.wall(), to.wall()); let kind = s.whole() != day;
            if moved != 0 || kind || long != d {
                let first = if series && main && e.repeats() {
                    let (s0, _) = span(e.part(i), &e.top)?; let wall = s0.wall().saturating_add(jiff::SignedDuration::from_secs(moved)); let first = match &to { When::Day(_) => When::Day(wall.date()), When::At(_, z) => When::At(wall, z.clone()) };
                    shift(e, i, moved, kind, &s0, &first)?; first
                } else { to };
                let p = e.change(i); put_moment(p, "DTSTART", &first); put_moment(p, "DTEND", &first.add(long)); p.drop(&["DURATION"]);
            }
        }
        let p = e.change(i);
        if let Some(a) = f.get("alarms") {
            p.parts.retain(|p| p.name != "VALARM" || !["DISPLAY", "AUDIO"].contains(&&p.value("ACTION").to_uppercase()[..])); let mut had = HashSet::new();
            for m in a.as_array().into_iter().flatten().filter_map(number).map(|m| m.clamp(-5_000_000, 5_000_000)).filter(|m| had.insert(*m)) { let mut q = Part::new("VALARM"); q.put("ACTION", "DISPLAY"); q.put("DESCRIPTION", "Reminder"); q.put("TRIGGER", &if m == 0 { "PT0S".into() } else { format!("{}PT{}M", if m > 0 { "-" } else { "" }, m.abs()) }); p.parts.push(q); }
        }
        if let Some(b) = f.get("free") { p.put("TRANSP", if *b == true { "TRANSPARENT" } else { "OPAQUE" }); }
        if let Some(w) = f.get("people") {
            let old: Vec<Line> = p.every("ATTENDEE").cloned().collect(); p.drop(&["ATTENDEE"]); let same = |a: &str, b: &str| a.to_lowercase() == b.to_lowercase(); let named = |l: Line, n: &str| if n.is_empty() { l } else { l.with("CN", ical::safe_param(n)) };
            let guests: Vec<(String, &str)> = w.as_array().into_iter().flatten().map(|p| (p["address"].as_str().unwrap_or("").chars().filter(|c| *c > ' ').collect(), p["name"].as_str().unwrap_or(""))).filter(|(a, _): &(String, _)| a.contains('@') && !same(a, &g.address)).collect();
            if guests.is_empty() { p.drop(&["ORGANIZER"]); } else {
                if p.get("ORGANIZER").is_none() { p.put_line(named(Line::new("ORGANIZER", format!("mailto:{}", g.address)), &g.name)); }
                let boss = p.get("ORGANIZER").map_or(String::new(), |l| l.address().to_string()); let there = |a: &str| old.iter().find(|l| same(l.address(), a)).cloned();
                let l = there(&boss).unwrap_or_else(|| named(Line::new("ATTENDEE", format!("mailto:{boss}")), &g.name).with("PARTSTAT", "ACCEPTED").with("ROLE", "CHAIR")); p.lines.push(l);
                for (a, n) in guests.iter().filter(|(a, _)| !same(a, &boss)) { let l = there(a).unwrap_or_else(|| named(Line::new("ATTENDEE", format!("mailto:{a}")), n).with("CUTYPE", "INDIVIDUAL").with("ROLE", "REQ-PARTICIPANT").with("PARTSTAT", "NEEDS-ACTION").with("RSVP", "TRUE")); p.lines.push(l); }
            }
        }
        let t = stamp_now(); p.put("DTSTAMP", &t); p.put("LAST-MODIFIED", &t); p.count_up();
        if let Some(r) = f.get("repeat") && main {
            let (s0, _) = span(e.part(i), &e.top)?; let new = rule_from(r, &s0)?.unwrap_or_default();
            if new != e.part(i).value("RRULE") { e.change(i).put_or_drop("RRULE", &new); if new.is_empty() { e.change(i).drop(&["EXDATE", "RDATE"]); e.top.parts.retain(|p| p.name != "VEVENT" || p.get("RECURRENCE-ID").is_none()); } }
        }
        e.sort()?; Ok(())
    }
    /// A time of a series made into an event of its own within it.
    fn single(e: &mut Event, t: &Once) -> Res<usize> { let mut v = e.part(t.part).clone(); v.drop(&["RRULE", "EXDATE", "RDATE", "RECURRENCE-ID", "DURATION"]); put_moment(&mut v, "RECURRENCE-ID", &t.start); put_moment(&mut v, "DTSTART", &t.start); put_moment(&mut v, "DTEND", &t.start.add(t.long)); e.top.parts.push(v); e.sort()?; Ok(e.top.parts.len() - 1) }
    /// A new event, or changes to one: scope "this", "future" or "all" for one that repeats.
    fn save(&self, g: &Given) -> Res<Value> {
        let _one = hold(&self.changing); let Some(f) = g.0["fields"].as_object() else { return refused("fields is missing.") }; let mut f = f.clone(); let whose = |a: i64| -> Res<(String, String)> { Ok(self.store().one("select address,name from accounts where id=?", &[&a])?.map_or_else(Default::default, |a| (text(&a, "address").into(), text(&a, "name").into()))) };
        let calendar = f.remove("calendar").as_ref().and_then(number).filter(|c| *c != 0); let start = f.get("start").and_then(number);
        let Some(item) = g.int("item").filter(|i| *i != 0) else {
            let c = self.writable(calendar.map_or_else(|| self.usual(), Ok)?)?; let Some(start) = start else { return refused("start is missing.") }; let day = f.get("allday") == Some(&Value::Bool(true)); let z = local(); let s = if day { When::Day(z.clock(start).date()) } else { When::At(z.clock(start), z) };
            let (mut top, mut v) = (ical::new_calendar(), Part::new("VEVENT")); v.put("UID", &new_id()?); v.put("CREATED", &stamp_now()); put_moment(&mut v, "DTSTART", &s); put_moment(&mut v, "DTEND", &if day { s.add(DAY) } else { s }); top.parts.push(v); let mut e = Event { top, main: None, others: vec![] }; e.sort()?;
            if !f.contains_key("alarms") { let a = if day { self.setting("dayalert").unwrap_or_default() } else { self.setting("alert").unwrap_or(15.into()) }; f.insert("alarms".into(), if a.is_null() { json!([]) } else { json!([a]) }); } f.entry("title").or_insert("New Event".into());
            let (address, name) = whose(int(&c, "account"))?; let o = e.at("")?; self.fill(&mut e, o.part, &o.start, o.long, &Fields { f: &f, address, name }, true)?; let m = e.first_part(); e.change(m).put("SEQUENCE", "0");
            let i = self.keep(int(&c, "id"), &e, None)?; self.did("New Event", vec![], vec![i]); return Ok(json!({"item": i, "key": self.key_at(i, start)?}));
        };
        let old = self.item(item)?; let home = int(&old, "calendar"); self.writable(home)?; let was = vec![before(&old)]; let mut e = Event::read(text(&old, "data"))?; let (key, scope) = (g.text("key").unwrap_or(""), g.text("scope").unwrap_or("all")); let mut t = e.at(key)?; let mut goal = calendar.unwrap_or(home); let mut new = None;
        let name = if f.keys().all(|k| ["start", "end", "allday"].contains(&&k[..])) && calendar.is_none() { "Move Event" } else { "Edit Event" }; if scope == "this" && e.repeats() { f.remove("repeat"); }
        let (address, own) = whose(int(&old, "account"))?; let fields = Fields { f: &f, address, name: own };
        if e.repeats() && scope == "future" && !key.is_empty() && key != e.first_key() {
            self.writable(goal)?; let mut rest = cut(&mut e, key, &t.start)?; let o = rest.at(key)?; let m = rest.main.unwrap_or(o.part); self.fill(&mut rest, m, &o.start, o.long, &fields, true)?; new = Some(self.keep(goal, &rest, None)?); goal = home;
        } else if e.repeats() && scope == "this" && !key.is_empty() { let i = if e.main == Some(t.part) { Self::single(&mut e, &t)? } else { t.part }; self.fill(&mut e, i, &t.start, t.long, &fields, false)?; }
        else {
            // the whole series changes as this one of its times was changed
            if let Some(m) = e.main && t.part != m { let (s, d) = span(e.part(m), &e.top)?; t = Once { key: key.into(), start: ical::from_key(key, &s)?, long: d, part: m }; }
            self.fill(&mut e, t.part, &t.start, t.long, &fields, true)?;
        }
        let i = if goal == home { self.keep(home, &e, Some(&old))? } else { self.writable(goal)?; let i = self.keep(goal, &e, None)?; self.remove(&old)?; i };
        self.did(name, was, [item, i].into_iter().chain(new).collect()); let shown = new.unwrap_or(i);
        Ok(json!({"item": shown, "key": match (start, new) { (Some(s), _) => self.key_at(shown, s)?, (None, None) => key.into(), (None, Some(_)) => self.key_at(shown, t.start.stamp())? }}))
    }
    fn key_at(&self, i: i64, start: i64) -> Res<String> { let r = self.store().one("select data from items where id=?", &[&i])?.unwrap_or_default(); let e = Event::read(text(&r, "data"))?; Ok(if e.repeats() { e.times(start, start + 1)?.into_iter().find(|t| t.start.stamp() == start).map_or(String::new(), |t| t.key) } else { String::new() }) }
    fn delete(&self, g: &Given) -> Res<Value> {
        let _one = hold(&self.changing); let old = self.item(g.id("item")?)?; self.writable(int(&old, "calendar"))?; let was = vec![before(&old)]; let mut e = Event::read(text(&old, "data"))?; let (key, scope) = (g.text("key").unwrap_or(""), g.text("scope").unwrap_or("all")); let mut left = false;
        if e.repeats() && !key.is_empty() && scope == "future" && key != e.first_key() { let t = e.at(key)?; cut(&mut e, key, &t.start)?; left = true; }
        else if e.repeats() && !key.is_empty() && scope == "this" && let Some(m) = e.main {
            let (s, _) = span(e.part(m), &e.top)?; let at = ical::from_key(key, &s)?; let p = e.change(m); p.lines.push(moment_line("EXDATE", &at)); p.count_up(); if let Some(i) = e.others.iter().find(|o| o.0 == key).map(|o| o.1) { e.top.parts.remove(i); } e.sort()?;
            left = !e.times(0, if e.reach()?.1.is_some() { FAR } else { at.stamp() + 40 * 366 * DAY })?.is_empty();
        }
        if left { self.keep(int(&old, "calendar"), &e, Some(&old))?; } else { self.remove(&old)?; } self.did("Delete Event", was, vec![int(&old, "id")]); Ok(Value::Null)
    }
    /// Answers an invitation. The server tells the one who invited.
    fn reply(&self, g: &Given) -> Res<Value> {
        let status = g.text("status").unwrap_or("ACCEPTED"); if !["ACCEPTED", "TENTATIVE", "DECLINED"].contains(&status) { return refused("That is no answer."); } let _one = hold(&self.changing); let old = self.item(g.id("item")?)?; let mut e = Event::read(text(&old, "data"))?; let me = self.mine(int(&old, "account"))?; let t = e.at(g.text("key").unwrap_or(""))?;
        let those: Vec<usize> = if e.main.is_none() { vec![t.part] } else if g.text("scope") == Some("this") { vec![if e.repeats() && e.main == Some(t.part) { Self::single(&mut e, &t)? } else { t.part }] } else { e.all().collect() }; let mut found = false;
        for i in those { for l in e.change(i).lines.iter_mut().filter(|l| l.name == "ATTENDEE" && me.contains(&l.address().to_lowercase())) { l.set("PARTSTAT", status); l.params.retain(|p| p.0 != "RSVP"); found = true; } }
        if !found { return refused("You are not among the invited people."); } self.keep(int(&old, "calendar"), &e, Some(&old))?; Ok(Value::Null)
    }

    // --- the calendars themselves

    fn calendar(&self, g: &Given) -> Res<Row> { self.store().one("select * from calendars where id=?", &[&g.id("calendar")?])?.ok_or_else(|| No::Refused("That calendar is gone.".into())) }
    fn edit_calendar(&self, g: &Given) -> Res<Value> {
        let c = self.calendar(g)?; let name = g.text("name").map(str::trim).filter(|n| !n.is_empty()).unwrap_or(text(&c, "name")).to_string(); let colour = g.text("colour").filter(|c| is_colour(c)).unwrap_or(text(&c, "colour")).to_string();
        self.store().run("update calendars set name=?,colour=?,renamed=1 where id=?", &[&name, &colour, &int(&c, "id")])?; self.tell(&json!({"event": "calendars"})); self.changed();
        if int(&c, "readonly") == 0 && let Some(a) = self.tie(int(&c, "account")).and_then(|t| t.access()) {
            let body = format!(r#"<?xml version="1.0" encoding="utf-8"?><d:propertyupdate {SPACES}><d:set><d:prop><d:displayname>{}</d:displayname><a:calendar-color>{colour}ff</a:calendar-color></d:prop></d:set></d:propertyupdate>"#, escape(&name)); let url = text(&c, "url").to_string();
            std::thread::spawn(move || if let Err(e) = a.dav().about("PROPPATCH", &url, &body, 0) { log(&format!("the look of a calendar stays on this computer: {e:?}")); });
        }
        Ok(Value::Null)
    }
    fn new_calendar(&self, g: &Given) -> Res<Value> {
        let name = Some(g.need("name")?.trim()).filter(|n| !n.is_empty()).unwrap_or("New Calendar"); let n = self.count()?; let colour = g.text("colour").filter(|c| is_colour(c)).unwrap_or(COLOURS[n % COLOURS.len()]); let account = g.int("account").unwrap_or(0);
        let i = if account == 0 { self.store().run("insert into calendars(account,url,name,colour,synced,place) values(0,'',?,?,1,?)", &[&name, &colour, &(n as i64)])? } else {
            let Some((t, a)) = self.tie(account).and_then(|t| { let a = t.access()?; Some((t, a)) }) else { return refused("There is no connection to this account.") }; let url = format!("{}/{}/", a.home.trim_end_matches('/'), new_id()?);
            let body = format!(r#"<?xml version="1.0" encoding="utf-8"?><c:mkcalendar {SPACES}><d:set><d:prop><d:displayname>{}</d:displayname><a:calendar-color>{colour}ff</a:calendar-color><c:supported-calendar-component-set><c:comp name="VEVENT"/></c:supported-calendar-component-set></d:prop></d:set></c:mkcalendar>"#, escape(name));
            match a.dav().ask("MKCALENDAR", &url, Some(&body), &[("Content-Type", "application/xml; charset=utf-8")]) { Ok(_) => {} Err(Not::Refusal(_)) => return refused("This account does not let other programs add calendars. Add it on the website of the provider."), Err(e) => { log(&format!("a new calendar: {e:?}")); return refused("The calendar server cannot be reached."); } }
            let i = self.store().run("insert into calendars(account,url,name,colour) values(?,?,?,?)", &[&account, &url, &name, &colour])?; t.bell.ring(); i
        };
        self.tell(&json!({"event": "calendars"})); Ok(json!({"id": i}))
    }
    fn subscribe(self: &Arc<Self>, g: &Given) -> Res<Value> {
        let url = g.need("url")?; let t = match Feed::get(url, "") { Ok((t, _)) => t.unwrap_or_default(), Err(Not::Other(No::Refused(t))) => return refused(t), Err(e) => { log(&format!("subscribing: {e:?}")); return refused("This address cannot be reached."); } }; let Ok(top) = ical::read(&t) else { return refused("There is no calendar at this address.") };
        let host = url.split("://").nth(1).and_then(|u| u.split(['/', ':', '?']).next()).unwrap_or("Calendar"); let (given, own) = (g.text("name").unwrap_or(""), top.text("X-WR-CALNAME")); let name = [given, &own, host].into_iter().find(|n| !n.is_empty()).unwrap_or("Calendar"); let colour: String = top.value("X-APPLE-CALENDAR-COLOR").chars().take(7).collect(); let n = self.count()?;
        let i = self.store().run("insert into calendars(account,url,name,colour,readonly,feed) values(-1,'',?,?,1,?)", &[&name, &if is_colour(&colour) { &colour[..] } else { COLOURS[n % COLOURS.len()] }, &url])?;
        if let Some(c) = self.store().one("select * from calendars where id=?", &[&i])? && let Err(e) = Feed::load(self, &c) { log(&format!("subscribed calendar {i}: {e:?}")); } self.tell(&json!({"event": "calendars"})); Ok(json!({"id": i}))
    }
    /// Adds the events of an .ics file. One that is there already is brought up to date.
    fn import(&self, g: &Given) -> Res<Value> {
        let _one = hold(&self.changing); let c = self.writable(g.int("calendar").filter(|c| *c != 0).map_or_else(|| self.usual(), Ok)?)?; let id = int(&c, "id"); let (mut ids, mut was) = (vec![], vec![]);
        for (uid, data) in inside_file(g.need("path")?)? { let Ok(e) = Event::read(&data) else { continue }; let old = self.store().one("select * from items where calendar=? and uid=? and gone=0", &[&id, &uid])?; was.extend(old.as_ref().map(before)); match self.keep(id, &e, old.as_ref()) { Ok(i) => ids.push(i), Err(No::Refused(_)) => {} Err(e) => return Err(e) } }
        let mut first = None; for i in &ids { if let Some(r) = self.store().one("select first from items where id=?", &[i])? { let f = int(&r, "first"); first = Some(first.map_or(f, |o: i64| o.min(f))); } }
        let n = ids.len(); self.did("Import", was, ids); Ok(json!({"count": n, "first": first}))
    }
    fn export(&self, g: &Given) -> Res<Value> {
        let c = self.calendar(g)?; let mut top = ical::new_calendar(); top.put("X-WR-CALNAME", &ical::quote(text(&c, "name"))); let (mut zones, mut events): (Vec<Part>, _) = (vec![], vec![]);
        for r in self.store().all("select data from items where calendar=? and gone=0", &[&int(&c, "id")])? { let Ok(t) = ical::read(text(&r, "data")) else { continue }; for p in t.parts { match &p.name[..] { "VEVENT" => events.push(p), "VTIMEZONE" if !zones.iter().any(|z| z.value("TZID") == p.value("TZID")) => zones.push(p), _ => {} } } }
        top.parts = zones; top.parts.extend(events); let path = g.need("path")?; std::fs::write(path, ical::write(&top)).or_else(|e| refused(format!("It cannot be saved there: {e}")))?; Ok(json!({"path": path}))
    }
    fn settings(&self, g: &Given) -> Res<Value> {
        for k in ["alert", "dayalert", "usual", "declined"] { if let Some(v) = g.0.get(k) { self.set(k, v)?; } } self.changed();
        Ok(json!({"alert": self.setting("alert").unwrap_or(15.into()), "dayalert": self.setting("dayalert"), "usual": self.setting("usual"), "declined": self.setting("declined").unwrap_or(false.into())}))
    }
    /// A calendar account without mail, such as Nextcloud.
    fn connect(self: &Arc<Self>, g: &Given) -> Res<Value> {
        let (url, login, password) = (g.need("url")?.trim(), g.need("login")?, g.need("password")?); let url = if url.contains("://") { url.to_string() } else { format!("https://{url}") }; if !url.starts_with("https://") { return refused("The address has to begin with https://, your password would be readable by others."); }
        let (mut last, mut found, mut tried) = ("There is no calendar server at this address.".to_string(), None, vec![]);
        for u in [url.clone(), join(&url, "/.well-known/caldav"), format!("{}/remote.php/dav/", url.trim_end_matches('/'))] {
            if tried.contains(&u) { continue; }
            match sync::look(&mut Dav::new(&u, login, password), &u, "") { Ok(f) => { found = Some(f); break; } Err(Not::Other(No::Password)) => return refused("The server did not accept the name or the password."), Err(Not::Other(No::Refused(t))) => last = t, Err(Not::Other(No::Stranger)) => return refused("The server could not prove that it is the right one, so nothing was sent to it."), Err(_) => {} } tried.push(u);
        }
        let Some((home, mine)) = found else { return refused(last) }; let host = dav::Url::read(&url).map_or(String::new(), |u| u.host); let address = g.text("address").filter(|a| !a.is_empty()).unwrap_or(login); let s = self.store();
        let i = s.run("insert into accounts(address,name,login,imap_host,imap_port,smtp_host,smtp_port,provider,mail) values(?,?,?,'',0,'',0,?,0)", &[&address, &g.text("name").unwrap_or(""), &login, &host])?;
        if let Err(e) = keep_password(i, password) { s.run("delete from accounts where id=?", &[&i])?; let _ = std::fs::remove_file(key_file(i)); return Err(e); }
        s.run("insert or replace into cal_servers(account,home,mine,url) values(?,?,?,?)", &[&i, &home, &json!(mine).to_string(), &url])?; if let Some(a) = s.one("select * from accounts where id=?", &[&i])? { self.start(a); } self.tell(&json!({"event": "accounts"})); Ok(json!({"id": i}))
    }

    pub fn ask(self: &Arc<Self>, method: &str, p: &Value) -> Res<Value> {
        let g = &Given(p); let s = self.store();
        match method {
            "cal_calendars" => self.calendars(), "cal_events" => self.events(g.id("start")?, g.id("end")?, g.on("all")), "cal_get" => self.get(g), "cal_search" => self.search(g.need("query")?, g.int("limit").unwrap_or(50).clamp(0, 5000) as usize),
            "cal_save" => self.save(g), "cal_delete" => self.delete(g), "cal_reply" => self.reply(g), "cal_undo" => { let _one = hold(&self.changing); self.turn(&self.done, &self.undone) } "cal_redo" => { let _one = hold(&self.changing); self.turn(&self.undone, &self.done) }
            "cal_understand" => Ok(sentence::understand(g.need("text")?).json()),
            "cal_quick" => { let m = sentence::understand(g.need("text")?); let mut f = json!({"title": m.title, "place": m.place, "start": m.start, "end": m.end, "allday": m.allday}); if !m.repeat.is_null() { f["repeat"] = m.repeat; } self.save(&Given(&json!({"fields": f}))) }
            "cal_show_calendar" => { s.run("update calendars set shown=? where id=?", &[&g.on("shown"), &g.id("calendar")?])?; self.changed(); Ok(Value::Null) } "cal_edit_calendar" => self.edit_calendar(g), "cal_new_calendar" => self.new_calendar(g),
            "cal_remove_calendar" => { let c = self.calendar(g)?; if int(&c, "account") > 0 { return refused("Calendars of an account are deleted on the website of the provider."); } self.forget_calendar(int(&c, "id"))?; self.tell(&json!({"event": "calendars"})); self.changed(); Ok(Value::Null) }
            "cal_subscribe" => self.subscribe(g), "cal_import" => self.import(g), "cal_export" => self.export(g), "cal_settings" => self.settings(g), "cal_connect" => self.connect(g),
            "cal_look_into" => { let f = inside_file(g.need("path")?)?; let mut t = vec![]; for (_, d) in f.iter().take(3) { t.push(Event::read(d).map_or_else(|_| refused("This file is not a calendar."), |e| Ok(e.any().text("SUMMARY")))?); } Ok(json!({"count": f.len(), "titles": t})) }
            "cal_refresh" => { for t in hold(&self.ties).values() { t.bell.ring(); } s.run("update calendars set synced=0 where feed!=''", &[])?; self.feed.bell.ring(); Ok(Value::Null) }
            "cal_show" => { self.show(if let Some(p) = g.text("path") { vec![p.into()] } else { let mut a = vec![]; if let Some(i) = g.int("item") { a.extend(["--event".into(), i.to_string(), g.text("key").unwrap_or("").into()]); } if let Some(d) = g.0.get("day").filter(|d| !d.is_null()) { a.extend(["--day".into(), crate::assistant::plain(d)]); } a }); Ok(Value::Null) }
            _ => refused(format!("There is no method {method}.")),
        }
    }
}
fn inside_file(path: &str) -> Res<Vec<(String, String)>> {
    use std::io::Read; let mut b = vec![]; let r = std::fs::File::open(path).and_then(|f| f.take(LARGEST).read_to_end(&mut b));
    r.ok().and_then(|_| ical::split(&String::from_utf8_lossy(&b)).ok()).ok_or_else(|| No::Refused("This file is not a calendar.".into()))
}
/// One time of an event as a window shows it.
fn seen(r: &Row, e: &Event, t: &Once) -> Value { let v = e.part(t.part); json!({"item": int(r, "id"), "key": if e.repeats() || e.main.is_none() { &t.key } else { "" }, "calendar": int(r, "calendar"), "colour": text(r, "colour"), "title": title_of(v), "place": first_line(v, "LOCATION"), "start": t.start.stamp(), "end": t.start.end(t.long), "allday": t.start.whole(), "repeats": e.repeats()}) }

/// The rule and the exceptions of a series go along when its beginning moves.
fn shift(e: &mut Event, i: usize, moved: i64, kind: bool, was: &When, first: &When) -> Res<()> {
    let n = ical::between(was.date().at(0, 0, 0, 0), first.date().at(0, 0, 0, 0)) / DAY; let mut rule = e.part(i).value("RRULE").to_string();
    if !rule.is_empty() && n != 0 {
        let mut r = rule_of(&rule); let wd = weekdays(&r); let weekly = of(&r, "FREQ") == Some("WEEKLY");
        for (k, v) in &mut r { match &k[..] { "BYDAY" if weekly => *v = wd.iter().map(|(_, w)| ical::DAYS[(w + n).rem_euclid(7) as usize]).collect::<Vec<_>>().join(","), "BYMONTHDAY" if *v == was.date().day().to_string() => *v = first.date().day().to_string(), "BYMONTH" if *v == was.date().month().to_string() => *v = first.date().month().to_string(), _ => {} } }
        rule = r.iter().map(|(k, v)| format!("{k}={v}")).collect::<Vec<_>>().join(";");
    }
    if kind { rule = rule.split(';').map(|p| match p.strip_prefix("UNTIL=").and_then(|u| u.get(..8)) { Some(u) => format!("UNTIL={u}{}", if first.whole() { "" } else { "T235959Z" }), None => p.into() }).collect::<Vec<_>>().join(";"); }
    if !rule.is_empty() && let Some(l) = e.change(i).lines.iter_mut().find(|l| l.name == "RRULE") { l.value = rule; }
    let go = |l: &Line, top: &Part| -> Vec<When> {
        l.value.split(',').filter_map(|x| { let m = ical::moment(&Line { value: x.into(), ..l.clone() }, Some(top)).ok()?; let t = match (&m, was) { (When::At(..), When::At(_, z)) => z.clock(m.stamp()), _ => m.wall() }.saturating_add(jiff::SignedDuration::from_secs(moved)); Some(match first { When::Day(_) => When::Day(t.date()), When::At(f, z) => When::At(if was.whole() { t.date().to_datetime(f.time()) } else { t }, z.clone()) }) }).collect()
    };
    let off: Vec<Line> = e.part(i).every("EXDATE").flat_map(|l| go(l, &e.top)).map(|m| moment_line("EXDATE", &m)).collect(); e.change(i).drop(&["EXDATE"]); e.change(i).lines.extend(off);
    for (_, o) in e.others.clone() { let m = e.part(o).get("RECURRENCE-ID").and_then(|l| go(l, &e.top).into_iter().next()); if let Some(m) = m { put_moment(e.change(o), "RECURRENCE-ID", &m); } }
    Ok(())
}
/// Ends a series before one of its times and returns the rest as a series of its own.
fn cut(e: &mut Event, key: &str, at: &When) -> Res<Event> {
    let Some(m) = e.main else { return refused("That event is gone.") }; let mut rest = Event::read(&e.text())?; let r = rest.main.ok_or(Bad("no series"))?; let rule = e.part(m).value("RRULE").to_string(); let uid = new_id()?;
    if let Some(c) = of(&rule_of(&rule), "COUNT").and_then(|c| c.parse::<i64>().ok()) { let n = e.times(0, at.stamp() + 1)?.iter().filter(|t| &t.key[..] < key).count() + e.left_out().iter().filter(|k| &k[..] < key).count(); rest.change(r).put("RRULE", &format!("{};COUNT={}", endless(&rule), (c - n as i64).max(1))); }
    let (_, d) = span(rest.part(r), &rest.top)?; let p = rest.change(r); p.put("UID", &uid); put_moment(p, "DTSTART", at); put_moment(p, "DTEND", &at.add(d)); p.drop(&["DURATION"]);
    let part = |v: &mut Event, keep_before: bool| { let out: HashSet<usize> = v.others.iter().filter(|o| (&o.0[..] < key) != keep_before).map(|o| o.1).collect(); let mut i = 0; v.top.parts.retain(|_| { i += 1; !out.contains(&(i - 1)) }); };
    for (_, o) in rest.others.clone() { rest.change(o).put("UID", &uid); } part(&mut rest, false);
    if !rule.is_empty() { let end = match at { When::Day(_) => at.add(-DAY), When::At(..) => at.add(-1) }; e.change(m).put("RRULE", &format!("{};UNTIL={}", endless(&rule), end.key())); }
    part(e, true); e.sort()?; rest.sort()?; Ok(rest)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn preferences() {
        assert!(is_on(b"<?xml version=\"1.0\"?><plist><dict><key>A</key><true/><key>AppleICUForce24HourTime</key>\n<true/></dict></plist>", "AppleICUForce24HourTime")); assert!(!is_on(b"<key>B</key><false/>", "B"));
        // {'Ab': False, 'Xy': True} as Python's plistlib writes it
        let b = b"bplist00\xd2\x01\x02\x03\x04RAbRXy\x08\x09\x08\x0d\x10\x13\x14\0\0\0\0\0\0\x01\x01\0\0\0\0\0\0\0\x05\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\x15"; assert!(is_on(b, "Xy") && !is_on(b, "Ab") && !is_on(b, "Zz")); for n in 0..b.len() { is_on(&b[..n], "Xy"); }
    }
    #[test]
    fn repeats() {
        let e = |r: &str| Event::read(&format!("BEGIN:VCALENDAR\nBEGIN:VEVENT\nDTSTART;VALUE=DATE:20270112\nRRULE:{r}\nEND:VEVENT\nEND:VCALENDAR")).unwrap(); let w = |r: &str| { let e = e(r); let v = repeat_of(&e, &e.at("").unwrap().start); (v["text"].as_str().unwrap().to_string(), v["other"] == true) };
        assert_eq!(w("FREQ=WEEKLY;BYDAY=FR,MO,WE"), ("Every week on Monday, Wednesday and Friday".into(), false)); assert_eq!(w("FREQ=WEEKLY;BYDAY=MO,TU,WE,TH,FR"), ("Every weekday".into(), false)); assert_eq!(w("FREQ=MONTHLY;BYDAY=2TU"), ("Every month on the second Tuesday".into(), true)); assert_eq!(w("FREQ=YEARLY;BYMONTH=1;BYMONTHDAY=12"), ("Every year".into(), false));
        let s = e("FREQ=DAILY").at("").unwrap().start; assert_eq!(rule_from(&json!({"freq": "weekly", "interval": 2, "days": [4, 0, 0], "count": 3}), &s).unwrap().unwrap(), "FREQ=WEEKLY;INTERVAL=2;BYDAY=MO,FR;COUNT=3"); assert!(rule_from(&json!({"freq": "x"}), &s).is_err());
    }
}
