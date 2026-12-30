// A draft made into a message as it goes over the wire
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{message::{people, to_base64, Person}, now, store::{Row, text}};
use crate::assistant::stamp;
use serde_json::Value;
use std::path::Path;

fn field<'a>(d: &'a Value, k: &str) -> &'a str { d[k].as_str().unwrap_or("") }
fn plain(t: &str) -> String { t.chars().map(|c| if c.is_control() { ' ' } else { c }).collect::<String>().split_whitespace().collect::<Vec<_>>().join(" ") }
/// Letters that are not ASCII in pieces every program can read.
fn coded(t: &str) -> String {
    let t = plain(t); if t.is_ascii() && !t.contains("=?") { return t; }
    let (mut out, mut piece) = (vec![], String::new());
    for c in t.chars() { if piece.len() + c.len_utf8() > 42 { out.push(std::mem::take(&mut piece)); } piece.push(c); }
    out.push(piece); out.iter().map(|p| format!("=?utf-8?b?{}?=", to_base64(p.as_bytes()))).collect::<Vec<_>>().join("\r\n ")
}
fn quoted(n: &str) -> String { if n.contains(|c: char| "()<>@,:;\".[]\\".contains(c)) { format!("\"{}\"", n.replace('\\', "\\\\").replace('"', "\\\"")) } else { n.to_string() } }
/// How a person is written in a header.
fn wired(p: &Person) -> String { let a = plain(&p.address); if p.name.is_empty() { a } else if p.name.is_ascii() { format!("{} <{a}>", quoted(&plain(&p.name))) } else { format!("{} <{a}>", coded(&p.name)) } }
/// The same for people to read and change.
pub fn shown(p: &[Person]) -> String { p.iter().map(|p| if p.name.is_empty() { p.address.clone() } else if p.name.is_ascii() { format!("{} <{}>", quoted(&p.name), p.address) } else { format!("\"{}\" <{}>", p.name.replace('"', ""), p.address) }).collect::<Vec<_>>().join(", ") }

/// Text that every server passes on unchanged: lines of 76 signs, everything unusual as =XX.
fn quotable(t: &str) -> String {
    let mut out = String::new();
    for l in t.split('\n') {
        let l = l.strip_suffix('\r').unwrap_or(l).as_bytes(); let mut n = 0;
        for (i, &c) in l.iter().enumerate() {
            let last = i + 1 == l.len(); let safe = (33..127).contains(&c) && c != b'=' || matches!(c, b' ' | b'\t') && !last;
            let w = if safe { 1 } else { 3 }; if n + w > if last { 76 } else { 75 } { out += "=\r\n"; n = 0; }
            if safe { out.push(c as char); } else { out += &format!("={c:02X}"); } n += w;
        }
        out += "\r\n";
    }
    out
}
fn part(kind: &str, t: &str) -> String { format!("Content-Type: text/{kind}; charset=\"utf-8\"\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\n{}", quotable(t)) }
fn kind_of(p: &Path) -> &'static str {
    match p.extension().and_then(|e| e.to_str()).unwrap_or("").to_ascii_lowercase().as_str() {
        "pdf" => "application/pdf", "zip" => "application/zip", "txt" | "log" => "text/plain", "html" | "htm" => "text/html", "csv" => "text/csv", "ics" => "text/calendar", "vcf" => "text/vcard", "jpg" | "jpeg" => "image/jpeg", "png" => "image/png",
        "gif" => "image/gif", "webp" => "image/webp", "svg" => "image/svg+xml", "heic" => "image/heic", "mp3" => "audio/mpeg", "wav" => "audio/x-wav", "mp4" => "video/mp4", "mov" => "video/quicktime", "json" => "application/json",
        "docx" => "application/vnd.openxmlformats-officedocument.wordprocessingml.document", "xlsx" => "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "pptx" => "application/vnd.openxmlformats-officedocument.presentationml.presentation",
        "doc" => "application/msword", "xls" => "application/vnd.ms-excel", "odt" => "application/vnd.oasis.opendocument.text", _ => "application/octet-stream",
    }
}
fn token() -> String { crate::random::<12>().map_or_else(|_| format!("{:x}", now().to_bits()), |b| b.iter().map(|b| format!("{b:02x}")).collect()) }
fn many(kind: &str, parts: &[String]) -> String { let b = format!("=_{}", token()); format!("Content-Type: multipart/{kind}; boundary=\"{b}\"\r\n\r\n{}--{b}--\r\n", parts.iter().map(|p| format!("--{b}\r\n{p}\r\n")).collect::<String>()) }

