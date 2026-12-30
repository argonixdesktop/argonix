// The language of calendar servers: HTTP with a name and a password over TLS, and answers in XML (RFC 4918, RFC 4791)
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use crate::assistant::web::parts;
use crate::mail::{No, imap::{Both, reach, secure}, message::{from_percent, to_base64}, refused};
use std::io::{Read, Write};
use std::time::Duration;

const LARGEST: usize = 64 << 20;
pub const SPACES: &str = r#"xmlns:d="DAV:" xmlns:c="urn:ietf:params:xml:ns:caldav" xmlns:s="http://calendarserver.org/ns/" xmlns:a="http://apple.com/ns/ical/""#;

/// Why a server did not do it.
#[derive(Debug, PartialEq)]
pub enum Not { /// It said no, with this number
    Refusal(u16), /// There are no calendars
    Calendars, Other(No) }
impl From<No> for Not { fn from(n: No) -> Self { Not::Other(n) } }
impl From<std::io::Error> for Not { fn from(e: std::io::Error) -> Self { Not::Other(e.into()) } }
pub type Res<T> = Result<T, Not>;
fn line<T>(t: impl Into<String>) -> Res<T> { Err(Not::Other(No::Line(t.into()))) }

// --- addresses

#[derive(Debug, Clone, PartialEq)]
pub struct Url { pub secure: bool, pub host: String, pub port: u16, pub path: String, pub query: String }
/// Where the path begins.
fn after_host(u: &str) -> usize { u.find("://").map_or(0, |i| i + 3 + u[i + 3..].find(['/', '?', '#']).unwrap_or(u.len() - i - 3)) }
impl Url {
    pub fn read(u: &str) -> Option<Url> {
        let at = after_host(u); let (scheme, host, port) = parts(&u[..at])?; let secure = match &scheme[..] { "https" => true, "http" => false, _ => return None };
        let r = u[at..].split('#').next()?; let (p, q) = r.split_once('?').unwrap_or((r, "")); Some(Url { secure, host, port: port.unwrap_or(if secure { 443 } else { 80 }), path: if p.is_empty() { "/".into() } else { p.into() }, query: q.into() })
    }
    fn wire(&self) -> String {
        let go = |t: &str| t.bytes().map(|b| if b.is_ascii_alphanumeric() || b"/%:@!$&'()*+,;=~-._?".contains(&b) { (b as char).to_string() } else { format!("%{b:02X}") }).collect::<String>();
        if self.query.is_empty() { go(&self.path) } else { format!("{}?{}", go(&self.path), go(&self.query)) }
    }
}
/// An address as it is meant on the page `base`.
pub fn join(base: &str, to: &str) -> String {
    let to = to.trim(); if to.is_empty() { return base.into(); } if to.contains("://") && !to.starts_with('/') { return to.into(); }
    let at = after_host(base); if let Some(r) = to.strip_prefix("//") { return format!("{}//{r}", &base[..=base.find(':').unwrap_or(0)]); }
    let path = base[at..].split(['?', '#']).next().unwrap_or("");
    let (path, rest) = if to.starts_with('/') { (to.to_string(), "") } else if to.starts_with('?') { (path.to_string(), to) } else { (format!("{}{to}", &path[..path.rfind('/').map_or(0, |i| i + 1)]), "") };
    let (p, q) = path.split_at(path.find(['?', '#']).unwrap_or(path.len())); let mut o: Vec<&str> = vec![]; let many = p.split('/').count();
    for (i, s) in p.split('/').enumerate() { match s { "." | ".." => { if s == ".." && o.len() > 1 { o.pop(); } if i + 1 == many { o.push(""); } } s => o.push(s) } }
    let p = o.join("/"); format!("{}{}{p}{q}{rest}", &base[..at], if p.starts_with('/') { "" } else { "/" })
}
pub fn path_of(u: &str) -> String { String::from_utf8_lossy(&from_percent(u[after_host(u)..].split(['?', '#']).next().unwrap_or(""))).into_owned() }
/// mail.example.org and dav.example.org belong together, other.org does not.
fn site_of(host: &str) -> String {
    if host.contains(':') || host.bytes().all(|c| c.is_ascii_digit() || c == b'.') { return host.into(); }
    let p: Vec<&str> = host.split('.').collect(); let n = p.len(); p[n.saturating_sub(if n > 2 && p[n - 1].len() == 2 && p[n - 2].len() <= 3 { 3 } else { 2 })..].join(".")
}

