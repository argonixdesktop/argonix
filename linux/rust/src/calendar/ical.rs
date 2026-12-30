// iCalendar files (RFC 5545) read, repeated, changed and written again
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// What another program wrote into an event and this one does not know stays in it: lines are changed one by one.
use crate::mail::hold;
use jiff::{SignedDuration, Timestamp, civil::{Date, DateTime, Time}, tz::TimeZone};
use regex_lite::Regex;
use std::collections::{BTreeMap, BTreeSet, HashSet};
use std::sync::{Arc, LazyLock, Mutex};
use std::time::{Duration, Instant};

pub const DAYS: [&str; 7] = ["MO", "TU", "WE", "TH", "FR", "SA", "SU"];
pub const DAY: i64 = 86400;
/// Nobody plans further ahead: the year 2242
pub const FAR: i64 = 1 << 33;

/// Something in the file is not as it should be.
#[derive(Debug, PartialEq)]
pub struct Bad(pub &'static str);
pub type Res<T> = Result<T, Bad>;
impl From<jiff::Error> for Bad { fn from(_: jiff::Error) -> Self { Bad("a time that does not exist") } }
impl From<std::num::ParseIntError> for Bad { fn from(_: std::num::ParseIntError) -> Self { Bad("no number") } }

// --- the file

#[derive(Debug, Clone, Default)]
pub struct Line { pub name: String, pub params: Vec<(String, String)>, pub value: String }
impl Line {
    pub fn new(name: &str, value: impl Into<String>) -> Line { Line { name: name.into(), value: value.into(), params: vec![] } }
    pub fn with(mut self, k: &str, v: impl Into<String>) -> Line { self.set(k, v); self }
    pub fn param(&self, k: &str) -> Option<&str> { self.params.iter().find(|(n, _)| n == k).map(|(_, v)| &v[..]) }
    pub fn set(&mut self, k: &str, v: impl Into<String>) { let v = v.into(); match self.params.iter_mut().find(|(n, _)| n == k) { Some(p) => p.1 = v, None => self.params.push((k.into(), v)) } }
    /// Who is meant by an ATTENDEE or an ORGANIZER.
    pub fn address(&self) -> &str { let v = self.value.trim(); match v.get(..7) { Some(m) if m.eq_ignore_ascii_case("mailto:") => &v[7..], _ => v } }
    pub fn called(&self) -> &str { self.param("CN").unwrap_or("").trim_matches('"') }
}

/// VCALENDAR, VEVENT and the like: lines and parts inside.
#[derive(Debug, Clone, Default)]
pub struct Part { pub name: String, pub lines: Vec<Line>, pub parts: Vec<Part> }
impl Part {
    pub fn new(name: &str) -> Part { Part { name: name.into(), ..Part::default() } }
    pub fn get(&self, name: &str) -> Option<&Line> { self.lines.iter().find(|l| l.name == name) }
    pub fn every<'a>(&'a self, name: &'a str) -> impl Iterator<Item = &'a Line> { self.lines.iter().filter(move |l| l.name == name) }
    pub fn value(&self, name: &str) -> &str { self.get(name).map_or("", |l| &l.value) }
    pub fn text(&self, name: &str) -> String { unquote(self.value(name)) }
    pub fn drop(&mut self, names: &[&str]) { self.lines.retain(|l| !names.contains(&&l.name[..])); }
    /// In the place of the first one there, or at the end.
    pub fn put_line(&mut self, l: Line) { let at = self.lines.iter().position(|o| o.name == l.name).unwrap_or(self.lines.len()); self.drop(&[&l.name]); self.lines.insert(at, l); }
    pub fn put(&mut self, name: &str, value: &str) { self.put_line(Line::new(name, value)); }
    /// Nothing takes it away.
    pub fn put_or_drop(&mut self, name: &str, value: &str) { if value.is_empty() { self.drop(&[name]); } else { self.put(name, value); } }
    pub fn inside<'a>(&'a self, name: &'a str) -> impl Iterator<Item = &'a Part> { self.parts.iter().filter(move |p| p.name == name) }
    /// The next version of it.
    pub fn count_up(&mut self) { let n = self.value("SEQUENCE").parse::<i64>().unwrap_or(0).clamp(0, 1 << 40) + 1; self.put("SEQUENCE", &n.to_string()); }
}

pub fn unquote(t: &str) -> String {
    let (mut o, mut c) = (String::with_capacity(t.len()), t.chars());
    while let Some(x) = c.next() { if x != '\\' { o.push(x); continue; } match c.next() { Some('n' | 'N') => o.push('\n'), Some(y) => o.push(y), None => o.push('\\') } }
    o
}
pub fn quote(t: &str) -> String {
    let mut o = String::with_capacity(t.len());
    for c in t.replace("\r\n", "\n").chars() { match c { '\\' | ';' | ',' => { o.push('\\'); o.push(c); } '\n' | '\r' => o += "\\n", c => o.push(c) } }
    o
}
pub fn safe_param(t: &str) -> String { format!("\"{}\"", t.chars().map(|c| if c == '"' || c.is_control() { ' ' } else { c }).collect::<String>()) }

/// NAME;PARAM=a,"b";OTHER=c:value
fn line(t: &str) -> Option<Line> {
    let n = t.find(|c: char| !c.is_ascii_alphanumeric() && c != '-')?; if n == 0 { return None; }
    let mut l = Line { name: t[..n].to_ascii_uppercase(), ..Line::default() }; let mut r = &t[n..];
    while let Some(p) = r.strip_prefix(';') {
        let e = p.find(['=', ';', ':'])?; if e == 0 || p.as_bytes()[e] != b'=' { return None; }
        let (k, v) = (&p[..e], &p[e + 1..]); let mut i = 0;
        loop {
            i += if let Some(q) = v[i..].strip_prefix('"') { q.find('"')? + 2 } else { v[i..].find(['"', ';', ':', ','])? };
            match v.as_bytes().get(i)? { b',' => i += 1, b';' | b':' => break, _ => return None }
        }
        l.set(&k.to_ascii_uppercase(), &v[..i]); r = &v[i..];
    }
    l.value = r.strip_prefix(':')?.into(); Some(l)
}
/// The VCALENDAR in a file. Several in one file are put together.
pub fn read(text: &str) -> Res<Part> {
    let text = text.trim_start_matches('\u{feff}').replace("\r\n", "\n").replace("\n ", "").replace("\n\t", "");
    let mut top: Option<Part> = None; let mut open: Vec<Part> = vec![];
    fn close(open: &mut Vec<Part>, top: &mut Option<Part>) {
        let Some(p) = open.pop() else { return };
        if let Some(o) = open.last_mut() { o.parts.push(p); } else if p.name == "VCALENDAR" { match top { Some(t) => { t.lines.extend(p.lines); t.parts.extend(p.parts); } None => *top = Some(p) } }
    }
    for l in text.split(['\n', '\r']).filter_map(line) {
        match &l.name[..] {
            "BEGIN" => { if open.len() > 20 { return Err(Bad("too deep")); } open.push(Part::new(&l.value.trim().to_uppercase())); }
            "END" => close(&mut open, &mut top), _ => if let Some(p) = open.last_mut() { p.lines.push(l); }
        }
    }
    while !open.is_empty() { close(&mut open, &mut top); }
    top.ok_or(Bad("not a calendar"))
}
pub fn write(p: &Part) -> String {
    fn go(p: &Part, o: &mut String) {
        *o += &format!("BEGIN:{}\r\n", p.name);
        for l in &p.lines {
            let t = format!("{}{}:{}", l.name, l.params.iter().map(|(k, v)| format!(";{k}={v}")).collect::<String>(), l.value.replace('\r', "").replace('\n', "\\n"));
            // 75 bytes a line, never through the middle of a letter
            let (mut r, mut most) = (&t[..], 74);
            while r.len() > most { let mut n = most; while !r.is_char_boundary(n) { n -= 1; } *o += &r[..n]; *o += "\r\n "; r = &r[n..]; most = 73; }
            *o += r; *o += "\r\n";
        }
        for q in &p.parts { go(q, o); }
        *o += &format!("END:{}\r\n", p.name);
    }
    let mut o = String::new(); go(p, &mut o); o
}
pub fn new_calendar() -> Part { let mut c = Part::new("VCALENDAR"); c.put("VERSION", "2.0"); c.put("PRODID", "-//Argonix//Calendar//EN"); c.put("CALSCALE", "GREGORIAN"); c }

// --- time zones

const WINDOWS: [(&str, &str); 34] = [
    ("Eastern Standard Time", "America/New_York"), ("Central Standard Time", "America/Chicago"), ("Mountain Standard Time", "America/Denver"), ("US Mountain Standard Time", "America/Phoenix"), ("Pacific Standard Time", "America/Los_Angeles"),
    ("Alaskan Standard Time", "America/Anchorage"), ("Hawaiian Standard Time", "Pacific/Honolulu"), ("Atlantic Standard Time", "America/Halifax"), ("E. South America Standard Time", "America/Sao_Paulo"), ("GMT Standard Time", "Europe/London"),
    ("Greenwich Standard Time", "Atlantic/Reykjavik"), ("W. Europe Standard Time", "Europe/Berlin"), ("Romance Standard Time", "Europe/Paris"), ("Central Europe Standard Time", "Europe/Budapest"), ("Central European Standard Time", "Europe/Warsaw"),
    ("FLE Standard Time", "Europe/Kyiv"), ("GTB Standard Time", "Europe/Bucharest"), ("E. Europe Standard Time", "Europe/Chisinau"), ("Russian Standard Time", "Europe/Moscow"), ("Turkey Standard Time", "Europe/Istanbul"), ("Israel Standard Time", "Asia/Jerusalem"),
    ("Egypt Standard Time", "Africa/Cairo"), ("South Africa Standard Time", "Africa/Johannesburg"), ("Arabian Standard Time", "Asia/Dubai"), ("India Standard Time", "Asia/Kolkata"), ("China Standard Time", "Asia/Shanghai"), ("Singapore Standard Time", "Asia/Singapore"),
    ("Tokyo Standard Time", "Asia/Tokyo"), ("Korea Standard Time", "Asia/Seoul"), ("AUS Eastern Standard Time", "Australia/Sydney"), ("E. Australia Standard Time", "Australia/Brisbane"), ("W. Australia Standard Time", "Australia/Perth"), ("New Zealand Standard Time", "Pacific/Auckland"), ("UTC", "UTC"),
];
#[derive(Debug, Clone)]
pub enum Zone { Utc, Named(TimeZone), /// described only by the file itself
    Own(Arc<OwnZone>) }
fn instant(s: i64) -> Timestamp { Timestamp::from_second(s.clamp(-62_000_000_000, 253_000_000_000)).unwrap_or(Timestamp::UNIX_EPOCH) }
fn plus(t: DateTime, s: i64) -> DateTime { t.saturating_add(SignedDuration::from_secs(s)) }
/// Seconds from one to the other on the clock.
pub fn between(a: DateTime, b: DateTime) -> i64 { a.duration_until(b).as_secs() }
fn utc(t: DateTime) -> i64 { between(DateTime::constant(1970, 1, 1, 0, 0, 0, 0), t) }
impl Zone {
    pub fn stamp(&self, t: DateTime) -> i64 { match self { Zone::Utc => utc(t), Zone::Named(z) => z.to_timestamp(t).map_or_else(|_| utc(t), Timestamp::as_second), Zone::Own(o) => utc(t) - o.at(t) } }
    /// What the clock shows there at this moment.
    pub fn clock(&self, s: i64) -> DateTime {
        match self {
            Zone::Utc => TimeZone::UTC.to_datetime(instant(s)), Zone::Named(z) => z.to_datetime(instant(s)),
            Zone::Own(o) => { let u = TimeZone::UTC.to_datetime(instant(s)); plus(u, o.at(plus(u, o.at(u)))) }
        }
    }
    pub fn name(&self) -> Option<&str> { match self { Zone::Named(z) => z.iana_name(), _ => None } }
}
/// The computer's own, looked up again and again: it changes when the person travels.
pub fn local() -> Zone {
    static KNOWN: Mutex<Option<(Instant, TimeZone)>> = Mutex::new(None); let mut k = hold(&KNOWN);
    if let Some((t, z)) = &*k && t.elapsed() < Duration::from_secs(2) { return Zone::Named(z.clone()); }
    let name = std::env::var("TZ").ok().filter(|t| !t.is_empty()).map(|t| t.trim_start_matches(':').to_string()).or_else(|| Some(std::fs::canonicalize("/etc/localtime").ok()?.to_str()?.split_once("zoneinfo/")?.1.to_string())).unwrap_or_default();
    let name = name.rsplit_once("zoneinfo/").map_or(&name[..], |(_, n)| n); let name = name.strip_prefix("posix/").or(name.strip_prefix("right/")).unwrap_or(name);
    let z = TimeZone::get(name).unwrap_or(TimeZone::UTC); *k = Some((Instant::now(), z.clone())); Zone::Named(z)
}

struct Rule { start: DateTime, rule: String, offset: i64, summer: bool }
pub struct OwnZone { rules: Vec<Rule>, known: Mutex<BTreeMap<DateTime, i64>> }
impl std::fmt::Debug for OwnZone { fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result { f.write_str("OwnZone") } }
impl OwnZone {
    fn new(p: &Part) -> Option<OwnZone> {
        let one = |p: &Part| {
            let o = p.value("TZOFFSETTO"); let two = |i: usize| o.get(i..i + 2)?.parse::<i64>().ok().filter(|n| (0..60).contains(n)); let sign = match o.as_bytes().first()? { b'-' => -1, b'+' => 1, _ => return None };
            Some(Rule { start: moment_of(p.value("DTSTART")).ok()?, rule: p.value("RRULE").into(), offset: sign * (two(1)? * 3600 + two(3)? * 60), summer: p.name == "DAYLIGHT" })
        };
        let rules: Vec<Rule> = p.parts.iter().filter_map(one).collect(); (!rules.is_empty()).then(|| OwnZone { rules, known: Mutex::default() })
    }
    fn at(&self, t: DateTime) -> i64 {
        if let Some(o) = hold(&self.known).get(&t) { return *o; }
        let mut best: Option<(DateTime, i64)> = None;
        for r in &self.rules {
            if r.start > t { continue; } let mut last = r.start;
            // a real zone changes a few times in that time, one that changes every second is there to keep this busy
            if !r.rule.is_empty() { for o in occurrences(&r.rule, r.start, plus(t, -800 * DAY), t, 100).unwrap_or_default() { last = last.max(o); } }
            if best.is_none_or(|b| last > b.0) { best = Some((last, r.offset)); }
        }
        let o = best.map_or_else(|| self.rules.iter().find(|r| !r.summer).unwrap_or(&self.rules[0]).offset, |b| b.1);
        let mut k = hold(&self.known); if k.len() > 4096 { k.clear(); } k.insert(t, o); o
    }
}
fn zone(id: &str, top: Option<&Part>) -> Zone {
    let id = id.trim_matches('"'); let short = id.trim_matches('/'); let windows = WINDOWS.iter().find(|w| w.0 == id).map(|w| w.1);
    for n in [Some(id), windows].into_iter().flatten().chain(short.match_indices('/').map(|(i, _)| &short[i + 1..])) { if !n.is_empty() && let Ok(z) = TimeZone::get(n) && z.iana_name().is_some() { return Zone::Named(z); } }
    top.and_then(|t| t.inside("VTIMEZONE").find(|z| z.value("TZID") == id)).and_then(OwnZone::new).map_or_else(local, |o| Zone::Own(Arc::new(o)))
}
/// How the zone is described in a file, by the rules of that year.
fn zone_part(name: &str, year: i16) -> Res<Part> {
    let z = TimeZone::get(name)?; let mut p = Part::new("VTIMEZONE"); p.put("TZID", name);
    let sign = |o: i64| format!("{}{:02}{:02}", if o < 0 { '-' } else { '+' }, o.abs() / 3600, o.abs() / 60 % 60);
    let at = |y| Ok::<_, Bad>(instant(utc(Date::new(y, 1, 1)?.at(0, 0, 0, 0)))); let (from, to) = (at(year)?, at(year + 1)?);
    let mut was = i64::from(z.to_offset(from).seconds()); let mut changes = vec![];
    for t in z.following(from).take_while(|t| t.timestamp() < to) { let o = i64::from(t.offset().seconds()); if o != was { changes.push((plus(TimeZone::UTC.to_datetime(t.timestamp()), was), was, o, t.abbreviation().to_string())); was = o; } }
    let regular = changes.len() == 2;
    if !regular { changes = vec![(DateTime::constant(1970, 1, 1, 0, 0, 0, 0), was, was, z.to_offset_info(instant(to.as_second() - 1)).abbreviation().to_string())]; }
    for (wall, before, after, name) in changes {
        let mut q = Part::new(if regular && after > before { "DAYLIGHT" } else { "STANDARD" }); q.put("DTSTART", &wall.strftime("%Y%m%dT%H%M%S").to_string());
        if regular { let d = wall.date(); let nth = if d.day() + 7 > d.days_in_month() { -1 } else { (d.day() - 1) / 7 + 1 }; q.put("RRULE", &format!("FREQ=YEARLY;BYMONTH={};BYDAY={nth}{}", d.month(), DAYS[weekday(d) as usize])); }
        q.put("TZOFFSETFROM", &sign(before)); q.put("TZOFFSETTO", &sign(after)); q.put("TZNAME", if name.is_empty() { "STD" } else { &name }); p.parts.push(q);
    }
    Ok(p)
}

// --- moments: a day begins where the computer is, a time always knows its zone

#[derive(Debug, Clone)]
pub enum When { Day(Date), At(DateTime, Zone) }
use When::{At, Day};
impl When {
    pub fn whole(&self) -> bool { matches!(self, Day(_)) }
    /// Seconds since 1970.
    pub fn stamp(&self) -> i64 { match self { Day(d) => local().stamp(d.at(0, 0, 0, 0)), At(t, z) => z.stamp(*t) } }
    pub fn key(&self) -> String { match self { Day(d) => d.strftime("%Y%m%d").to_string(), At(..) => Zone::Utc.clock(self.stamp()).strftime("%Y%m%dT%H%M%SZ").to_string() } }
    /// So many seconds later, or whole days.
    pub fn add(&self, s: i64) -> When { match self { Day(d) => Day(days(*d, s / DAY)), At(_, z) => At(z.clock(self.stamp().saturating_add(s)), z.clone()) } }
    /// When something is over that begins now and lasts so long.
    pub fn end(&self, s: i64) -> i64 { match self { Day(_) => self.add(s).stamp(), At(..) => self.stamp().saturating_add(s) } }
    pub fn date(&self) -> Date { match self { Day(d) => *d, At(t, _) => t.date() } }
    /// What the clock on the wall shows.
    pub fn wall(&self) -> DateTime { match self { Day(d) => d.at(0, 0, 0, 0), At(t, _) => *t } }
}
fn days(d: Date, n: i64) -> Date { d.saturating_add(SignedDuration::from_secs(n.saturating_mul(DAY))) }
pub fn weekday(d: Date) -> i64 { i64::from(d.weekday().to_monday_zero_offset()) }
/// 20270105T090000, what comes after it does not count
fn moment_of(v: &str) -> Res<DateTime> {
    let n = |a: usize, b: usize| -> Res<i16> { let t = v.get(a..b).ok_or(Bad("no time"))?; if t.bytes().all(|c| c.is_ascii_digit()) { Ok(t.parse()?) } else { Err(Bad("no time")) } };
    if v.get(8..9) != Some("T") { return Err(Bad("no time")); }
    Ok(DateTime::new(n(0, 4)?, n(4, 6)? as i8, n(6, 8)? as i8, n(9, 11)? as i8, n(11, 13)? as i8, n(13, 15)? as i8, 0)?)
}
fn date_of(v: &str) -> Res<Date> { Ok(moment_of(&format!("{}T000000", v.get(..8).ok_or(Bad("no day"))?))?.date()) }
pub fn moment(l: &Line, top: Option<&Part>) -> Res<When> { moment_in(&l.value, l, top) }
fn moment_in(v: &str, l: &Line, top: Option<&Part>) -> Res<When> {
    let v = v.trim(); if l.param("VALUE") == Some("DATE") || v.len() == 8 { return Ok(Day(date_of(v)?)); }
    let t = moment_of(v)?; Ok(At(t, if v.ends_with('Z') { Zone::Utc } else { l.param("TZID").map_or_else(local, |z| zone(z, top)) }))
}
pub fn moment_line(name: &str, m: &When) -> Line {
    match m { Day(_) => Line::new(name, m.key()).with("VALUE", "DATE"), At(t, z) => match z.name() { Some(n) if n != "UTC" => Line::new(name, t.strftime("%Y%m%dT%H%M%S").to_string()).with("TZID", n), _ => Line::new(name, m.key()) } }
}
pub fn put_moment(p: &mut Part, name: &str, m: &When) { p.put_line(moment_line(name, m)); }
/// The moment of a time of a series, from its key.
pub fn from_key(key: &str, like: &When) -> Res<When> { match like { Day(_) => Ok(Day(date_of(key)?)), At(_, z) => Ok(At(z.clock(utc(moment_of(key)?)), z.clone())) } }

/// PT1H30M in seconds.
pub fn length(t: &str) -> Res<i64> {
    static RE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"^([+-]?)P(?:(\d{1,9})W)?(?:(\d{1,9})D)?(?:T(?:(\d{1,9})H)?(?:(\d{1,9})M)?(?:(\d{1,9})S)?)?$").expect("fixed"));
    let m = RE.captures(t.trim()).ok_or(Bad("no duration"))?; let n = |i, by: i64| m.get(i).map_or(Ok(0), |x| x.as_str().parse::<i64>().map(|x| x * by));
    let s = n(2, 7 * DAY)? + n(3, DAY)? + n(4, 3600)? + n(5, 60)? + n(6, 1)?; Ok(if &m[1] == "-" { -s } else { s })
}
/// When it starts and how many seconds it lasts.
pub fn span(e: &Part, top: &Part) -> Res<(When, i64)> {
    let start = moment(e.get("DTSTART").ok_or(Bad("no beginning"))?, Some(top))?; let least = if start.whole() { DAY } else { 0 };
    let d = if let Some(l) = e.get("DTEND") { let end = moment(l, Some(top))?; if start.whole() != end.whole() { least } else if start.whole() { between(start.wall(), end.wall()) } else { end.stamp() - start.stamp() } }
        else if let Some(l) = e.get("DURATION") { length(&l.value)? } else { least };
    Ok((start, d.max(least)))
}

