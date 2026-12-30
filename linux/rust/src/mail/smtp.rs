// Hands a message to the server that sends it, SMTP (RFC 5321), always over TLS
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{No, Res, imap::{Both, reach, secure}, message::to_base64};
use std::io::{Read, Write};
use std::time::Duration;

pub struct Smtp { line: Box<dyn Both>, held: Vec<u8>, can: Vec<String> }
/// How it ended.
pub enum Sent { /// To all but these
    Yes(Vec<String>), No(String), /// None of these is known there
    Nobody(Vec<String>) }

impl Smtp {
    pub fn open(host: &str, port: u16, login: &str, password: &str) -> Res<Smtp> {
        let tcp = reach(host, port, Duration::from_secs(60))?;
        let mut s = if matches!(port, 25 | 587) {
            let mut s = Smtp { line: Box::new(tcp.try_clone()?), held: vec![], can: vec![] }; s.good(None)?; s.hello()?; s.good(Some("STARTTLS"))?;
            if !s.held.is_empty() { return Err(No::Stranger); }
            s.line = secure(host, tcp)?; s
        } else { let mut s = Smtp { line: secure(host, tcp)?, held: vec![], can: vec![] }; s.good(None)?; s };
        s.hello()?;
        let how = s.can.iter().find_map(|c| c.strip_prefix("AUTH ")).unwrap_or("PLAIN").to_string();
        let r = if how.split(' ').any(|h| h == "PLAIN") || !how.split(' ').any(|h| h == "LOGIN") { s.ask(&format!("AUTH PLAIN {}", to_base64(format!("\0{login}\0{password}").as_bytes())))? }
            else { s.ask("AUTH LOGIN")?; s.ask(&to_base64(login.as_bytes()))?; s.ask(&to_base64(password.as_bytes()))? };
        match r.0 { 200..300 => Ok(s), 421 | 454 => Err(No::Line(r.1)), _ => Err(No::Password) }
    }
    fn hello(&mut self) -> Res<()> { let (n, t) = self.ask("EHLO [127.0.0.1]")?; if n != 250 { return Err(No::Line(t)); } self.can = t.lines().skip(1).map(str::to_ascii_uppercase).collect(); Ok(()) }
    fn good(&mut self, what: Option<&str>) -> Res<()> { let (n, t) = match what { Some(w) => self.ask(w)?, None => self.reply()? }; if (200..300).contains(&n) { Ok(()) } else { Err(No::Line(t)) } }
    fn reply(&mut self) -> Res<(u32, String)> {
        let mut all = vec![];
        loop {
            while !self.held.contains(&b'\n') {
                if self.held.len() > 1 << 16 { return Err(No::Line("a line without an end".into())); }
                let mut b = [0; 4096]; let n = self.line.read(&mut b)?; if n == 0 { return Err(No::Line("the server hung up".into())); } self.held.extend_from_slice(&b[..n]);
            }
            let i = self.held.iter().position(|&c| c == b'\n').unwrap_or(0); let l: Vec<u8> = self.held.drain(..=i).collect(); let l = String::from_utf8_lossy(&l).trim_end().to_string();
            let n = l.get(..3).and_then(|n| n.parse().ok()).ok_or_else(|| No::Line("this is no mail server".into()))?;
            all.push(l.get(4..).unwrap_or("").to_string()); if all.len() > 200 { return Err(No::Line("too many lines".into())); }
            if l.as_bytes().get(3) != Some(&b'-') { return Ok((n, all.join("\n"))); }
        }
    }
    fn ask(&mut self, t: &str) -> Res<(u32, String)> {
        // an address with a line in it would be a command of its own
        if t.contains(['\r', '\n']) { return Err(No::Broken("a line inside a line".into())); }
        self.line.write_all(format!("{t}\r\n").as_bytes())?; self.line.flush()?; self.reply()
    }
    pub fn send(&mut self, from: &str, to: &[String], raw: &[u8]) -> Res<Sent> {
        let more = if from.is_ascii() && to.iter().all(|t| t.is_ascii()) { "" } else if self.can.iter().any(|c| c == "SMTPUTF8") { " SMTPUTF8" } else { return Ok(Sent::No("it does not know addresses with such letters".into())) };
        let (n, t) = self.ask(&format!("MAIL FROM:<{from}>{more}"))?; if n >= 300 { return Ok(Sent::No(t)); }
        let mut not = vec![];
        for a in to { if self.ask(&format!("RCPT TO:<{a}>"))?.0 >= 300 { not.push(a.clone()); } }
        if not.len() == to.len() { return Ok(Sent::Nobody(not)); }
        let (n, t) = self.ask("DATA")?; if n != 354 { return Ok(Sent::No(t)); }
        let mut b = Vec::with_capacity(raw.len() + 100);
        for l in raw.split_inclusive(|&c| c == b'\n') { if l[0] == b'.' { b.push(b'.'); } b.extend_from_slice(l); }
        if !b.ends_with(b"\r\n") { b.extend(b"\r\n"); }
        b.extend(b".\r\n"); self.line.write_all(&b)?; self.line.flush()?;
        let (n, t) = self.reply()?; Ok(if n < 300 { Sent::Yes(not) } else { Sent::No(t) })
    }
    pub fn quit(mut self) { let _ = self.ask("QUIT"); }
}
