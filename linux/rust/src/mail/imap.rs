// The language of mailboxes on a server, IMAP (RFC 3501), as much of it as is needed, always over TLS
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{No, Res, message::from_base64, store::Flags};
use openssl::ssl::{SslConnector, SslMethod, SslVerifyMode, SslVersion};
use std::io::{self, Read, Write};
use std::net::{TcpStream, ToSocketAddrs};
use std::time::{Duration, Instant};

const PATIENCE: Duration = Duration::from_secs(60);
/// What a server may say in one answer, and in one line of it
const MOST: usize = 1 << 30;
const LONGEST: usize = 50_000_000;

pub trait Both: Read + Write + Send {}
impl<T: Read + Write + Send> Both for T {}

pub fn reach(host: &str, port: u16, wait: Duration) -> io::Result<TcpStream> {
    let mut last = io::Error::new(io::ErrorKind::NotFound, "there is no such server");
    for a in (host, port).to_socket_addrs()? {
        match TcpStream::connect_timeout(&a, wait) { Ok(s) => { s.set_read_timeout(Some(PATIENCE))?; s.set_write_timeout(Some(PATIENCE))?; let _ = s.set_nodelay(true); return Ok(s); } Err(e) => last = e }
    }
    Err(last)
}
/// The same line, from here on read by nobody else. The server has to prove that it is the one with this name.
pub fn secure(host: &str, s: TcpStream) -> Res<Box<dyn Both>> {
    let broken = |e: openssl::error::ErrorStack| No::Broken(format!("TLS: {e}"));
    let mut b = SslConnector::builder(SslMethod::tls_client()).map_err(broken)?;
    b.set_min_proto_version(Some(SslVersion::TLS1_2)).map_err(broken)?; b.set_verify(SslVerifyMode::PEER);
    let c = b.build().configure().map_err(broken)?;
    match c.connect(host, s) {
        Ok(s) => Ok(Box::new(s)),
        Err(openssl::ssl::HandshakeError::Failure(m)) if m.ssl().verify_result() != openssl::x509::X509VerifyResult::OK => Err(No::Stranger),
        Err(e) => Err(No::Line(format!("TLS: {e}"))),
    }
}

/// One answer that belongs to no question: its text, and what was sent as it is. In the text a literal is {}.
#[derive(Debug, Default, Clone)]
pub struct Said { pub text: String, pub data: Vec<Vec<u8>> }
/// A piece of a question.
pub enum Say<'a> { /// as it is
    Word(&'a str), /// a name or a password
    Name(&'a str), Data(&'a [u8]) }
use Say::{Data, Name, Word};

pub struct Imap { line: Box<dyn Both>, pub tcp: TcpStream, held: Vec<u8>, at: usize, count: u32, pub can: Vec<String> }

fn latin(b: &[u8]) -> String { b.iter().map(|&c| c as char).collect() }
fn bytes(t: &str) -> Vec<u8> { if t.chars().all(|c| (c as u32) < 256) { t.chars().map(|c| c as u8).collect() } else { t.as_bytes().to_vec() } }

impl Imap {
    pub fn open(host: &str, port: u16, login: &str, password: &str) -> Res<Imap> {
        let tcp = reach(host, port, PATIENCE)?; let own = tcp.try_clone()?;
        let mut c = if port == 143 {
            let mut c = Imap { line: Box::new(tcp.try_clone()?), tcp: own, held: vec![], at: 0, count: 0, can: vec![] };
            c.reply()?; c.ask(&[Word("STARTTLS")])?;
            // what came before the line was safe could be from anybody
            if c.at < c.held.len() { return Err(No::Stranger); }
            c.line = secure(host, tcp)?; c
        } else {
            let mut c = Imap { line: secure(host, tcp)?, tcp: own, held: vec![], at: 0, count: 0, can: vec![] }; c.reply()?; c
        };
        c.ask(&[Word("LOGIN"), Name(login), Word(" "), Name(password)]).map_err(|e| match e { No::Server(_) => No::Password, e => e })?;
        c.can = c.ask(&[Word("CAPABILITY")])?.iter().filter_map(|s| s.text.strip_prefix("CAPABILITY ")).flat_map(|t| t.split(' ').map(str::to_ascii_uppercase).collect::<Vec<_>>()).collect();
        Ok(c)
    }
    pub fn able(&self, what: &str) -> bool { self.can.iter().any(|c| c == what) }