// --- what repeats

pub fn rule_of(t: &str) -> Vec<(String, String)> {
    let mut o: Vec<(String, String)> = vec![];
    for (k, v) in t.split(';').filter_map(|p| p.split_once('=')).map(|(k, v)| (k.trim().to_uppercase(), v.trim().to_uppercase())).filter(|(_, v)| !v.is_empty()) { match o.iter_mut().find(|(n, _)| *n == k) { Some(p) => p.1 = v, None => o.push((k, v)) } }
    o
}
pub fn of<'a>(r: &'a [(String, String)], k: &str) -> Option<&'a str> { r.iter().find(|(n, _)| n == k).map(|(_, v)| &v[..]) }
pub fn numbers(r: &[(String, String)], k: &str) -> Res<Vec<i64>> { of(r, k).map_or(Ok(vec![]), |v| v.split(',').map(|n| Ok(n.trim().parse::<i32>()?.into())).collect()) }
/// Which one, 0 for all, and the weekday.
pub fn weekdays(r: &[(String, String)]) -> Vec<(i64, i64)> {
    of(r, "BYDAY").unwrap_or("").split(',').filter_map(|x| { let i = x.len().checked_sub(2)?; let d = DAYS.iter().position(|d| x.get(i..) == Some(d))? as i64; let n = &x[..i]; Some((if n.is_empty() { 0 } else { n.parse::<i16>().ok()?.into() }, d)) }).collect()
}
/// The days between two that are, say, the second Tuesday or the last Friday, or every one of a weekday.
fn nth_days(first: Date, last: Date, wanted: &[(i64, i64)]) -> BTreeSet<Date> {
    let mut o = BTreeSet::new();
    for &(n, w) in wanted {
        let mut d = days(first, (w - weekday(first)).rem_euclid(7)); let mut all = vec![]; while d <= last { all.push(d); d = days(d, 7); }
        if n == 0 { o.extend(all); } else if let Some(d) = pick(&all, n) { o.insert(d); }
    }
    o
}
/// The first is 1, the last -1.
fn pick<T: Copy>(all: &[T], n: i64) -> Option<T> { let i = if n > 0 { n - 1 } else { all.len() as i64 + n }; if n == 0 { None } else { all.get(usize::try_from(i).ok()?).copied() } }
fn month_days(y: i64, m: i64, by: &[i64], wd: &[(i64, i64)], start: Date) -> Res<BTreeSet<Date>> {
    let first = Date::new(y as i16, m as i8, 1)?; let n = i64::from(first.days_in_month());
    let own: Option<BTreeSet<Date>> = (!by.is_empty()).then(|| by.iter().filter(|d| (1..=n).contains(&d.abs())).map(|&d| days(first, if d > 0 { d - 1 } else { n + d })).collect());
    if !wd.is_empty() { let w = nth_days(first, first.last_of_month(), wd); return Ok(match own { None => w, Some(o) => &o & &w }); }
    Ok(own.unwrap_or_else(|| if i64::from(start.day()) <= n { BTreeSet::from([days(first, i64::from(start.day()) - 1)]) } else { BTreeSet::new() }))
}
/// The moments of a rule from about lo up to hi, in the time of the place where it happens: 9 o'clock stays 9 o'clock.
pub fn occurrences(text: &str, start: DateTime, lo: DateTime, mut hi: DateTime, most: usize) -> Res<Vec<DateTime>> {
    let r = rule_of(text); let r = &r[..]; let freq = of(r, "FREQ").unwrap_or(""); let step = numbers(r, "INTERVAL")?.first().map_or(1, |&n| n.clamp(1, 100_000)); let count = numbers(r, "COUNT")?.first().copied();
    let (months, places, wd, by) = (numbers(r, "BYMONTH")?, numbers(r, "BYSETPOS")?, weekdays(r), numbers(r, "BYMONTHDAY")?); let (hours, minutes) = (numbers(r, "BYHOUR")?, numbers(r, "BYMINUTE")?);
    if months.iter().any(|m| !(1..=12).contains(m)) || hours.iter().any(|h| !(0..24).contains(h)) || minutes.iter().any(|m| !(0..60).contains(m)) { return Err(Bad("a rule that cannot be")); }
    if let Some(u) = of(r, "UNTIL") { hi = hi.min(if u.contains('T') { moment_of(u)? } else { plus(date_of(u)?.at(0, 0, 0, 0), DAY - 1) }); }
    let wkst = of(r, "WKST").and_then(|w| DAYS.iter().position(|d| *d == w)).unwrap_or(0) as i64; let day0 = start.date(); let one_of = |w: i64| wd.iter().any(|x| x.1 == w);
    let unit = match freq { "HOURLY" => 3600, "MINUTELY" => 60, "SECONDLY" => 1, _ => 0 }; let long = match freq { "DAILY" => DAY, "WEEKLY" => 7 * DAY, "MONTHLY" => 31 * DAY, "YEARLY" => 366 * DAY, _ if unit > 0 => unit, _ => return Ok(vec![]) };
    // with a count every one has to be counted, else the long past is skipped
    let mut n = if count.is_none() { (between(start, lo).max(0) / long / step - 1).max(0) } else { 0 };
    let (mut out, mut given, mut empty) = (vec![], 0, 0);
    loop {
        let begin; let mut found: Vec<DateTime>;
        if unit > 0 {
            let Ok(t) = start.checked_add(SignedDuration::from_secs(unit * step * n)) else { return Ok(out) }; begin = t;
            let ok = (months.is_empty() || months.contains(&t.month().into())) && (wd.is_empty() || one_of(weekday(t.date()))) && (hours.is_empty() || hours.contains(&t.hour().into())) && (minutes.is_empty() || minutes.contains(&t.minute().into())) && (by.is_empty() || by.contains(&t.day().into()));
            found = if ok { vec![t] } else { vec![] };
        } else {
            let ahead = |d: Date, k: i64| d.checked_add(SignedDuration::from_secs(k * DAY)).ok(); let set;
            match freq {
                "DAILY" => {
                    let Some(d) = ahead(day0, n * step) else { return Ok(out) }; begin = d.at(0, 0, 0, 0); let (m, size) = (i64::from(d.day()), i64::from(d.days_in_month()));
                    set = if (months.is_empty() || months.contains(&d.month().into())) && (by.is_empty() || by.contains(&m) || by.contains(&(m - size - 1))) && (wd.is_empty() || one_of(weekday(d))) { BTreeSet::from([d]) } else { BTreeSet::new() };
                }
                "WEEKLY" => {
                    let Some(b) = ahead(day0, 7 * n * step - (weekday(day0) - wkst).rem_euclid(7)) else { return Ok(out) }; begin = b.at(0, 0, 0, 0);
                    set = (0..7).filter(|w| if wd.is_empty() { *w == weekday(day0) } else { one_of(*w) }).map(|w| days(b, (w - wkst).rem_euclid(7))).filter(|d| months.is_empty() || months.contains(&d.month().into())).collect();
                }
                "MONTHLY" => {
                    let i = i64::from(day0.year()) * 12 + i64::from(day0.month()) - 1 + n * step; let (y, m) = (i.div_euclid(12), i.rem_euclid(12) + 1); if y > 9998 { return Ok(out); }
                    begin = Date::new(y as i16, m as i8, 1)?.at(0, 0, 0, 0); set = if months.is_empty() || months.contains(&m) { month_days(y, m, &by, &wd, day0)? } else { BTreeSet::new() };
                }
                _ => {
                    let y = i64::from(day0.year()) + n * step; if y > 9998 { return Ok(out); }
                    let first = Date::new(y as i16, 1, 1)?; begin = first.at(0, 0, 0, 0); let size = i64::from(first.days_in_year()); let of_year = numbers(r, "BYYEARDAY")?; let weeks = numbers(r, "BYWEEKNO")?;
                    set = if !of_year.is_empty() { of_year.iter().filter(|d| (1..=size).contains(&d.abs())).map(|&d| days(first, if d > 0 { d - 1 } else { size + d })).collect() }
                        else if !weeks.is_empty() {
                            // the first week is the one the 4th of January is in
                            let week = |y: i64| -> Res<Date> { let d = Date::new(y as i16, 1, 4)?; Ok(days(d, -(weekday(d) - wkst).rem_euclid(7))) }; let (one, two) = (week(y)?, week(y + 1)?); let many = one.duration_until(two).as_secs() / (7 * DAY);
                            weeks.iter().filter(|k| (1..=many).contains(&k.abs())).flat_map(|&k| { let a = days(one, 7 * if k > 0 { k - 1 } else { many + k }); (0..7).map(move |i| days(a, i)) }).filter(|d| i64::from(d.year()) == y && if wd.is_empty() { weekday(*d) == weekday(day0) } else { one_of(weekday(*d)) }).collect()
                        } else if !months.is_empty() || !by.is_empty() { let mut o = BTreeSet::new(); for m in if months.is_empty() { (1..=12).collect() } else { months.clone() } { o.extend(month_days(y, m, &by, &wd, day0)?); } o }
                        else if !wd.is_empty() { nth_days(first, first.last_of_year(), &wd) } else { month_days(y, day0.month().into(), &by, &wd, day0)? };
                }
            }
            let or = |v: &[i64], n: i8| if v.is_empty() { vec![i64::from(n)] } else { v.to_vec() }; let mut times = vec![];
            for h in or(&hours, start.hour()) { for m in or(&minutes, start.minute()) { times.push(Time::new(h as i8, m as i8, start.second(), 0)?); } }
            found = set.iter().flat_map(|d| times.iter().map(|t| d.to_datetime(*t))).collect(); found.sort_unstable();
        }
        if !places.is_empty() { found = places.iter().filter_map(|&p| pick(&found, p)).collect::<BTreeSet<_>>().into_iter().collect(); }
        for &t in &found { if t < start { continue; } if t > hi { return Ok(out); } given += 1; out.push(t); if out.len() >= most || count.is_some_and(|c| given >= c) { return Ok(out); } }
        empty = if found.is_empty() { empty + 1 } else { 0 }; if empty > 5000 || begin > hi { return Ok(out); }
        n += 1;
    }
}

