// Keeps the calendars of an account and its server the same, and those somebody publishes up to date
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{Book, COLOURS, dav::{Dav, Not, Res, SPACES, escape, join, offers, once, path_of}, ical::split, is_colour};
use crate::mail::{Bell, No, accounts::password_of, hold, log, now, refused, store::{Ask, Row, int, text}};
use serde_json::json;
use std::collections::{HashMap, HashSet};
use std::sync::{Arc, Mutex, atomic::{AtomicBool, Ordering::SeqCst}};
use std::time::Duration;

/// Seconds between two looks at a server, with Calendar open and without
const OFTEN: u64 = 120;
const SELDOM: u64 = 900;
const GREAT: [&str; 5] = ["Gmail", "iCloud", "Fastmail", "Yahoo", "AOL"];

/// Where to begin looking for somebody's calendars.
fn starts(a: &Row) -> Vec<String> {
    let q = |t: &str, more: &[u8]| t.bytes().map(|b| if b.is_ascii_alphanumeric() || b"-._~".contains(&b) || more.contains(&b) { (b as char).to_string() } else { format!("%{b:02X}") }).collect::<String>();
    let address = text(a, "address"); let me = if text(a, "login").is_empty() { address } else { text(a, "login") }; let domain = address.rsplit_once('@').map_or("", |(_, d)| d).to_lowercase();
    match text(a, "provider") {
        // the older address, the newer one of Google takes no app passwords
        "Gmail" => vec![format!("https://www.google.com/calendar/dav/{}/user", q(address, b""))], "iCloud" => vec!["https://caldav.icloud.com/".into()], "Fastmail" => vec![format!("https://caldav.fastmail.com/dav/principals/user/{}/", q(me, b"@"))],
        "Yahoo" => vec!["https://caldav.calendar.yahoo.com/.well-known/caldav".into()], "AOL" => vec!["https://caldav.aol.com/.well-known/caldav".into()],
        _ => { let mut o: Vec<String> = vec![]; for h in [domain.clone(), text(a, "imap_host").into(), format!("caldav.{domain}"), format!("calendar.{domain}"), format!("dav.{domain}")] { let u = format!("https://{h}/.well-known/caldav"); if !h.is_empty() && !h.ends_with('.') && !o.contains(&u) { o.push(u); } } o }
    }
}
/// The address of the calendars, and the names the person has there.
pub fn look(dav: &mut Dav, url: &str, provider: &str) -> Res<(String, Vec<String>)> {
    let mut url = url.to_string();
    for _ in 0..3 {
        let f = dav.find(&url, &["d:current-user-principal", "c:calendar-home-set", "c:calendar-user-address-set", "d:resourcetype", "d:principal-URL"], 0)?; let Some(p) = f.first() else { break }; let link = |n| p.get(n).map_or("", |x| x.href());
        let home = link("c:calendar-home-set");
        if !home.is_empty() { return Ok((join(&url, home), p.get("c:calendar-user-address-set").map_or(vec![], |s| s.inside.iter().filter_map(|h| Some(h.trimmed().to_lowercase().strip_prefix("mailto:")?.to_string())).collect()))); }
        let here = [link("d:current-user-principal"), link("d:principal-URL")].into_iter().find(|h| !h.is_empty()).map(|h| join(&url, h));
        if let Some(h) = here.filter(|h| path_of(h) != path_of(&url)) { url = h; continue; }
        if p.get("d:resourcetype").is_some_and(|k| k.get("c:calendar").is_some() || k.get("d:collection").is_some()) { return Ok((url, vec![])); }
        break;
    }
    if provider == "Gmail" { return Ok((format!("{}/", url.trim_end_matches('/').trim_end_matches("/user")), vec![])); }
    Err(Not::Calendars)
}

