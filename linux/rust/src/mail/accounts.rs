// Where a provider's servers are, and the passwords: encrypted by systemd for this person on this computer, never written down in the clear
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{KEYS, No, Res, html::{Token, tokens, unescape}, imap::reach, refused};
use crate::{Run, assistant::{keep, web}, tail};
use std::path::PathBuf;
use std::time::Duration;

pub fn key_file(account: i64) -> PathBuf { KEYS.join(format!("{account}.cred")) }
pub fn keep_password(account: i64, password: &str) -> Res<()> {
    let r = Run::session("systemd-creds").args(["--user", &format!("--name=argonix-mail-{account}"), "encrypt", "-", "-"]).input(password.as_bytes()).seconds(30).done();
    match r {
        Ok(s) if s.ok() && !s.out.is_empty() => keep(&key_file(account), &s.out).or_else(|e| refused(format!("The password could not be stored safely: {e}"))),
        Ok(s) => refused(format!("The password could not be stored safely: {}", tail(&s.error(), 200))), Err(e) => refused(format!("The password could not be stored safely: {e}")),
    }
}
pub fn password_of(account: i64) -> Res<String> {
    let r = Run::session("systemd-creds").args(["--user", &format!("--name=argonix-mail-{account}"), "decrypt"]).args([key_file(account).as_os_str(), "-".as_ref()]).seconds(30).done();
    r.ok().filter(crate::Said::ok).and_then(|s| String::from_utf8(s.out).ok()).ok_or(No::Password)
}

#[derive(Debug, Clone, PartialEq)]
pub struct Servers { pub imap_host: String, pub imap_port: u16, pub smtp_host: String, pub smtp_port: u16, /// address, or local for what stands before the @
    pub user: String, pub note: Option<String>, pub provider: Option<String> }
fn at(imap: &str, smtp: &str, smtp_port: u16, note: Option<&str>, name: &str) -> Servers {
    Servers { imap_host: imap.into(), imap_port: 993, smtp_host: smtp.into(), smtp_port, user: "address".into(), note: note.map(Into::into), provider: Some(name.into()) }
}
impl Servers { pub fn json(&self) -> serde_json::Value { serde_json::json!({"imap_host": self.imap_host, "imap_port": self.imap_port, "smtp_host": self.smtp_host, "smtp_port": self.smtp_port, "user": self.user, "note": self.note, "provider": self.provider}) } }
fn known(domain: &str) -> Option<Servers> {
    let own = Some("app-password");
    Some(match domain {
        "gmail.com" | "googlemail.com" => at("imap.gmail.com", "smtp.gmail.com", 465, Some("app-password-google"), "Gmail"),
        "icloud.com" | "me.com" | "mac.com" => at("imap.mail.me.com", "smtp.mail.me.com", 587, Some("app-password-apple"), "iCloud"),
        "yahoo.com" | "ymail.com" | "rocketmail.com" => at("imap.mail.yahoo.com", "smtp.mail.yahoo.com", 465, Some("app-password-yahoo"), "Yahoo"),
        "fastmail.com" | "fastmail.fm" => at("imap.fastmail.com", "smtp.fastmail.com", 465, own, "Fastmail"),
        "aol.com" => at("imap.aol.com", "smtp.aol.com", 465, own, "AOL"), _ => return None,
    })
}
const MICROSOFT: [&str; 8] = ["outlook.com", "hotmail.com", "live.com", "msn.com", "outlook.de", "hotmail.co.uk", "hotmail.de", "hotmail.fr"];