// --- one question

#[derive(Debug, Default)]
pub struct Reply { pub status: u16, headers: Vec<(String, String)>, pub body: Vec<u8> }
impl Reply {
    pub fn header(&self, n: &str) -> &str { self.headers.iter().find(|(k, _)| k == n).map_or("", |(_, v)| v) }
    pub fn every<'a>(&'a self, n: &'a str) -> impl Iterator<Item = &'a str> { self.headers.iter().filter(move |(k, _)| k == n).map(|(_, v)| &v[..]) }
    fn on(&self) -> Option<&str> { let l = self.header("location"); (matches!(self.status, 301 | 302 | 303 | 307 | 308) && !l.is_empty()).then_some(l) }
}
struct Line { line: Box<dyn Both>, held: Vec<u8> }
impl Line {
    fn open(u: &Url, wait: Duration) -> Res<Line> { let tcp = reach(&u.host, u.port, wait)?; tcp.set_read_timeout(Some(wait))?; Ok(Line { line: if u.secure { secure(&u.host, tcp)? } else { Box::new(tcp) }, held: vec![] }) }
    fn more(&mut self) -> Res<bool> { let mut b = [0u8; 16384]; let n = self.line.read(&mut b)?; self.held.extend_from_slice(&b[..n]); Ok(n > 0) }
    fn take(&mut self, n: usize) -> Res<Vec<u8>> { while self.held.len() < n { if !self.more()? { return line("the answer broke off"); } } Ok(self.held.drain(..n).collect()) }
    fn text(&mut self) -> Res<String> {
        let mut from = 0;
        loop {
            if let Some(i) = self.held[from..].iter().position(|&c| c == b'\n') { let l = self.take(from + i + 1)?; return Ok(String::from_utf8_lossy(&l).trim_end().to_string()); }
            from = self.held.len(); if from > 1 << 16 || !self.more()? { return line("no answer"); }
        }
    }
    /// The answer, and whether the line can be used again. An error says whether anything at all came back.
    fn ask(&mut self, method: &str, u: &Url, body: Option<&[u8]>, headers: &[(&str, &str)]) -> Result<(Reply, bool), (Not, bool)> {
        let usual = u.port == if u.secure { 443 } else { 80 }; let host = if u.host.contains(':') { format!("[{}]", u.host) } else { u.host.clone() };
        let mut h = format!("{method} {} HTTP/1.1\r\nHost: {host}{}\r\nUser-Agent: Argonix-Calendar/1\r\n", u.wire(), if usual { String::new() } else { format!(":{}", u.port) });
        for (k, v) in headers { if v.contains(char::is_control) { return Err((Not::Other(No::Broken("a line inside a header".into())), true)); } h += &format!("{k}: {v}\r\n"); }
        if let Some(b) = body { h += &format!("Content-Length: {}\r\n", b.len()); }
        let mut b = (h + "\r\n").into_bytes(); b.extend_from_slice(body.unwrap_or_default());
        self.line.write_all(&b).and_then(|()| self.line.flush()).map_err(|e| (e.into(), false))?;
        while self.held.is_empty() { match self.more() { Ok(true) => {} Ok(false) => return Err((Not::Other(No::Line("the server hung up".into())), false)), Err(e) => return Err((e, false)) } }
        self.reply().map_err(|e| (e, true))
    }
    fn reply(&mut self) -> Res<(Reply, bool)> {
        let mut r = Reply::default(); let mut old;
        loop {
            let l = self.text()?; let mut w = l.split(' '); old = match w.next() { Some("HTTP/1.1") => false, Some("HTTP/1.0") => true, _ => return line("this is no web server") }; r.status = w.next().and_then(|n| n.parse().ok()).unwrap_or(0); r.headers.clear();
            loop { let l = self.text()?; if l.is_empty() { break; } if r.headers.len() > 200 { return line("too many headers"); } if let Some((k, v)) = l.split_once(':') { r.headers.push((k.trim().to_ascii_lowercase(), v.trim().to_string())); } }
            if r.status >= 200 { break; }
        }
        let mut again = !old && !r.header("connection").eq_ignore_ascii_case("close");
        if matches!(r.status, 204 | 304) { return Ok((r, again)); }
        if r.header("transfer-encoding").to_ascii_lowercase().contains("chunked") {
            loop {
                let l = self.text()?; let Ok(n) = usize::from_str_radix(l.split(';').next().unwrap_or("").trim(), 16) else { return line("a broken answer") };
                if n == 0 { while !self.text()?.is_empty() {} break; } if n > LARGEST || r.body.len() + n > LARGEST { return line("too much"); }
                let d = self.take(n)?; r.body.extend(d); self.text()?;
            }
        } else if let Ok(n) = r.header("content-length").parse::<usize>() { if n > LARGEST { return line("too much"); } r.body = self.take(n)?; }
        else { again = false; while self.more()? { if self.held.len() > LARGEST { return line("too much"); } } r.body = std::mem::take(&mut self.held); }
        Ok((r, again))
    }
}
/// Asks once, on a line of its own, and goes where it is sent on to. The address it ended at comes back too.
pub fn once(method: &str, url: &str, body: Option<&str>, headers: &[(&str, &str)], seconds: u64, plain: bool) -> Res<(String, Reply)> {
    let mut url = url.to_string();
    for _ in 0..6 {
        let Some(u) = Url::read(&url).filter(|u| u.secure || plain) else { return Ok(refused("That is not the address of a calendar.")?) };
        let (r, _) = Line::open(&u, Duration::from_secs(seconds))?.ask(method, &u, body.map(str::as_bytes), headers).map_err(|e| e.0)?;
        if let Some(l) = r.on() { url = join(&url, l); continue; } return Ok((url, r));
    }
    Ok(refused("This address leads in circles.")?)
}