/// All of one UID: the event, and the single times of it that differ. They are kept by where they are in `top`.
#[derive(Debug, Clone)]
pub struct Event { pub top: Part, pub main: Option<usize>, pub others: Vec<(String, usize)> }
/// One time of it: from when, for how many seconds, and which part of the file says so.
#[derive(Debug, Clone)]
pub struct Once { pub key: String, pub start: When, pub long: i64, pub part: usize }

impl Event {
    pub fn read(t: &str) -> Res<Event> { let mut e = Event { top: read(t)?, main: None, others: vec![] }; e.sort()?; Ok(e) }
    /// To be called after the parts changed.
    pub fn sort(&mut self) -> Res<()> {
        self.main = None; self.others.clear();
        for (i, e) in self.top.parts.iter().enumerate().filter(|(_, e)| e.name == "VEVENT" && e.get("DTSTART").is_some()) {
            if let Some(r) = e.get("RECURRENCE-ID") { let k = moment(r, Some(&self.top))?.key(); match self.others.iter_mut().find(|o| o.0 == k) { Some(o) => o.1 = i, None => self.others.push((k, i)) } } else if self.main.is_none() { self.main = Some(i); }
        }
        if self.main.is_none() && self.others.is_empty() { Err(Bad("no event in it")) } else { Ok(()) }
    }
    pub fn part(&self, i: usize) -> &Part { &self.top.parts[i] }
    pub fn change(&mut self, i: usize) -> &mut Part { &mut self.top.parts[i] }
    pub fn first_part(&self) -> usize { self.main.unwrap_or_else(|| self.others[0].1) }
    pub fn any(&self) -> &Part { self.part(self.first_part()) }
    pub fn all(&self) -> impl Iterator<Item = usize> { self.main.into_iter().chain(self.others.iter().map(|o| o.1)) }
    fn main_part(&self) -> Option<&Part> { self.main.map(|i| self.part(i)) }
    pub fn repeats(&self) -> bool { self.main_part().is_some_and(|m| m.get("RRULE").is_some() || m.get("RDATE").is_some()) }
    /// Every time that touches lo to hi, in seconds since 1970.
    pub fn times(&self, lo: i64, hi: i64) -> Res<Vec<Once>> {
        let touches = |s: &When, d: i64| { let a = s.stamp(); a < hi && s.end(d).max(a + 1) > lo }; let mut out = vec![];
        for (k, i) in &self.others { let (s, d) = span(self.part(*i), &self.top)?; if touches(&s, d) { out.push(Once { key: k.clone(), start: s, long: d, part: *i }); } }
        let (Some(i), Some(main)) = (self.main, self.main_part()) else { return Ok(out) }; let (start, d) = span(main, &self.top)?; let mut found = vec![start.clone()];
        if self.repeats() {
            let z = match &start { Day(_) => None, At(_, z) => Some(z.clone()) }; let there = z.clone().unwrap_or_else(local); let (a, b) = (plus(there.clock(lo), -d - DAY), plus(there.clock(hi), DAY));
            // one that happens every second is some prank, nobody wants to see all of it
            for r in main.every("RRULE") { for o in occurrences(&until_there(&r.value, z.as_ref()), start.wall(), a, b, 2000)? { found.push(match &z { None => Day(o.date()), Some(z) => At(o, z.clone()) }); } }
            for l in main.every("RDATE") { found.extend(l.value.split(',').filter_map(|v| moment_in(v.split('/').next()?, l, Some(&self.top)).ok())); }
            let off = self.left_out(); if !off.is_empty() { found.retain(|f| !off.contains(&f.key()) && !off.contains(&Day(f.date()).key())); }
        }
        let mut found: Vec<(i64, String, When)> = found.into_iter().map(|s| (s.stamp(), s.key(), s)).collect(); found.sort_by(|a, b| (a.0, &a.1).cmp(&(b.0, &b.1))); found.dedup_by(|a, b| a.1 == b.1);
        for (_, key, s) in found { if !self.others.iter().any(|o| o.0 == key) && touches(&s, d) { out.push(Once { key, start: s, long: d, part: i }); } }
        Ok(out)
    }
    /// The keys of the times that were taken out.
    pub fn left_out(&self) -> HashSet<String> { self.main_part().into_iter().flat_map(|m| m.every("EXDATE")).flat_map(|l| l.value.split(',').filter_map(|v| Some(moment_in(v, l, Some(&self.top)).ok()?.key()))).collect() }
    /// From when to when it happens at all, the end None when it never ends.
    pub fn reach(&self) -> Res<(i64, Option<i64>)> {
        let (mut first, mut last) = (i64::MAX, i64::MIN); let mut also = |s: &When, d: i64| { let a = s.stamp(); first = first.min(a); last = last.max(s.end(d)).max(a + 1); };
        for i in self.all() { let (s, d) = span(self.part(i), &self.top)?; also(&s, d); }
        if self.repeats() {
            if self.main_part().is_some_and(|m| m.every("RRULE").any(|r| { let r = rule_of(&r.value); of(&r, "COUNT").is_none() && of(&r, "UNTIL").is_none() })) { return Ok((first, None)); }
            for t in self.times(first, FAR)? { last = last.max(t.start.end(t.long)).max(t.start.stamp() + 1); }
        }
        Ok((first, Some(last)))
    }
    /// The event as it is at this time of a repeating one.
    pub fn at(&self, key: &str) -> Res<Once> {
        if let Some((_, i)) = self.others.iter().find(|o| o.0 == key) { let (s, d) = span(self.part(*i), &self.top)?; return Ok(Once { key: key.into(), start: s, long: d, part: *i }); }
        let i = self.main.ok_or(Bad("no such time"))?; let (s, d) = span(self.part(i), &self.top)?;
        Ok(Once { key: key.into(), start: if !key.is_empty() && self.repeats() { from_key(key, &s)? } else { s }, long: d, part: i })
    }
    pub fn first_key(&self) -> String { if self.main.is_none() { return self.others[0].0.clone(); } let Ok((a, _)) = self.reach() else { return String::new() }; self.times(a, a + 1).unwrap_or_default().into_iter().map(|t| t.key).min().unwrap_or_default() }
    pub fn text(&self) -> String {
        // the zones that are named are described, the others not
        let mut top = self.top.clone(); let names: BTreeSet<String> = top.inside("VEVENT").flat_map(|e| &e.lines).filter_map(|l| Some(l.param("TZID")?.trim_matches('"').to_string())).collect();
        let year = span(self.any(), &self.top).map_or(1970, |s| Zone::Utc.clock(s.0.stamp().max(0)).year());
        for n in &names { if !top.inside("VTIMEZONE").any(|z| z.value("TZID") == n) && let Ok(z) = zone_part(n, year) { top.parts.insert(0, z); } }
        top.parts.retain(|p| p.name != "VTIMEZONE" || names.contains(p.value("TZID"))); write(&top)
    }
}
/// UNTIL is written in UTC, the rule is counted in the time of the place.
fn until_there(t: &str, z: Option<&Zone>) -> String {
    let Some(z) = z else { return t.into() };
    t.split(';').map(|p| match p.trim().strip_prefix("UNTIL=").filter(|u| u.ends_with('Z')).and_then(|u| moment_of(u).ok()) { Some(u) => format!("UNTIL={}", z.clock(utc(u)).strftime("%Y%m%dT%H%M%S")), None => p.into() }).collect::<Vec<_>>().join(";")
}