/// What is in a config-v1.1.xml, see wiki.mozilla.org/Thunderbird:Autoconfiguration
fn configured(xml: &str, domain: &str) -> Option<Servers> {
    if xml.contains("<!DOCTYPE") || xml.contains("<!ENTITY") { return None; }
    #[derive(Default)] struct One { kind: String, host: String, port: u16, socket: String, user: String }
    let (mut now, mut tag, mut name) = (None::<(bool, One)>, String::new(), None); let (mut imap, mut smtp) = (None::<One>, None::<One>);
    tokens(xml, &mut |t| match t {
        Token::Open(n, a, _) => { if n == "incomingserver" || n == "outgoingserver" { now = Some((n.starts_with('i'), One { kind: a.into_iter().find(|(k, _)| k == "type").map_or(String::new(), |(_, v)| v), ..One::default() })); } tag = n; }
        Token::Text(t) => { let t = unescape(t).trim().to_string(); if t.is_empty() { return; } match (&mut now, tag.as_str()) { (Some((_, s)), "hostname") => s.host = t, (Some((_, s)), "port") => s.port = t.parse().unwrap_or(0), (Some((_, s)), "sockettype") => s.socket = t, (Some((_, s)), "username") => s.user = t, (None, "displayshortname") => name = Some(t), _ => {} } }
        Token::Close(n) => { tag.clear(); if (n == "incomingserver" || n == "outgoingserver") && let Some((incoming, s)) = now.take() && s.kind == if incoming { "imap" } else { "smtp" } && matches!(s.socket.as_str(), "SSL" | "STARTTLS") && s.port > 0 && !s.host.is_empty() { let to = if incoming { &mut imap } else { &mut smtp }; if to.is_none() { *to = Some(s); } } }
    });
    let (i, o) = (imap?, smtp?);
    Some(Servers { imap_host: i.host, imap_port: i.port, smtp_host: o.host, smtp_port: o.port, user: if i.user == "%EMAILLOCALPART%" { "local" } else { "address" }.into(), note: None, provider: Some(name.unwrap_or_else(|| domain.into())) })
}
/// The servers of an address. Only the domain is sent anywhere, never the address.
pub fn discover(address: &str) -> Res<Option<Servers>> {
    let bad = || No::Refused("That is not a full email address.".into());
    let (local, domain) = address.split_once('@').ok_or_else(bad)?; let end = domain.rsplit('.').next().unwrap_or("");
    if local.is_empty() || address.contains(char::is_whitespace) || !domain.contains('.') || domain.starts_with('.') || end.is_empty() || !domain.bytes().all(|c| c.is_ascii_alphanumeric() || b".-".contains(&c)) { return Err(bad()); }
    let domain = domain.to_ascii_lowercase();
    if MICROSOFT.contains(&domain.as_str()) { return refused("Outlook and Hotmail accounts need a sign-in in the browser, which Mail cannot do yet."); }
    if let Some(s) = known(&domain) { return Ok(Some(s)); }
    for url in [format!("https://autoconfig.{domain}/mail/config-v1.1.xml"), format!("https://autoconfig.thunderbird.net/v1.1/{domain}")] {
        let a = web::Ask { url, seconds: 6, follow: true, ..Default::default() }.send();
        if let Some(s) = a.ok().filter(web::Answer::ok).and_then(|a| a.read(200_000).ok()).and_then(|b| configured(&String::from_utf8_lossy(&b), &domain)) { return Ok(Some(s)); }
    }
    let there = |h: &str, p| reach(h, p, Duration::from_secs(3)).is_ok();
    let Some(imap) = ["imap", "mail"].iter().map(|n| format!("{n}.{domain}")).find(|h| there(h, 993)) else { return Ok(None) };
    for h in ["smtp", "mail"].iter().map(|n| format!("{n}.{domain}")) { for p in [465, 587] { if there(&h, p) { return Ok(Some(at(&imap, &h, p, None, &domain))); } } }
    Ok(None)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn found() {
        assert_eq!(discover("x@GMAIL.com").unwrap().unwrap().provider.as_deref(), Some("Gmail")); assert!(discover("x@hotmail.com").is_err() && discover("x").is_err() && discover("x@y").is_err() && discover("a b@c.d").is_err());
        let x = "<?xml version=\"1.0\"?><clientConfig><emailProvider id=\"x\"><displayShortName>X &amp; Y</displayShortName><incomingServer type=\"pop3\"><hostname>p.x</hostname><port>995</port><socketType>SSL</socketType></incomingServer><incomingServer type=\"imap\"><hostname>i.x</hostname><port>993</port><socketType>SSL</socketType><username>%EMAILLOCALPART%</username></incomingServer><outgoingServer type=\"smtp\"><hostname>s.x</hostname><port>587</port><socketType>STARTTLS</socketType></outgoingServer></emailProvider></clientConfig>";
        let s = configured(x, "x").unwrap(); assert_eq!((s.imap_host.as_str(), s.smtp_port, s.user.as_str(), s.provider.as_deref()), ("i.x", 587, "local", Some("X & Y"))); assert!(configured(&x.replace("STARTTLS", "plain"), "x").is_none());
    }
}