    fn fill(&mut self) -> io::Result<()> {
        if self.at > 0 && self.at == self.held.len() { self.held.clear(); self.at = 0; }
        let mut b = [0u8; 16384];
        match self.line.read(&mut b)? { 0 => Err(io::Error::new(io::ErrorKind::UnexpectedEof, "the server hung up")), n => { self.held.extend_from_slice(&b[..n]); Ok(()) } }
    }
    fn text_line(&mut self) -> io::Result<Vec<u8>> {
        let mut from = self.at;
        loop {
            if let Some(i) = self.held[from..].iter().position(|&c| c == b'\n') { let l = self.held[self.at..from + i].strip_suffix(b"\r").unwrap_or(&self.held[self.at..from + i]).to_vec(); self.at = from + i + 1; return Ok(l); }
            let seen = self.held.len() - self.at;
            if seen > LONGEST { return Err(io::Error::other("a line without an end")); }
            self.fill()?; from = self.at + seen;
        }
    }
    fn exactly(&mut self, n: usize) -> io::Result<Vec<u8>> {
        while self.held.len() - self.at < n { self.fill()?; }
        let d = self.held[self.at..self.at + n].to_vec(); self.at += n;
        // a large message does not stay in the way
        if self.at > 1 << 20 { self.held.drain(..self.at); self.at = 0; }
        Ok(d)
    }
    /// One whole answer.
    fn reply(&mut self) -> Res<Said> {
        let (mut s, mut size) = (Said::default(), 0);
        loop {
            let l = latin(&self.text_line()?);
            let n = l.strip_suffix('}').and_then(|l| l.rsplit_once('{')).and_then(|(b, n)| Some((b.len(), n.trim_end_matches('+').parse::<usize>().ok()?)));
            let Some((before, n)) = n else { s.text += &l; return Ok(s) };
            size += n; if size > MOST { return Err(No::Line("an answer that is too large".into())); }
            s.text += &l[..before]; s.text += "{}"; let d = self.exactly(n)?; s.data.push(d);
        }
    }
    fn send(&mut self, b: &[u8]) -> Res<()> { self.line.write_all(b)?; self.line.flush()?; Ok(()) }