/// (uid, file) for every event in a file with many.
pub fn split(text: &str) -> Res<Vec<(String, String)>> {
    let top = read(text)?; let mut by: Vec<(String, Vec<Part>)> = vec![];
    for e in top.inside("VEVENT") { let mut e = e.clone(); if e.get("UID").is_none() { e.put("UID", &named_id(&format!("{}{}", e.value("DTSTART"), e.value("SUMMARY")))); } let u = e.value("UID").to_string(); match by.iter_mut().find(|b| b.0 == u) { Some(b) => b.1.push(e), None => by.push((u, vec![e])) } }
    Ok(by.into_iter().map(|(u, es)| {
        let used: HashSet<&str> = es.iter().flat_map(|e| &e.lines).filter_map(|l| Some(l.param("TZID")?.trim_matches('"'))).collect(); let mut c = new_calendar();
        c.parts = top.inside("VTIMEZONE").filter(|z| used.contains(z.value("TZID"))).cloned().collect(); drop(used); c.parts.extend(es); (u, write(&c))
    }).collect())
}
fn id_text(b: &[u8]) -> String { let h: String = b.iter().take(16).map(|b| format!("{b:02x}")).collect(); format!("{}-{}-{}-{}-{}", &h[..8], &h[8..12], &h[12..16], &h[16..20], &h[20..]) }
/// An id that is the same for the same words, RFC 4122 version 5.
fn named_id(t: &str) -> String { let mut s = b"\x6b\xa7\xb8\x11\x9d\xad\x11\xd1\x80\xb4\x00\xc0\x4f\xd4\x30\xc8".to_vec(); s.extend(t.as_bytes()); let mut h = openssl::sha::sha1(&s); h[6] = h[6] & 15 | 0x50; h[8] = h[8] & 63 | 0x80; id_text(&h) }
pub fn new_id() -> std::io::Result<String> { let mut b = crate::random::<16>()?; b[6] = b[6] & 15 | 0x40; b[8] = b[8] & 63 | 0x80; Ok(id_text(&b).to_uppercase()) }