// --- XML

/// The names are d: for WebDAV, c: for calendars, s: for the calendar server's own and a: for Apple's.
#[derive(Debug, Default)]
pub struct Node { pub name: String, pub attributes: Vec<(String, String)>, pub text: String, pub inside: Vec<Node> }
impl Node {
    pub fn get(&self, n: &str) -> Option<&Node> { self.inside.iter().find(|x| x.name == n) }
    pub fn trimmed(&self) -> &str { self.text.trim() }
    pub fn href(&self) -> &str { self.get("d:href").map_or("", Node::trimmed) }
}
fn plain(t: &str) -> String {
    let t = t.replace("\r\n", "\n").replace('\r', "\n"); let mut o = String::with_capacity(t.len()); let mut r = &t[..];
    while let Some(i) = r.find('&') {
        o += &r[..i]; r = &r[i + 1..]; let Some(e) = r.find(';').filter(|e| *e < 12) else { o.push('&'); continue }; let n = &r[..e];
        let c = match n { "amp" => Some('&'), "lt" => Some('<'), "gt" => Some('>'), "quot" => Some('"'), "apos" => Some('\''), _ => n.strip_prefix('#').and_then(|n| n.strip_prefix('x').map_or_else(|| n.parse().ok(), |h| u32::from_str_radix(h, 16).ok())).and_then(char::from_u32) };
        match c { Some(c) => { o.push(c); r = &r[e + 1..]; } None => o.push('&') }
    }
    o + r
}
pub fn escape(t: &str) -> String { t.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;") }
pub fn xml(t: &str) -> Option<Node> {
    // what is defined in the file itself is only ever used to make trouble
    if t.contains("<!DOCTYPE") || t.contains("<!ENTITY") { return None; }
    type Spaces = Vec<(String, String)>; let short = |u: &str| match u { "DAV:" => "d", "urn:ietf:params:xml:ns:caldav" => "c", "http://calendarserver.org/ns/" => "s", "http://apple.com/ns/ical/" => "a", _ => "?" };
    let mut open: Vec<(String, Node, Spaces)> = vec![]; let mut r = t; let mut top = None;
    while let Some(i) = r.find('<') {
        if let Some((_, n, _)) = open.last_mut() && n.inside.is_empty() { n.text += &plain(&r[..i]); }
        r = &r[i..];
        if let Some(c) = r.strip_prefix("<!--") { r = &c[c.find("-->")? + 3..]; continue; } if r.starts_with("<?") { r = &r[r.find("?>")? + 2..]; continue; }
        if let Some(c) = r.strip_prefix("<![CDATA[") { let e = c.find("]]>")?; if let Some((_, n, _)) = open.last_mut() { n.text += &c[..e]; } r = &c[e + 3..]; continue; }
        // a > inside of quotes does not end it
        let (mut q, mut e) = (None, None); for (i, c) in r.char_indices() { match (q, c) { (None, '>') => { e = Some(i); break; } (None, '"' | '\'') => q = Some(c), (Some(x), c) if x == c => q = None, _ => {} } }
        let (tag, rest) = (&r[1..e?], &r[e? + 1..]); r = rest;
        if let Some(n) = tag.strip_prefix('/') { let (m, x, _) = open.pop()?; if m != n.trim() { return None; } match open.last_mut() { Some(o) => o.1.inside.push(x), None => { top = Some(x); break; } } continue; }
        let (tag, alone) = tag.strip_suffix('/').map_or((tag, false), |t| (t, true)); let (name, mut a) = tag.split_at(tag.find(char::is_whitespace).unwrap_or(tag.len())); let mut n = Node::default(); let mut spaces = open.last().map_or(vec![], |o| o.2.clone());
        while let Some((k, v)) = a.split_once('=') { let v = v.trim_start(); let q = v.chars().next().filter(|c| "\"'".contains(*c))?; let e = v[1..].find(q)? + 1; let (k, w) = (k.trim(), plain(&v[1..e])); a = &v[e + 1..]; match k.strip_prefix("xmlns") { Some(p) if p.is_empty() || p.starts_with(':') => spaces.insert(0, (p.trim_start_matches(':').into(), w)), _ => n.attributes.push((k.into(), w)) } }
        let (p, l) = name.split_once(':').unwrap_or(("", name)); n.name = format!("{}:{l}", spaces.iter().find(|s| s.0 == p).map_or("?", |s| short(&s.1)));
        if alone { match open.last_mut() { Some(o) => o.1.inside.push(n), None => { top = Some(n); break; } } } else { if open.len() > 60 { return None; } open.push((name.into(), n, spaces)); }
    }
    top
}

// --- a server

/// One thing on the server with what was asked about it.
#[derive(Debug)]
pub struct Found { pub url: String, pub status: u16, pub about: Node }
impl Found { pub fn get(&self, n: &str) -> Option<&Node> { self.about.get(n) } pub fn text(&self, n: &str) -> &str { self.get(n).map_or("", Node::trimmed) } }

/// The password goes to the server that was meant and to others of the same provider.
pub struct Dav { pub base: String, site: String, login: String, line: Option<(String, u16, Line)> }
impl Dav {
    pub fn new(base: &str, login: &str, password: &str) -> Dav { Dav { base: base.into(), site: Url::read(base).map_or(String::new(), |u| site_of(&u.host)), login: format!("Basic {}", to_base64(format!("{login}:{password}").as_bytes())), line: None } }
    fn once(&mut self, method: &str, url: &str, body: Option<&str>, headers: &[(&str, &str)]) -> Res<Reply> {
        let u = Url::read(url).filter(|u| u.secure && site_of(&u.host) == self.site);
        let Some(u) = u else { return Ok(refused(format!("The server sends this computer on to {}. Your password was not sent there.", &url[..after_host(url)]))?) };
        let mut h = vec![("Authorization", &self.login[..]), ("Accept", "*/*")]; h.extend_from_slice(headers);
        loop {
            let old = self.line.take().filter(|l| l.0 == u.host && l.1 == u.port); let fresh = old.is_none(); let mut l = match old { Some(l) => l.2, None => Line::open(&u, Duration::from_secs(60))? };
            match l.ask(method, &u, body.map(str::as_bytes), &h) {
                Ok((r, again)) => { if again { self.line = Some((u.host, u.port, l)); } return Ok(r); }
                // a line left open too long is closed by the other side, that says nothing about the server
                Err((_, heard)) if !fresh && (!heard || ["PROPFIND", "REPORT", "GET"].contains(&method)) => {} Err((e, _)) => return Err(e),
            }
        }
    }
    pub fn ask(&mut self, method: &str, url: &str, body: Option<&str>, headers: &[(&str, &str)]) -> Res<(String, Reply)> {
        let mut url = join(&self.base, url);
        for _ in 0..6 {
            let r = self.once(method, &url, body, headers)?; if let Some(l) = r.on() { url = join(&url, l); continue; }
            return match r.status { 401 => Err(No::Password.into()), 429 | 500.. => line(format!("busy, {}", r.status)), 300.. => Err(Not::Refusal(r.status)), _ => Ok((url, r)) };
        }
        Err(Not::Refusal(310))
    }
    /// An answer with many parts, and the token that says how far it goes.
    pub fn about(&mut self, method: &str, url: &str, body: &str, depth: u8) -> Res<(Vec<Found>, Option<String>)> {
        let (url, r) = self.ask(method, url, Some(body), &[("Content-Type", "application/xml; charset=utf-8"), ("Depth", if depth == 0 { "0" } else { "1" })])?;
        let tree = xml(&String::from_utf8_lossy(&r.body)).ok_or(Not::Refusal(500))?; let token = tree.get("d:sync-token").map(|t| t.trimmed().to_string()).filter(|t| !t.is_empty()); let mut out = vec![];
        let code = |n: Option<&Node>| n.and_then(|s| s.text.split_whitespace().find_map(|w| w.parse::<u16>().ok().filter(|_| w.len() == 3))).unwrap_or(200);
        for x in tree.inside.into_iter().filter(|x| x.name == "d:response") {
            let (u, status) = (join(&url, x.href()), code(x.get("d:status"))); let mut about = Node::default();
            for s in x.inside.into_iter().filter(|s| s.name == "d:propstat" && code(s.get("d:status")) < 300) { for p in s.inside.into_iter().filter(|p| p.name == "d:prop") { about.inside.extend(p.inside); } }
            out.push(Found { url: u, status, about });
        }
        Ok((out, token))
    }
    pub fn find(&mut self, url: &str, names: &[&str], depth: u8) -> Res<Vec<Found>> { let n: String = names.iter().map(|n| format!("<{n}/>")).collect(); Ok(self.about("PROPFIND", url, &format!(r#"<?xml version="1.0" encoding="utf-8"?><d:propfind {SPACES}><d:prop>{n}</d:prop></d:propfind>"#), depth)?.0) }
}

/// Whether there is a calendar server at all, asked without a word about who asks.
pub fn offers(url: &str) -> Option<String> {
    let (u, r) = once("PROPFIND", url, Some(r#"<?xml version="1.0"?><propfind xmlns="DAV:"><prop><current-user-principal/></prop></propfind>"#), &[("Depth", "0"), ("Content-Type", "application/xml")], 8, false).ok()?;
    (r.status == 207 || r.status == 401 && r.every("www-authenticate").any(|v| v.to_ascii_lowercase().contains("basic"))).then_some(u)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn addresses() {
        let b = "https://a.example.org:8443/dav/me/?x=1"; for (t, w) in [("cal/", "/dav/me/cal/"), ("/x y", "/x y"), ("../o", "/dav/o"), ("../../../..", "/"), ("?q", "/dav/me/?q"), ("", "/dav/me/?x=1")] { assert_eq!(join(b, t), format!("https://a.example.org:8443{w}")); }
        assert_eq!(join(b, "//b.org/z"), "https://b.org/z"); assert_eq!(join(b, "http://c.org"), "http://c.org"); assert_eq!(join("https://a.org", "b"), "https://a.org/b"); assert_eq!(path_of("https://a.org/x%20y/?q"), "/x y/");
        let u = Url::read("https://a.org/x y/%20ü?q=\n").unwrap(); assert_eq!(u.wire(), "/x%20y/%20%C3%BC?q=%0A"); assert!(Url::read("file:///etc/passwd").is_none() && Url::read("https://a@b.org/").is_none());
        for (a, b, same) in [("dav.example.org", "p12.example.org", true), ("a.co.uk", "b.co.uk", false), ("x.a.co.uk", "y.a.co.uk", true), ("1.2.3.4", "9.9.3.4", false), ("a.org", "a.org.evil.net", false)] { assert_eq!(site_of(a) == site_of(b), same, "{a} {b}"); }
    }
    #[test]
    fn answers() {
        let n = xml("<?xml version=\"1.0\"?>\n<multistatus xmlns=\"DAV:\" xmlns:C='urn:ietf:params:xml:ns:caldav'><!-- <x> --><response a=\"1>2\"><href> /a&amp;b </href><C:calendar-data><![CDATA[a<b]]>&#13;&lt;\r\n</C:calendar-data><C:x xmlns:C=\"other\"/></response></multistatus>").unwrap();
        let r = n.get("d:response").unwrap(); assert_eq!((r.href(), &r.get("c:calendar-data").unwrap().text[..], &r.inside[2].name[..]), ("/a&b", "a<b\r<\n", "?:x")); assert_eq!(plain("&bogus; & &#xfffffff;"), "&bogus; & &#xfffffff;");
        for b in ["", "<a>", "<a></b>", "<!DOCTYPE a><a/>", "<a", "<a x=y/>", &"<a>".repeat(100)] { assert!(xml(b).is_none(), "{b}"); }
    }
}