    /// Asks, and gives what was said until the answer. A no is an error.
    pub fn ask(&mut self, what: &[Say]) -> Res<Vec<Said>> {
        self.count += 1; let tag = format!("A{}", self.count); let mut b = format!("{tag} ").into_bytes(); let mut said = vec![];
        for (i, w) in what.iter().enumerate() {
            let d = match w {
                Word(t) => { b.extend_from_slice(t.as_bytes()); if i == 0 && what.len() > 1 && !t.ends_with(' ') { b.push(b' '); } continue; }
                Name(t) => {
                    let n = bytes(t);
                    if n.iter().all(|c| (32..127).contains(c)) { b.push(b'"'); for c in n { if matches!(c, b'"' | b'\\') { b.push(b'\\'); } b.push(c); } b.push(b'"'); continue; }
                    n
                }
                Data(d) => d.to_vec(),
            };
            b.extend(format!("{{{}}}\r\n", d.len()).bytes()); self.send(&b)?; b.clear();
            loop { let s = self.reply()?; if s.text.starts_with('+') { break; } if let Some(r) = s.text.strip_prefix(&format!("{tag} ")) { return Err(No::Server(r.to_string())); } said.push(s); }
            b.extend(d);
        }
        b.extend(b"\r\n"); self.send(&b)?; self.until(&tag, said)
    }
    fn until(&mut self, tag: &str, mut said: Vec<Said>) -> Res<Vec<Said>> {
        loop {
            let mut s = self.reply()?;
            if let Some(t) = s.text.strip_prefix("* ") {
                if t.get(..4).is_some_and(|t| t.eq_ignore_ascii_case("BYE ")) && self.count > 0 { return Err(No::Line(format!("the server says good bye: {}", &t[4..]))); }
                s.text = t.to_string(); said.push(s);
            } else if let Some(r) = s.text.strip_prefix(tag).and_then(|r| r.strip_prefix(' ')) {
                return if r.get(..2).is_some_and(|o| o.eq_ignore_ascii_case("OK")) { Ok(said) } else { Err(No::Server(r.chars().take(200).collect())) };
            }
        }
    }
    /// Opens a mailbox. How many messages it has, and the numbers it goes by.
    pub fn select(&mut self, name: &str, only_look: bool) -> Res<(i64, i64, i64)> {
        let s = self.ask(&[Word(if only_look { "EXAMINE" } else { "SELECT" }), Name(name)])?;
        let code = |k: &str| s.iter().find_map(|s| s.text.split_once(&format!("[{k} "))?.1.split(']').next()?.trim().parse().ok()).unwrap_or(0);
        Ok((s.iter().filter_map(|s| s.text.strip_suffix(" EXISTS")?.parse().ok()).next_back().unwrap_or(0), code("UIDVALIDITY"), code("UIDNEXT")))
    }
    pub fn fetch(&mut self, uids: &str, what: &str) -> Res<Vec<Said>> { Ok(self.ask(&[Word(&format!("UID FETCH {uids} {what}"))])?.into_iter().filter(|s| s.text.split(' ').nth(1).is_some_and(|w| w.eq_ignore_ascii_case("FETCH"))).collect()) }
    pub fn append(&mut self, name: &str, flags: &str, raw: &[u8]) -> Res<()> { self.ask(&[Word("APPEND"), Name(name), Word(&format!(" {flags} ")), Data(raw)]).map(|_| ()) }
    /// Waits for news in the mailbox that is open. `each` hears every kind and says whether to go on, also when it was quiet for some seconds.
    pub fn idle(&mut self, at_most: Duration, each: &mut dyn FnMut(Option<&str>) -> bool) -> Res<()> {
        self.count += 1; let tag = format!("A{}", self.count); self.send(format!("{tag} IDLE\r\n").as_bytes())?;
        loop { let s = self.reply()?; if s.text.starts_with('+') { break; } if s.text.starts_with(&tag) { return Err(No::Server(s.text)); } }
        self.tcp.set_read_timeout(Some(Duration::from_secs(15)))?; let began = Instant::now(); let mut on = true;
        while on && began.elapsed() < at_most {
            // a line that came in part stays held, so nothing is lost when the time is over
            if !self.held[self.at..].contains(&b'\n') {
                match self.fill() { Ok(()) => {} Err(e) if matches!(e.kind(), io::ErrorKind::WouldBlock | io::ErrorKind::TimedOut) => { on = each(None); } Err(e) => return Err(e.into()) }
                continue;
            }
            self.tcp.set_read_timeout(Some(PATIENCE))?; let s = self.reply()?; self.tcp.set_read_timeout(Some(Duration::from_secs(15)))?;
            if s.text.starts_with("* BYE") { return Err(No::Line("the server says good bye".into())); }
            on = each(s.text.split(' ').nth(2));
        }
        self.tcp.set_read_timeout(Some(PATIENCE))?; self.send(b"DONE\r\n")?; self.until(&tag, vec![]).map(|_| ())
    }
    pub fn good_bye(mut self) { let _ = self.send(b"Z LOGOUT\r\n"); }
}