#[cfg(test)]
mod tests {
    use super::*;
    fn d(t: &str) -> DateTime { moment_of(t).unwrap() }
    fn occ(r: &str, s: &str, n: usize) -> Vec<String> { occurrences(r, d(s), d(s), d("20600101T000000"), n).unwrap().iter().map(|t| t.strftime("%Y%m%dT%H%M").to_string()).collect() }
    #[test]
    fn rules() {
        // from the examples of RFC 5545
        assert_eq!(occ("FREQ=MONTHLY;BYDAY=-1FR", "19970905T090000", 2), ["19970926T0900", "19971031T0900"]); assert_eq!(occ("FREQ=MONTHLY;BYDAY=FR;BYMONTHDAY=13", "19970902T090000", 3), ["19980213T0900", "19980313T0900", "19981113T0900"]);
        assert_eq!(occ("FREQ=YEARLY;INTERVAL=4;BYMONTH=11;BYDAY=TU;BYMONTHDAY=2,3,4,5,6,7,8", "19961105T090000", 3), ["19961105T0900", "20001107T0900", "20041102T0900"]); assert_eq!(occ("FREQ=MONTHLY;BYDAY=TU,WE,TH;BYSETPOS=3;COUNT=3", "19970904T090000", 9), ["19970904T0900", "19971007T0900", "19971106T0900"]);
        assert_eq!(occ("FREQ=YEARLY;BYWEEKNO=20;BYDAY=MO", "19970512T090000", 3), ["19970512T0900", "19980511T0900", "19990517T0900"]); assert_eq!(occ("FREQ=WEEKLY;INTERVAL=2;COUNT=4;BYDAY=TU,SU;WKST=SU", "19970805T090000", 9), ["19970805T0900", "19970817T0900", "19970819T0900", "19970831T0900"]);
        assert_eq!(occ("FREQ=YEARLY;BYYEARDAY=1,100,-1;INTERVAL=3", "19970101T090000", 4), ["19970101T0900", "19970410T0900", "19971231T0900", "20000101T0900"]); assert_eq!(occ("FREQ=MONTHLY;BYMONTHDAY=31", "20270131T080000", 3), ["20270131T0800", "20270331T0800", "20270531T0800"]);
        assert_eq!(occ("FREQ=HOURLY;INTERVAL=3;UNTIL=19970902T170000", "19970902T090000", 9), ["19970902T0900", "19970902T1200", "19970902T1500"]); assert!(occ("FREQ=NEVER", "19970902T090000", 9).is_empty());
        for r in ["FREQ=DAILY;INTERVAL=x", "FREQ=YEARLY;BYMONTH=13", "FREQ=DAILY;BYHOUR=77", "FREQ=DAILY;COUNT=99999999999999999999"] { assert!(occurrences(r, d("19970902T090000"), d("19970902T090000"), d("19990902T090000"), 9).is_err(), "{r}"); }
        assert!(occurrences("FREQ=YEARLY;INTERVAL=2147483647;BYMONTH=2;BYMONTHDAY=30", d("19970902T090000"), d("19970902T090000"), d("99990902T090000"), 9).unwrap().is_empty());
    }
    #[test]
    fn files() {
        let t = "\u{feff}BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:a\r\nDTSTART;TZID=\"America/Chicago\":20270104T090000\r\nX-K;P=\"a:b\",c:me:too\r\nSUMMARY:\\\\ one\\, tw\r\n o\\nthree\r\nbroken\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        let e = Event::read(t).unwrap(); assert_eq!(e.any().text("SUMMARY"), "\\ one, two\nthree"); assert_eq!(e.any().get("X-K").unwrap().param("P"), Some("\"a:b\",c")); assert_eq!(e.any().value("X-K"), "me:too");
        let x = e.text(); assert!(x.contains("BYMONTH=3;BYDAY=2SU") && x.contains("TZOFFSETFROM:-0600\r\nTZOFFSETTO:-0500\r\nTZNAME:CDT") && x.contains("X-K;P=\"a:b\",c:me:too"), "{x}"); assert_eq!(unquote(&quote("a;b,c\\n\nd")), "a;b,c\\n\nd");
        let mut c = new_calendar(); c.put("SUMMARY", &"ü€".repeat(90)); let w = write(&c); assert!(w.split("\r\n").all(|l| l.len() <= 75)); assert_eq!(read(&w).unwrap().value("SUMMARY"), "ü€".repeat(90));
        for b in ["", "BEGIN:VEVENT\nEND:VEVENT", "END:VCALENDAR", "BEGIN:VCALENDAR\nBEGIN:VEVENT\nDTSTART:garbage\nEND:VEVENT", &"BEGIN:VCALENDAR\n".repeat(99)] { assert!(Event::read(b).and_then(|e| e.reach()).is_err()); }
        assert_eq!(length("-P1DT2H").unwrap(), -93600); assert!(length("P").is_ok() && length("1H").is_err()); assert_eq!(named_id("x").len(), 36);
    }
    #[test]
    fn zones() {
        let own = "BEGIN:VCALENDAR\nBEGIN:VTIMEZONE\nTZID:Mine\nBEGIN:STANDARD\nDTSTART:16010101T030000\nTZOFFSETTO:+0100\nRRULE:FREQ=YEARLY;BYDAY=-1SU;BYMONTH=10\nEND:STANDARD\nBEGIN:DAYLIGHT\nDTSTART:16010101T020000\nTZOFFSETTO:+0200\nRRULE:FREQ=YEARLY;BYDAY=-1SU;BYMONTH=3\nEND:DAYLIGHT\nEND:VTIMEZONE\nBEGIN:VEVENT\nUID:a\nDTSTART;TZID=Mine:20270701T090000\nEND:VEVENT\nEND:VCALENDAR";
        let e = Event::read(own).unwrap(); assert_eq!(e.at("").unwrap().start.key(), "20270701T070000Z"); let z = zone("W. Europe Standard Time", None); assert_eq!(z.name(), Some("Europe/Berlin")); assert_eq!(zone("/x.org/2020/Europe/Berlin", None).name(), Some("Europe/Berlin"));
        let m = zone("Mine", Some(&e.top)); for s in [1_790_000_000, 1_800_000_000, 1_814_000_000] { assert_eq!((m.clock(s), m.stamp(m.clock(s))), (z.clock(s), s)); }
        // over the night the clocks change it still lasts as long as it was made
        let n = Event::read("BEGIN:VCALENDAR\nBEGIN:VEVENT\nDTSTART;TZID=America/Chicago:20270313T220000\nDTEND;TZID=America/Chicago:20270314T060000\nEND:VEVENT\nEND:VCALENDAR").unwrap().at("").unwrap(); assert_eq!((n.long, n.start.add(n.long).wall()), (7 * 3600, d("20270314T060000")));
    }
}