/// What is needed to ask the server for one thing more.
#[derive(Clone)]
pub struct Access { base: String, login: String, password: String, pub home: String }
impl Access { pub fn dav(&self) -> Dav { Dav::new(&self.base, &self.login, &self.password) } }
pub struct Tie { pub account: Row, pub bell: Bell, stop: AtomicBool, state: Mutex<(String, String)>, access: Mutex<Option<Access>> }
type Now = HashMap<i64, (String, String)>;

impl Tie {
    pub fn start(b: &Arc<Book>, account: Row) -> Arc<Tie> { let t = Arc::new(Tie { account, bell: Bell::default(), stop: false.into(), state: Mutex::new(("connecting".into(), String::new())), access: Mutex::default() }); let (me, b) = (t.clone(), b.clone()); std::thread::spawn(move || me.run(&b)); t }
    pub fn id(&self) -> i64 { int(&self.account, "id") }
    pub fn end(&self) { self.stop.store(true, SeqCst); self.bell.ring(); }
    fn stopped(&self) -> bool { self.stop.load(SeqCst) }
    pub fn state(&self) -> (String, String) { hold(&self.state).clone() }
    pub fn access(&self) -> Option<Access> { hold(&self.access).clone() }
    fn set_state(&self, b: &Book, s: &str, e: &str) { let n = (s.to_string(), e.to_string()); let mut o = hold(&self.state); if *o != n { *o = n; drop(o); b.tell(&json!({"event": "calendars"})); } }
    fn run(&self, b: &Arc<Book>) {
        let (mut wait, mut dav) = (0, None);
        while !self.stopped() {
            self.bell.clear();
            match self.round(b, &mut dav) {
                Ok(()) => { if self.stopped() { return; } self.set_state(b, "ready", ""); wait = if b.open() { OFTEN } else { SELDOM }; }
                Err(e) => {
                    dav = None; *hold(&self.access) = None; let say = |e: &dyn std::fmt::Display| log(&format!("calendar {}: {}", self.id(), e.to_string().chars().take(120).collect::<String>()));
                    match e {
                        Not::Other(No::Password) => { self.set_state(b, "password", "The calendar server does not accept the password."); wait = 900; }
                        Not::Calendars => { self.set_state(b, "none", ""); wait = 6 * 3600; } Not::Other(No::Refused(t)) => { self.set_state(b, "refused", &t); wait = 3600; }
                        Not::Refusal(n) => { say(&format!("status {n}")); self.set_state(b, "refused", &format!("The calendar server did not answer as expected ({n}).")); wait = 900; }
                        Not::Other(e) => { say(&e); self.set_state(b, "offline", ""); wait = if wait < 600 { (wait * 2).clamp(30, 600) } else { 30 }; }
                    }
                }
            }
            // the clock stands still while the computer sleeps, so the wall clock counts
            let end = now() + wait as f64; while !self.stopped() && now() < end { if self.bell.wait(Duration::from_secs_f64((end - now()).clamp(0.1, 15.))) { break; } }
        }
    }
    fn round(&self, b: &Arc<Book>, line: &mut Option<Dav>) -> Res<()> {
        if line.is_none() { *line = Some(self.server(b)?); }
        let Some(dav) = line else { return Ok(()) };
        if self.state().0 != "ready" { self.set_state(b, "checking", ""); }
        self.errands(b, dav)?; let now = self.list(b, dav)?; self.errands(b, dav)?;
        for c in self.calendars(b)? { if self.stopped() { return Ok(()); } self.sync(b, dav, &c, &now)?; }
        Ok(())
    }
    fn calendars(&self, b: &Book) -> Res<Vec<Row>> { Ok(b.store().all("select * from calendars where account=? order by place,id", &[&self.id()])?) }
    fn server(&self, b: &Book) -> Res<Dav> {
        let password = password_of(self.id())?; let login = text(&self.account, "login"); let known = b.store().one("select * from cal_servers where account=?", &[&self.id()])?.unwrap_or_default(); let own = text(&known, "url"); let provider = text(&self.account, "provider");
        let keep = |base: &str, home: &str| *hold(&self.access) = Some(Access { base: base.into(), login: login.into(), password: password.clone(), home: home.into() });
        let home = text(&known, "home"); if !home.is_empty() { keep(home, home); return Ok(Dav::new(home, login, &password)); }
        let begin = if !own.is_empty() { Some(own.to_string()) } else if GREAT.contains(&provider) { starts(&self.account).into_iter().next() } else { starts(&self.account).iter().find_map(|u| offers(u)) }.ok_or(Not::Calendars)?;
        let mut dav = Dav::new(&begin, login, &password); let (home, mine) = look(&mut dav, &begin, provider)?;
        // Google answers from the address it was asked at
        b.store().run("insert or replace into cal_servers(account,home,mine,url) values(?,?,?,?)", &[&self.id(), &home, &json!(mine).to_string(), &own])?; keep(&begin, &home); Ok(dav)
    }
    /// Which calendars there are. For each one the marks that say whether something in it changed.
    fn list(&self, b: &Arc<Book>, dav: &mut Dav) -> Res<Now> {
        let gmail = text(&self.account, "provider") == "Gmail"; let home = self.access().map_or_else(String::new, |a| a.home);
        let found = match dav.find(&home, &["d:resourcetype", "d:displayname", "a:calendar-color", "s:getctag", "d:sync-token", "c:supported-calendar-component-set", "d:current-user-privilege-set", "a:calendar-order"], 1) { Err(Not::Refusal(_)) if gmail => vec![], r => r? };
        struct One { url: String, name: String, colour: String, ctag: String, token: String, readonly: i64, place: i64 }
        let mut rows = vec![];
        for f in &found {
            if f.get("d:resourcetype").is_none_or(|k| k.get("c:calendar").is_none()) { continue; }
            if f.get("c:supported-calendar-component-set").is_some_and(|s| !s.inside.is_empty() && !s.inside.iter().any(|x| x.attributes.iter().any(|(k, v)| k == "name" && v.eq_ignore_ascii_case("VEVENT")))) { continue; }
            let can = |p: &crate::calendar::dav::Node| p.inside.iter().flat_map(|v| &v.inside).any(|x| ["d:write", "d:write-content", "d:all", "d:bind"].contains(&&x.name[..])); let path = path_of(&f.url); let name = f.text("d:displayname");
            rows.push(One { url: f.url.clone(), name: if name.is_empty() { path.trim_end_matches('/').rsplit('/').next().unwrap_or("").into() } else { name.into() }, colour: f.text("a:calendar-color").chars().take(7).collect(), ctag: f.text("s:getctag").into(), token: f.text("d:sync-token").into(),
                readonly: i64::from(f.get("d:current-user-privilege-set").is_some_and(|p| !can(p))), place: f.text("a:calendar-order").parse::<u32>().map_or(0, i64::from) });
        }
        if rows.is_empty() && gmail { let url = format!("{}/events/", home.trim_end_matches('/')); dav.find(&url, &["d:resourcetype"], 0)?; rows.push(One { url, name: text(&self.account, "address").into(), colour: String::new(), ctag: String::new(), token: String::new(), readonly: 0, place: 0 }); }
        if rows.is_empty() && found.is_empty() { return Err(Not::Calendars); } if self.stopped() { return Ok(Now::new()); }
        let mut there: Vec<Row> = self.calendars(b)?; let (mut changed, mut now) = (false, Now::new()); let s = b.store();
        for r in &rows {
            let colour = if is_colour(&r.colour) { &r.colour[..] } else { "" };
            let i = if let Some(c) = there.iter().position(|c| path_of(text(c, "url")) == path_of(&r.url)).map(|i| there.remove(i)) {
                let own = int(&c, "renamed") != 0; let name = if own { text(&c, "name") } else { &r.name }; let colour = if own || colour.is_empty() { text(&c, "colour") } else { colour };
                if (&r.url[..], name, colour, r.readonly, r.place) != (text(&c, "url"), text(&c, "name"), text(&c, "colour"), int(&c, "readonly"), int(&c, "place")) { s.run("update calendars set url=?,name=?,colour=?,readonly=?,place=? where id=?", &[&r.url, &name, &colour, &r.readonly, &r.place, &int(&c, "id")])?; changed = true; }
                int(&c, "id")
            } else { changed = true; let n = b.count()?; s.run("insert into calendars(account,url,name,colour,readonly,place) values(?,?,?,?,?,?)", &[&self.id(), &r.url, &r.name, &if colour.is_empty() { COLOURS[n % COLOURS.len()] } else { colour }, &r.readonly, &r.place])? };
            now.insert(i, (r.ctag.clone(), r.token.clone()));
        }
        // an empty answer is more often a hiccup than somebody without calendars
        if !rows.is_empty() { for c in &there { b.forget_calendar(int(c, "id"))?; changed = true; } }
        if changed { b.tell(&json!({"event": "calendars"})); }
        Ok(now)
    }
    fn sync(&self, b: &Arc<Book>, dav: &mut Dav, c: &Row, now_there: &Now) -> Res<()> {
        let (ctag, mut token) = now_there.get(&int(c, "id")).cloned().unwrap_or_default(); let (id, url, first) = (int(c, "id"), text(c, "url"), int(c, "synced") == 0); let old = text(c, "token");
        if !first && ((!ctag.is_empty() && ctag == text(c, "ctag")) || (ctag.is_empty() && !token.is_empty() && token == old)) { return Ok(()); }
        let have: HashMap<String, Row> = b.store().all("select id,href,etag,dirty,gone from items where calendar=?", &[&id])?.into_iter().map(|i| (path_of(text(&i, "href")), i)).collect();
        let mut gone: Vec<String> = vec![]; let mut tags: Option<Vec<(String, String)>> = None;
        if !token.is_empty() && !old.is_empty() && !first {
            match changes(dav, url, old, &token) { Ok((t, g, at)) => { tags = Some(t); gone = g; token = at; } Err(Not::Refusal(_)) => {} Err(e) => return Err(e) }
        }
        let tags = if let Some(t) = tags { t } else {
            let own = path_of(url); let own = own.trim_end_matches('/');
            let t: Vec<(String, String)> = dav.find(url, &["d:getetag", "d:resourcetype", "d:getcontenttype"], 1)?.into_iter().filter(|f| f.get("d:getetag").is_some() && path_of(&f.url).trim_end_matches('/') != own && f.get("d:resourcetype").is_none_or(|k| k.get("d:collection").is_none())).map(|f| (f.url.clone(), f.text("d:getetag").to_string())).collect();
            let here: HashSet<String> = t.iter().map(|t| path_of(&t.0)).collect(); gone = have.keys().filter(|h| !here.contains(*h)).cloned().collect(); t
        };
        // what was changed here and is not on the server yet waits for its own turn
        let want: Vec<String> = tags.into_iter().filter(|(u, e)| have.get(&path_of(u)).is_none_or(|i| text(i, "etag") != e && int(i, "dirty") == 0 && int(i, "gone") == 0)).map(|t| t.0).collect();
        let mut lost = false; for i in gone.iter().filter_map(|h| have.get(h)).filter(|i| int(i, "dirty") == 0 && !text(i, "etag").is_empty()) { b.store().run("delete from items where id=? and dirty=0", &[&int(i, "id")])?; lost = true; }
        let mut news = vec![]; for w in want.chunks(40) { if self.stopped() { return Ok(()); } news.extend(fetch(b, dav, id, url, w)?); b.changed(); }
        if lost { b.changed(); }
        b.store().run("update calendars set ctag=?,token=?,synced=? where id=?", &[&ctag, &token, &(now() as i64), &id])?;
        if !first { b.invited(&news, self.id())?; }
        Ok(())
    }
    /// What the person changed here, brought to the server. When both sides changed something, the server's stays and the person hears of it.
    fn errands(&self, b: &Arc<Book>, dav: &mut Dav) -> Res<()> {
        let s = b.store();
        for i in s.all("select i.*,c.url from items i join calendars c on c.id=i.calendar where c.account=? and (i.dirty=1 or i.gone=1) order by i.gone desc,i.id", &[&self.id()])? {
            if self.stopped() { return Ok(()); }
            let (id, calendar, url, href, etag, gone) = (int(&i, "id"), int(&i, "calendar"), text(&i, "url"), text(&i, "href"), text(&i, "etag"), int(&i, "gone") != 0); let title = b.title(&i); let sure = !etag.is_empty() && !etag.starts_with("W/"); let same_as = [("If-Match", etag)];
            let r = if gone { if etag.is_empty() { Ok(()) } else { dav.ask("DELETE", href, None, if sure { &same_as } else { &[] }).map(|_| ()) } } else {
                let mut h = vec![("Content-Type", "text/calendar; charset=utf-8")]; if etag.is_empty() { h.push(("If-None-Match", "*")); } else if sure { h.extend(same_as); }
                dav.ask("PUT", href, Some(text(&i, "data")), &h).and_then(|(_, r)| {
                    let tag = Some(r.header("etag")).filter(|t| !t.is_empty()).unwrap_or("W/?"); let rev = int(&i, "rev");
                    let same = { let d = s.db(); let n = d.one("select rev from items where id=?", &[&id])?.map(|r| int(&r, "rev") == rev); if let Some(same) = n { d.run("update items set etag=?,dirty=? where id=?", &[&tag, &!same, &id])?; } n };
                    // servers add to what they get, and invited people appear only then
                    if same == Some(true) { fetch(b, dav, calendar, url, &[href.to_string()])?; b.changed(); } Ok(())
                })
            };
            match r {
                Ok(()) => if gone { s.run("delete from items where id=?", &[&id])?; },
                Err(Not::Refusal(404 | 410)) if gone => { s.run("delete from items where id=?", &[&id])?; }
                Err(Not::Refusal(n)) => {
                    log(&format!("calendar: refused {n}"));
                    if etag.is_empty() && !gone && n != 412 {
                        // what was written is not thrown away, changing it tries again
                        s.run("update items set dirty=2 where id=?", &[&id])?; b.herald(&format!("“{title}” is only on this computer"), "The calendar server did not accept it.", "open", Some((id, String::new()))); continue;
                    }
                    s.run("delete from items where id=?", &[&id])?; let back = fetch(b, dav, calendar, url, &[href.to_string()])?; b.changed();
                    b.herald(&format!("“{title}” was not saved"), if matches!(n, 409 | 412) && !back.is_empty() { "It was changed elsewhere at the same time, that version was kept." } else { "The calendar server did not accept it." }, "open", None);
                }
                Err(e) => return Err(e),
            }
        }
        Ok(())
    }
}
/// What changed since the token `at`: addresses with their marks, paths that are gone, and the token of now.
fn changes(dav: &mut Dav, url: &str, at: &str, now: &str) -> Res<(Vec<(String, String)>, Vec<String>, String)> {
    let (mut tags, mut gone, mut at) = (Vec::<(String, String)>::new(), vec![], at.to_string());
    for _ in 0..50 {
        let (found, next) = dav.about("REPORT", url, &format!(r#"<?xml version="1.0" encoding="utf-8"?><d:sync-collection {SPACES}><d:sync-token>{}</d:sync-token><d:sync-level>1</d:sync-level><d:prop><d:getetag/></d:prop></d:sync-collection>"#, escape(&at)), 0)?; let mut more = false;
        for f in found { if f.status == 507 { more = true; } else { let p = path_of(&f.url); tags.retain(|t| path_of(&t.0) != p); if f.status == 404 { gone.push(p); } else if f.get("d:getetag").is_some() { gone.retain(|g| *g != p); tags.push((f.url.clone(), f.text("d:getetag").to_string())); } } }
        at = next.unwrap_or_else(|| now.into()); if !more { break; }
    }
    Ok((tags, gone, at))
}
fn fetch(b: &Arc<Book>, dav: &mut Dav, calendar: i64, url: &str, urls: &[String]) -> Res<Vec<i64>> {
    let hrefs: String = urls.iter().map(|u| { let j = join(url, u); let p = crate::calendar::dav::Url::read(&j).map_or(String::new(), |u| u.path); format!("<d:href>{}</d:href>", escape(&p)) }).collect();
    let found = match dav.about("REPORT", url, &format!(r#"<?xml version="1.0" encoding="utf-8"?><c:calendar-multiget {SPACES}><d:prop><d:getetag/><c:calendar-data/></d:prop>{hrefs}</c:calendar-multiget>"#), 1) { Ok(f) => f.0, Err(Not::Refusal(_)) => vec![], Err(e) => return Err(e) };
    let mut got: Vec<(String, String, String)> = found.iter().filter_map(|f| Some((f.url.clone(), f.text("d:getetag").to_string(), f.get("c:calendar-data")?.text.clone()))).collect();
    if got.is_empty() { for u in urls { match dav.ask("GET", u, None, &[]) { Ok((_, r)) => got.push((join(url, u), r.header("etag").into(), String::from_utf8_lossy(&r.body).into_owned())), Err(Not::Refusal(_)) => {} Err(e) => return Err(e) } } }
    let mut out = vec![]; for (u, etag, data) in got { out.extend(b.take(calendar, &u, &data, &etag, 0)?); } Ok(out)
}

/// Calendars somebody publishes at an address, read only.
#[derive(Default)]
pub struct Feed { pub bell: Bell }
impl Feed {
    pub fn run(b: &Arc<Book>) {
        loop {
            b.feed.bell.clear(); let t = now() as i64;
            for c in b.store().all("select * from calendars where feed!='' and synced<?", &[&(t - 3600)]).unwrap_or_default() { if let Err(e) = Self::load(b, &c) { log(&format!("subscribed calendar {}: {e:?}", int(&c, "id"))); let _ = b.store().run("update calendars set synced=? where id=?", &[&(t - 3000), &int(&c, "id")]); } }
            b.feed.bell.wait(Duration::from_secs(120));
        }
    }
    /// Its text, or None when it is still the same, and its mark.
    pub fn get(url: &str, etag: &str) -> Res<(Option<String>, String)> {
        let u = url.trim(); let u = ["webcal://", "webcals://"].iter().find_map(|w| u.get(..w.len()).filter(|s| s.eq_ignore_ascii_case(w)).map(|_| format!("https://{}", &u[w.len()..]))).unwrap_or_else(|| u.into());
        let mut h = vec![("Accept", "text/calendar, */*")]; if !etag.is_empty() { h.push(("If-None-Match", etag)); }
        let (_, r) = once("GET", &u, None, &h, 30, true)?;
        match r.status { 304 => Ok((None, etag.into())), 200 => Ok((Some(String::from_utf8_lossy(&r.body).into_owned()), r.header("etag").into())), n => Ok(refused(format!("There is no calendar at this address ({n})."))?) }
    }
    pub fn load(b: &Arc<Book>, c: &Row) -> Res<()> {
        let (t, etag) = Self::get(text(c, "feed"), text(c, "etag"))?; let (id, s) = (int(c, "id"), b.store());
        if let Some(t) = t {
            let mut seen = HashSet::new(); let old: HashMap<String, Row> = s.all("select id,href,data from items where calendar=?", &[&id])?.into_iter().map(|r| (text(&r, "href").to_string(), r)).collect();
            for (uid, data) in split(&t).map_err(|e| No::Broken(e.0.into()))? { if old.get(&uid).is_none_or(|o| text(o, "data") != data) { b.take(id, &uid, &data, "feed", 0)?; } seen.insert(uid); }
            for (h, r) in &old { if !seen.contains(h) { s.run("delete from items where id=?", &[&int(r, "id")])?; } }
            b.changed();
        }
        s.run("update calendars set synced=?,etag=? where id=?", &[&(now() as i64), &etag, &id])?; Ok(())
    }
}