/// A number behind its name in the answer to a FETCH.
pub fn number(name: &str, t: &str) -> i64 {
    t.match_indices(name).filter(|(i, _)| *i == 0 || !t.as_bytes()[i - 1].is_ascii_alphanumeric()).find_map(|(i, _)| { let r = t[i + name.len()..].strip_prefix(' ')?; r[..r.find(|c: char| !c.is_ascii_digit()).unwrap_or(r.len())].parse().ok() }).unwrap_or(0)
}
pub fn flags(t: &str) -> Flags {
    let f: Vec<&str> = t.split_once("FLAGS (").and_then(|(_, r)| r.split(')').next()).unwrap_or("").split(' ').collect(); let has = |n: &str| f.iter().any(|x| x.eq_ignore_ascii_case(n));
    Flags { seen: has("\\Seen"), flagged: has("\\Flagged"), answered: has("\\Answered") }
}
/// The answer to LIST: flags, what stands between the levels, and the name as the server writes it.
pub fn listed(s: &Said) -> Option<(Vec<String>, Option<char>, String)> {
    let r = s.text.strip_prefix("LIST (")?; let (f, r) = r.split_once(") ")?;
    let (between, r) = if let Some(r) = r.strip_prefix("NIL ") { (None, r) } else { let r = r.strip_prefix('"')?; let r = r.strip_prefix('\\').unwrap_or(r); let c = r.chars().next()?; (Some(c), r[c.len_utf8()..].strip_prefix("\" ")?) };
    let name = if r == "{}" { latin(s.data.first()?) } else if let Some(q) = r.strip_prefix('"') { let (mut o, mut i) = (String::new(), q.strip_suffix('"')?.chars()); while let Some(c) = i.next() { o.extend(if c == '\\' { i.next() } else { Some(c) }); } o } else { r.to_string() };
    Some((f.to_ascii_lowercase().split(' ').map(str::to_string).collect(), between, name))
}
/// The name of a mailbox for people. On the server other letters are in a base64 of their own (RFC 3501, 5.1.3).
pub fn readable(raw: &str) -> String {
    let (mut o, mut r) = (String::new(), raw);
    while let Some((a, b)) = r.split_once('&') {
        o += a; let Some((c, d)) = b.split_once('-') else { o.push('&'); r = b; break }; r = d;
        if c.is_empty() { o.push('&'); continue; }
        let u: Vec<u16> = from_base64(c.replace(',', "/").as_bytes()).chunks_exact(2).map(|p| u16::from_be_bytes([p[0], p[1]])).collect(); o += &String::from_utf16_lossy(&u);
    }
    o + r
}

#[cfg(test)]
mod tests {
    use super::*;
    fn s(t: &str) -> Said { Said { text: t.into(), data: vec![b"a b".to_vec()] } }
    #[test]
    fn answers() {
        let t = "5 FETCH (UID 71 FLAGS (\\Seen $Forwarded) RFC822.SIZE 1234 BODY[HEADER] {})";
        assert_eq!((number("UID", t), number("RFC822.SIZE", t), number("SIZE", "XSIZE 4")), (71, 1234, 0)); assert_eq!(flags(t), Flags { seen: true, ..Flags::default() });
        assert_eq!(listed(&s("LIST (\\HasNoChildren \\Sent) \"/\" \"Sent \\\"x\\\"\"")), Some((vec!["\\hasnochildren".into(), "\\sent".into()], Some('/'), "Sent \"x\"".into())));
        assert_eq!(listed(&s("LIST () \"\\\\\" INBOX")).unwrap().1, Some('\\')); assert_eq!(listed(&s("LIST () NIL {}")).unwrap().2, "a b"); assert_eq!(listed(&s("LIST (")), None);
    }
    #[test]
    fn names() { assert_eq!((readable("Entw&APw-rfe"), readable("A &- B"), readable("&"), readable("&AP")), ("Entwürfe".into(), "A & B".into(), "&".into(), "&AP".into())); }
}
