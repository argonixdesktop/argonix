// What the service says, where anything may be missing, and how it is written for the person
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use crate::kit::{l, setting};
use serde_json::{Map, Value, json};

pub fn text<'a>(v: &'a Value, k: &str) -> &'a str { v[k].as_str().unwrap_or("") }
pub fn num(v: &Value, k: &str) -> i64 { match &v[k] { Value::Bool(b) => *b as i64, x => x.as_i64().or_else(|| x.as_f64().map(|f| f as i64)).unwrap_or(0) } }
pub fn list<'a>(v: &'a Value, k: &str) -> &'a [Value] { v[k].as_array().map_or(&[], |a| a) }
/// "Anna Berg", or the address of somebody without a name
pub fn person(v: &Value) -> &str { [text(v, "sender"), text(v, "name"), text(v, "address")].into_iter().find(|s| !s.is_empty()).unwrap_or_else(|| l("Unknown sender")) }

fn local(t: i64) -> libc::tm { unsafe { let mut m = std::mem::zeroed(); libc::localtime_r(&t, &mut m); m } }
fn said(how: &std::ffi::CStr, t: &libc::tm) -> String { let mut b = [0u8; 120]; let n = unsafe { libc::strftime(b.as_mut_ptr().cast(), b.len(), how.as_ptr(), t) }; String::from_utf8_lossy(&b[..n]).into_owned() }
fn clock(t: &libc::tm) -> String { said(if setting("AppleICUForce24HourTime") { c"%H:%M" } else { c"%-I:%M %p" }, t) }
enum Near { Today, Yesterday, Week, Year, Far }
fn near(when: i64, now: i64) -> Near {
    let (t, mut n) = (local(when), local(now)); (n.tm_hour, n.tm_min, n.tm_sec, n.tm_isdst) = (0, 0, 0, -1); let day = |back: i32| { let mut d = n; d.tm_mday -= back; unsafe { libc::mktime(&mut d) } };
    if when >= day(0) { Near::Today } else if when >= day(1) { Near::Yesterday } else if when >= day(6) { Near::Week } else if t.tm_year == n.tm_year { Near::Year } else { Near::Far }
}
pub fn short_date(when: i64) -> String {
    let t = local(when); match near(when, crate::kit::now() as i64) { Near::Today => clock(&t), Near::Yesterday => l("Yesterday").into(), Near::Week => said(c"%A", &t), Near::Year => said(c"%b %-d", &t), Near::Far => said(c"%b %-d, %Y", &t) }
}
pub fn long_date(when: i64) -> String { let t = local(when); format!("{} {} {}", said(c"%A, %B %-d, %Y", &t), l("at"), clock(&t)) }

fn unescaped(s: &str) -> Option<String> {
    let (b, mut out, mut i) = (s.as_bytes(), vec![], 0);
    while i < b.len() { if b[i] == b'%' { out.push(u8::from_str_radix(s.get(i + 1..i + 3)?, 16).ok()?); i += 3; } else { out.push(b[i]); i += 1; } } String::from_utf8(out).ok()
}
/// mailto:anna@example.org?subject=Hello&cc=...
pub fn mailto(url: &str) -> Value {
    let rest = if url.get(..7).is_some_and(|s| s.eq_ignore_ascii_case("mailto:")) { &url[7..] } else { url }; let (to, query) = rest.split_once('?').unwrap_or((rest, "")); let mut d = Map::new(); d.insert("to".into(), unescaped(to).unwrap_or_else(|| to.into()).into());
    for (k, v) in query.split('&').filter_map(|p| p.split_once('=')) {
        let k = k.to_lowercase(); let Some(v) = unescaped(v) else { continue };
        // a page may fill in what is seen before it is sent, nothing else: no attachments
        if !["to", "cc", "bcc", "subject", "body"].contains(&k.as_str()) { continue; }
        let had = d["to"].as_str().unwrap_or(""); let v = if k == "to" && !had.is_empty() { format!("{had}, {v}") } else { v }; d.insert(if k == "body" { "text".into() } else { k }, v.into());
    }
    json!(d)
}
/// where the address begins that is being typed
pub fn last_part(s: &str) -> usize {
    let (mut quoted, mut from) = (false, 0); for (i, c) in s.char_indices() { if c == '"' { quoted = !quoted; } else if (c == ',' || c == ';') && !quoted { from = i + 1; } } from + s[from..].len() - s[from..].trim_start_matches(' ').len()
}
/// Anna Berg <anna@example.org>, with quotes around a name that needs them
pub fn addressed(name: &str, address: &str) -> String {
    let n = name.replace('"', ""); if n.is_empty() { address.into() } else if n.contains([',', ';', '<', '>', '@', '(', ')', '.']) { format!("\"{n}\" <{address}>") } else { format!("{n} <{address}>") }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test] fn mail_links() {
        assert_eq!(mailto("MAILTO:anna@example.org?subject=Hello%20you&BODY=a%0Ab&attach=/etc/passwd"), json!({"to": "anna@example.org", "subject": "Hello you", "text": "a\nb"})); assert_eq!(mailto("mailto:?to=a@b.c&to=d@e.f")["to"], "a@b.c, d@e.f"); assert_eq!(mailto("mailto:a%ZZ")["to"], "a%ZZ"); assert_eq!(mailto("ä@b.c")["to"], "ä@b.c");
    }
    #[test] fn parts() { let s = "\"Berg, Anna\" <a@b.c>, to"; assert_eq!(&s[last_part(s)..], "to"); assert_eq!(last_part(""), 0); assert_eq!(last_part("a, "), 3); assert_eq!(addressed("Berg, A", "a@b.c"), "\"Berg, A\" <a@b.c>"); assert_eq!(addressed("", "a@b.c"), "a@b.c"); assert_eq!(addressed("Anna", "a@b.c"), "Anna <a@b.c>"); }
    #[test] fn days() { let now = 1798600000; assert!(matches!(near(now, now), Near::Today)); assert!(matches!(near(now - 86400, now), Near::Yesterday)); assert!(matches!(near(now - 3 * 86400, now), Near::Week)); assert!(matches!(near(now - 90 * 86400, now), Near::Year)); assert!(matches!(near(now - 500 * 86400, now), Near::Far)); }
    #[test] fn odd_values() { let v = json!({"a": true, "b": 3, "c": null, "d": "x", "e": 2.0}); assert_eq!((num(&v, "a"), num(&v, "b"), num(&v, "c"), num(&v, "e"), text(&v, "b"), text(&v, "d")), (1, 3, 0, 2, "", "x")); assert!(list(&v, "a").is_empty()); }
}