/// An Err is the name of a file that cannot be read.
pub fn message(d: &Value, account: &Row) -> Result<Vec<u8>, String> {
    let address = plain(text(account, "address")); let mut h = format!("From: {}\r\n", wired(&Person { name: text(account, "name").into(), address: address.clone() }));
    for (k, n) in [("to", "To"), ("cc", "Cc")] { let p = people(field(d, k)); if !p.is_empty() { h += &format!("{n}: {}\r\n", p.iter().map(wired).collect::<Vec<_>>().join(",\r\n ")); } }
    h += &format!("Subject: {}\r\nDate: {}\r\nMessage-ID: <{}@{}>\r\n", coded(field(d, "subject")), stamp("%a, %d %b %Y %H:%M:%S %z", now()), token(), address.rsplit('@').next().unwrap_or("localhost"));
    let to = plain(field(d, "reply_msgid"));
    if !to.is_empty() { let r = plain(field(d, "refs")); h += &format!("In-Reply-To: {to}\r\nReferences: {}\r\n", if r.is_empty() { to.clone() } else { r.replace(' ', "\r\n ") }); }
    h += "MIME-Version: 1.0\r\n";
    let mut body = part("plain", field(d, "text"));
    if !field(d, "html").is_empty() { body = many("alternative", &[body, part("html", field(d, "html"))]); }
    let mut all = vec![];
    for f in d["files"].as_array().into_iter().flatten().filter_map(Value::as_str).map(Path::new) {
        let name = f.file_name().and_then(|n| n.to_str()).unwrap_or("Attachment"); let b = std::fs::read(f).map_err(|_| name.to_string())?;
        let coded_name = if name.is_ascii() && !name.contains(['"', '\\']) && !name.contains(char::is_control) { format!("filename=\"{name}\"") }
            else { format!("filename*=utf-8''{}", name.bytes().map(|c| if c.is_ascii_alphanumeric() || b"-_.".contains(&c) { (c as char).to_string() } else { format!("%{c:02X}") }).collect::<String>()) };
        let b = to_base64(&b); let mut t = String::with_capacity(b.len() + b.len() / 38);
        for l in b.as_bytes().chunks(76) { t += std::str::from_utf8(l).unwrap_or(""); t += "\r\n"; }
        all.push(format!("Content-Type: {}\r\nContent-Transfer-Encoding: base64\r\nContent-Disposition: attachment; {coded_name}\r\n\r\n{t}", kind_of(f)));
    }
    if !all.is_empty() { all.insert(0, body); body = many("mixed", &all); }
    Ok((h + &body).into_bytes())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::mail::message::{Part, take_apart, words};
    #[test]
    fn there_and_back() {
        let a: Row = serde_json::from_value(serde_json::json!({"address": "jo@mail.test", "name": "Jö, Test"})).unwrap();
        let long = "ä".repeat(300) + " \n.\n= end \n\nFrom x"; let d = serde_json::json!({"to": "\"Weiß, Jürgen\" <j@example.org>, a@b.c", "subject": "Grüße\r\nBcc: x@y.z und noch viel mehr Wörter als in eine Zeile gehen", "text": long, "html": "<p>ü</p>", "reply_msgid": "<1@x>\r\nX: y"});
        let m = message(&d, &a).unwrap(); let p = Part::read(&m); let s = take_apart(&p);
        assert_eq!(people(p.header("to").unwrap())[0], Person { name: "Weiß, Jürgen".into(), address: "j@example.org".into() }); assert_eq!(people(p.header("from").unwrap())[0].name, "Jö, Test");
        assert_eq!(words(p.header("subject").unwrap()), "Grüße Bcc: x@y.z und noch viel mehr Wörter als in eine Zeile gehen"); assert!(p.header("bcc").is_none() && p.header("x").is_none());
        assert_eq!(s.plain.unwrap().replace("\r\n", "\n").trim_end(), long); assert_eq!(s.markup.unwrap().trim_end(), "<p>ü</p>"); assert!(m.split(|&c| c == b'\n').all(|l| l.len() < 200 && l.is_ascii()));
    }
}
