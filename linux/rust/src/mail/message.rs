// A message as it came from the server, taken apart. A stranger wrote it, so nothing in it can make this fail:
// what makes no sense is shown as it is or left out
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use encoding_rs::{Encoding, UTF_8, WINDOWS_1252};

const DEEPEST: usize = 40;
const MOST_PARTS: usize = 2000;
/// A larger picture is an attachment only
const LARGEST_INLINE: usize = 12 << 20;

#[derive(Debug, Clone, PartialEq, Default)]
pub struct Person { pub name: String, pub address: String }

/// One part of a message: its headers, and either parts of its own or what it holds.
#[derive(Debug, Default)]
pub struct Part<'a> { headers: Vec<(String, String)>, body: &'a [u8], pub parts: Vec<Part<'a>>, kind: String, params: Vec<(String, String)> }

#[derive(Debug, Clone, PartialEq)]
pub struct File { pub index: usize, pub name: String, pub kind: String, pub size: usize }

/// What there is to show of a message.
#[derive(Debug, Default)]
pub struct Shown { pub plain: Option<String>, pub markup: Option<String>, /// content id and data: address
    pub inline: Vec<(String, String)>, pub files: Vec<File> }

// --- letters

/// Bytes in the charset they claim to be in, else in the one they look like.
pub fn letters(b: &[u8], charset: &str) -> String {
    let label = charset.trim().trim_matches(['"', '\'']);
    // most of what says it is ASCII and is not is UTF-8
    let plain = label.is_empty() || label.eq_ignore_ascii_case("us-ascii") || label.eq_ignore_ascii_case("ascii");
    match Encoding::for_label(label.as_bytes()) {
        Some(e) if !plain => e.decode_without_bom_handling(b).0.into_owned(),
        _ => std::str::from_utf8(b).map_or_else(|_| if plain { WINDOWS_1252 } else { UTF_8 }.decode_without_bom_handling(b).0.into_owned(), str::to_string),
    }
}

/// Every run of white space is one space, none at the ends.
pub fn flat(t: &str) -> String { t.split_whitespace().collect::<Vec<_>>().join(" ") }

/// Base64 as it comes in mail: what does not belong is skipped, and an end that is missing is no error.
pub fn from_base64(b: &[u8]) -> Vec<u8> {
    let (mut out, mut held, mut bits) = (Vec::with_capacity(b.len() / 4 * 3), 0u32, 0);
    for &c in b {
        let v = match c { b'A'..=b'Z' => c - b'A', b'a'..=b'z' => c - b'a' + 26, b'0'..=b'9' => c - b'0' + 52, b'+' => 62, b'/' => 63, b'=' => { held = 0; bits = 0; continue; } _ => continue };
        held = (held << 6 | u32::from(v)) & 0xff_ffff; bits += 6;
        if bits >= 8 { bits -= 8; out.push((held >> bits & 0xff) as u8); }
    }
    out
}

pub fn to_base64(b: &[u8]) -> String {
    const A: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::with_capacity(b.len().div_ceil(3) * 4);
    for c in b.chunks(3) {
        let n = u32::from(c[0]) << 16 | u32::from(*c.get(1).unwrap_or(&0)) << 8 | u32::from(*c.get(2).unwrap_or(&0));
        for i in 0..4 { out.push(if i <= c.len() { A[(n >> (18 - 6 * i) & 63) as usize] as char } else { '=' }); }
    }
    out
}

fn hex(b: Option<&u8>) -> Option<u8> { (*b? as char).to_digit(16).map(|d| d as u8) }

/// Quoted-printable, in a header with _ for the space.
fn from_quoted(b: &[u8], header: bool) -> Vec<u8> {
    let (mut out, mut i) = (Vec::with_capacity(b.len()), 0);
    while i < b.len() {
        match b[i] {
            b'=' => {
                if let (Some(a), Some(c)) = (hex(b.get(i + 1)), hex(b.get(i + 2))) { out.push(a << 4 | c); i += 3; continue; }
                // a line that goes on: = and nothing but space behind it
                let rest = &b[i + 1..]; let space = rest.iter().take_while(|c| matches!(c, b' ' | b'\t' | b'\r')).count();
                if !header && matches!(rest.get(space), None | Some(b'\n')) { i += space + 2; continue; }
                out.push(b'=');
            }
            b'_' if header => out.push(b' '),
            c => out.push(c),
        }
        i += 1;
    }
    out
}

/// A header with its encoded words read, on one line.
pub fn words(value: &str) -> String {
    let (mut out, mut rest) = (String::new(), value);
    // letters of one charset can be cut in the middle between two words, so they are put together first
    let mut held: Option<(String, Vec<u8>)> = None;
    while !rest.is_empty() {
        let Some(at) = rest.find("=?") else { break };
        let (before, from) = rest.split_at(at);
        let mut f = from[2..].splitn(3, '?');
        let word = (|| {
            let (charset, how, more) = (f.next()?, f.next()?, f.next()?); let end = more.find("?=")?;
            if charset.is_empty() || charset.contains(char::is_whitespace) || more[..end].contains('\n') { return None; }
            let b = match how { "b" | "B" => from_base64(more[..end].as_bytes()), "q" | "Q" => from_quoted(more[..end].as_bytes(), true), _ => return None };
            Some((charset.split('*').next().unwrap_or("").to_ascii_lowercase(), b, from.len() - more.len() + end + 2))
        })();
        let Some((charset, mut b, long)) = word else {
            if let Some((c, h)) = held.take() { out += &letters(&h, &c); }
            out += before; out += "=?"; rest = &from[2..]; continue;
        };
        match &mut held {
            Some((c, h)) if before.trim().is_empty() && *c == charset => h.append(&mut b),
            _ => {
                let was = held.replace((charset, b));
                let between = was.is_some() && before.trim().is_empty();
                if let Some((c, h)) = was { out += &letters(&h, &c); }
                if !between { out += before; }
            }
        }
        rest = &from[long..];
    }
    if let Some((c, h)) = held { out += &letters(&h, &c); }
    out += rest;
    flat(&out)
}

/// The people of a To or a From: Anna Berg <anna@example.org>, "Berg, Anna" <...>, anna@example.org (Anna), and groups of them.
pub fn people(value: &str) -> Vec<Person> {
    let (mut out, mut name, mut address, mut note) = (vec![], String::new(), None::<String>, String::new());
    let mut it = value.chars().peekable();
    let mut done = |name: &mut String, address: &mut Option<String>, note: &mut String| {
        let (n, a, c) = (std::mem::take(name), address.take(), std::mem::take(note));
        let (n, a) = match a { Some(a) => (n, a), None => (String::new(), n.split_whitespace().collect()) };
        let a: String = a.split_whitespace().collect();
        if a.is_empty() || a.contains(['<', '>', '(', ')']) { return; }
        let n = words(&n); out.push(Person { name: if n.is_empty() { words(&c) } else { n }, address: a });
    };
    while let Some(c) = it.next() {
        match c {
            '"' => while let Some(c) = it.next() { match c { '"' => break, '\\' => name.extend(it.next()), c => name.push(c) } },
            '(' => {
                let mut deep = 1;
                while let Some(c) = it.next() {
                    match c { '\\' => { note.extend(it.next()); continue; } '(' => deep += 1, ')' => deep -= 1, _ => {} }
                    if deep == 0 { break; }
                    note.push(c);
                }
            }
            '<' => { let mut a = String::new(); for c in it.by_ref() { if c == '>' { break; } a.push(c); } address = Some(a); }
            ',' | ';' => done(&mut name, &mut address, &mut note),
            // the name of a group. In an address without <> it would be none
            ':' if address.is_none() && !name.contains('@') => name.clear(),
            c => name.push(c),
        }
    }
    done(&mut name, &mut address, &mut note);
    out
}

/// Seconds since 1970 of a Date header.
pub fn when(value: &str) -> Option<i64> {
    let v = value.split('(').next()?.replace(',', " ").replace('-', " -"); let mut f = v.split_whitespace().peekable();
    if f.peek()?.starts_with(|c: char| c.is_ascii_alphabetic()) { f.next(); }
    let day: i64 = f.next()?.parse().ok()?;
    const M: [&str; 12] = ["jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"];
    let m = f.next()?.trim_start_matches('-').to_ascii_lowercase(); let month = M.iter().position(|n| m.starts_with(n))? as i64 + 1;
    let mut year: i64 = f.next()?.trim_start_matches('-').parse().ok()?;
    if year < 100 { year += if year < 69 { 2000 } else { 1900 }; }
    let mut t = f.next()?.split([':', '.']).map(|x| x.parse::<i64>().ok());
    let (h, mi, s) = (t.next()??, t.next()??, t.next().flatten().unwrap_or(0));
    if !(1..=31).contains(&day) || !(1900..=9999).contains(&year) || !(0..24).contains(&h) || !(0..60).contains(&mi) || !(0..=60).contains(&s) { return None; }
    let zone = f.next().unwrap_or("+0000"); let sign = if zone.starts_with('-') { -1 } else { 1 };
    let n = zone.trim_start_matches(['+', '-']);
    let off = if n.len() == 4 && n.bytes().all(|b| b.is_ascii_digit()) { let n: i64 = n.parse().ok()?; sign * (n / 100 * 3600 + n % 100 * 60) }
        else { 3600 * match zone { "EST" | "CDT" => -5, "EDT" | "AST" => -4, "CST" | "MDT" => -6, "MST" | "PDT" => -7, "PST" => -8, _ => 0 } };
    // days since 1970, counted in years that begin in March
    let (y, m) = if month > 2 { (year, month - 3) } else { (year - 1, month + 9) };
    let days = y * 365 + y / 4 - y / 100 + y / 400 + (m * 153 + 2) / 5 + day - 1 - 719_468;
    Some(days * 86400 + h * 3600 + mi * 60 + s - off)
}

// --- parts

fn line_end(b: &[u8]) -> usize { b.iter().position(|&c| c == b'\n').map_or(b.len(), |i| i + 1) }
fn bare(l: &[u8]) -> &[u8] { let l = l.strip_suffix(b"\n").unwrap_or(l); l.strip_suffix(b"\r").unwrap_or(l) }

fn headers(b: &[u8]) -> (Vec<(String, String)>, &[u8]) {
    let (mut out, mut at) = (Vec::<(String, Vec<u8>)>::new(), 0);
    while at < b.len() {
        let l = &b[at..at + line_end(&b[at..])]; let t = bare(l);
        if t.is_empty() { at += l.len(); break; }
        if matches!(t[0], b' ' | b'\t') { if let Some((_, v)) = out.last_mut() { v.extend_from_slice(t); } }
        else if let Some(i) = t.iter().position(|&c| c == b':').filter(|&i| i > 0 && t[..i].iter().all(|c| (33..127).contains(c) || matches!(c, b' ' | b'\t'))) {
            out.push((String::from_utf8_lossy(&t[..i]).trim().to_ascii_lowercase(), t[i + 1..].to_vec()));
        }
        // the mbox line some programs leave at the top. Anything else that is no header is the text already
        else if !(at == 0 && t.starts_with(b"From ")) { break; }
        at += l.len();
    }
    (out.into_iter().map(|(k, v)| (k, letters(&v, "").trim().to_string())).collect(), &b[at..])
}

/// What stands before the first ; of a header, and the parameters behind it, those in pieces and in other charsets too (RFC 2231).
fn params(value: &str) -> (String, Vec<(String, String)>) {
    let mut fields = vec![String::new()]; let (mut quoted, mut it) = (false, value.chars());
    while let Some(c) = it.next() {
        let f = fields.last_mut().expect("never empty");
        match c { '\\' if quoted => f.extend(it.next()), '"' => quoted = !quoted, ';' if !quoted => fields.push(String::new()), c => f.push(c) }
    }
    let head = fields.remove(0).trim().to_ascii_lowercase();
    let (mut out, mut pieces) = (vec![], Vec::<(String, usize, bool, String)>::new());
    for f in fields {
        let Some((k, v)) = f.split_once('=') else { continue };
        let (k, v) = (k.trim().to_ascii_lowercase(), v.trim().to_string());
        let Some((name, rest)) = k.split_once('*') else { out.push((k, v)); continue };
        let coded = rest.is_empty() || rest.ends_with('*');
        pieces.push((name.to_string(), rest.trim_end_matches('*').parse().unwrap_or(0), coded, v));
    }
    pieces.sort_by(|a, b| (&a.0, a.1).cmp(&(&b.0, b.1)));
    for g in pieces.chunk_by(|a, b| a.0 == b.0) {
        let (mut charset, mut b) = (String::new(), vec![]);
        for (i, (_, _, coded, v)) in g.iter().enumerate() {
            let mut v = v.as_str();
            if i == 0 && *coded { let mut s = v.splitn(3, '\''); if let (Some(c), Some(_), Some(r)) = (s.next(), s.next(), s.next()) { charset = c.to_string(); v = r; } }
            if *coded { b.extend(from_percent(v)); } else { b.extend(v.bytes()); }
        }
        out.retain(|(k, _)| *k != g[0].0); out.push((g[0].0.clone(), letters(&b, &charset)));
    }
    (head, out)
}

pub fn from_percent(t: &str) -> Vec<u8> {
    let (b, mut out, mut i) = (t.as_bytes(), vec![], 0);
    while i < b.len() {
        if let (b'%', Some(a), Some(c)) = (b[i], hex(b.get(i + 1)), hex(b.get(i + 2))) { out.push(a << 4 | c); i += 3; } else { out.push(b[i]); i += 1; }
    }
    out
}

impl<'a> Part<'a> {
    pub fn read(raw: &'a [u8]) -> Self { Self::inside(raw, "text/plain", 0, &mut 0) }
    fn inside(raw: &'a [u8], usual: &str, deep: usize, count: &mut usize) -> Self {
        *count += 1;
        let (headers, body) = headers(raw); let mut p = Part { headers, body, ..Default::default() };
        let (kind, params) = params(p.header("content-type").unwrap_or(""));
        p.kind = if kind.split_once('/').is_some_and(|(a, b)| !a.is_empty() && !b.is_empty() && !b.contains('/')) { kind } else if p.header("content-type").is_some() { "text/plain".into() } else { usual.into() };
        p.params = params;
        if deep >= DEEPEST { return p; }
        if p.kind == "message/rfc822" { p.parts = vec![Self::inside(body, "text/plain", deep + 1, count)]; }
        else if p.kind.starts_with("multipart/") && let Some(b) = p.param("boundary").map(|b| format!("--{}", b.trim_end())).filter(|b| b.len() > 2) {
            let usual = if p.kind == "multipart/digest" { "message/rfc822" } else { "text/plain" };
            for piece in split(body, b.as_bytes()) { if *count < MOST_PARTS { let q = Self::inside(piece, usual, deep + 1, count); p.parts.push(q); } }
        }
        p
    }
    /// A header as it stands there, on one line. Of several the first.
    pub fn header(&self, name: &str) -> Option<&str> { self.headers.iter().find(|(k, _)| k == name).map(|(_, v)| v.as_str()) }
    fn param(&self, name: &str) -> Option<&str> { self.params.iter().find(|(k, _)| k == name).map(|(_, v)| v.as_str()) }
    /// The parts that hold something, in their order.
    pub fn leaves(&self) -> Vec<&Part<'a>> { if self.parts.is_empty() { vec![self] } else { self.parts.iter().flat_map(Part::leaves).collect() } }
    pub fn data(&self) -> Vec<u8> {
        match self.header("content-transfer-encoding").unwrap_or("").trim().to_ascii_lowercase().as_str() { "base64" => from_base64(self.body), "quoted-printable" => from_quoted(self.body, false), _ => self.body.to_vec() }
    }
    fn text(&self) -> String { letters(&self.data(), self.param("charset").unwrap_or("")) }
}

/// The pieces between the lines of a boundary. One that is never closed goes to the end.
fn split<'a>(b: &'a [u8], mark: &[u8]) -> Vec<&'a [u8]> {
    let (mut out, mut from, mut at) = (vec![], None, 0);
    while at < b.len() {
        let next = at + line_end(&b[at..]);
        if let Some(rest) = b[at..next].strip_prefix(mark) {
            let last = rest.starts_with(b"--"); let tail = if last { &rest[2..] } else { rest };
            if tail.iter().all(u8::is_ascii_whitespace) {
                if let Some(f) = from { out.push(bare(&b[f..at.max(f)])); }
                if last { return out; }
                from = Some(next);
            }
        }
        at = next;
    }
    if let Some(f) = from.filter(|&f| f < b.len()) { out.push(&b[f..]); }
    out
}

fn ending(kind: &str) -> &'static str {
    match kind {
        "application/pdf" => ".pdf", "application/zip" => ".zip", "text/plain" => ".txt", "text/html" => ".html", "text/calendar" => ".ics", "text/csv" => ".csv", "text/vcard" => ".vcf",
        "image/jpeg" => ".jpg", "image/png" => ".png", "image/gif" => ".gif", "image/webp" => ".webp", "image/svg+xml" => ".svg", "audio/mpeg" => ".mp3", "video/mp4" => ".mp4", _ => "",
    }
}

/// What a message shows, and what is attached to it.
pub fn take_apart(top: &Part) -> Shown {
    let mut s = Shown::default();
    for (index, p) in top.leaves().into_iter().enumerate() {
        let (how, more) = params(p.header("content-disposition").unwrap_or(""));
        let name = more.iter().find(|(k, _)| k == "filename").map(|(_, v)| v.as_str()).or(p.param("name")).map(words).filter(|n| !n.is_empty());
        let attached = how == "attachment";
        if p.kind == "text/plain" && !attached && name.is_none() && s.plain.is_none() { s.plain = Some(p.text()); continue; }
        if p.kind == "text/html" && !attached && name.is_none() && s.markup.is_none() { s.markup = Some(p.text()); continue; }
        let cid = p.header("content-id").unwrap_or("").trim().trim_matches(['<', '>']); let data = p.data();
        if !cid.is_empty() && p.kind.starts_with("image/") && p.kind.bytes().all(|c| c.is_ascii_alphanumeric() || b"/+.-".contains(&c)) && data.len() < LARGEST_INLINE {
            s.inline.push((cid.to_string(), format!("data:{};base64,{}", p.kind, to_base64(&data))));
        }
        if cid.is_empty() || attached || !s.markup.as_ref().is_some_and(|m| m.contains(cid)) {
            s.files.push(File { index, name: name.unwrap_or_else(|| format!("Attachment{}", ending(&p.kind))), kind: p.kind.clone(), size: data.len() });
        }
    }
    s
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn headers_in_any_letters() {
        assert_eq!(words("=?utf-8?q?J=C3=BCrgen_W?= =?utf-8?b?ZWnDnw==?="), "Jürgen Weiß");
        // one letter cut in two
        assert_eq!(words("=?utf-8?q?a=C3?=\n =?utf-8?q?=BC?="), "aü");
        assert_eq!(words("Re: =?iso-8859-1?Q?Gr=FC=DFe?= aus K"), "Re: Grüße aus K");
        assert_eq!(words("what =? is =?this"), "what =? is =?this");
    }
    #[test]
    fn who() {
        let p = |t| people(t).into_iter().map(|p| (p.name, p.address)).collect::<Vec<_>>(); let q = |n: &str, a: &str| (n.to_string(), a.to_string());
        assert_eq!(p("\"Berg, Anna\" <anna@example.org>, tom@example.org (Tom), <x@y.z>"), [q("Berg, Anna", "anna@example.org"), q("Tom", "tom@example.org"), q("", "x@y.z")]);
        assert_eq!(p("Friends: a@b.c, D <d@e.f>;"), [q("", "a@b.c"), q("D", "d@e.f")]);
        assert!(p("undisclosed-recipients:;").is_empty() && p("").is_empty() && p("\"<(").is_empty());
    }
    #[test]
    fn dates() {
        assert_eq!(when("Mon, 28 Dec 2026 17:47:00 +0100"), Some(1_798_476_420));
        assert_eq!(when("1 Jan 1970 00:00 GMT"), Some(0)); assert_eq!(when("Thu, 29 Feb 24 12:00:00 -0500 (EST)"), Some(1_709_226_000));
        assert_eq!(when("yesterday"), None); assert_eq!(when("Mon, 99999999999999999999 Dec 2026 1:1:1"), None);
    }
    #[test]
    fn parts_and_files() {
        let m = b"Content-Type: multipart/mixed; boundary=\"a b\"\r\n\r\nnot this\r\n--a b\r\nContent-Type: multipart/alternative; boundary=in\r\n\r\n--in\r\n\r\nplain\r\n--in\r\nContent-Type: text/html; charset=iso-8859-1\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\n<p>Gr=FC=\r\n=DFe<img src=\"cid:p1\"></p>\r\n--in--\r\n--a b\r\nContent-Type: image/png\r\nContent-ID: <p1>\r\nContent-Transfer-Encoding: base64\r\n\r\nAAEC\r\n--a b\r\nContent-Type: application/pdf\r\nContent-Disposition: attachment; filename*0*=utf-8''M%C3%BC; filename*1=\"ll.pdf\"\r\n\r\nxyz\r\n--a b--\r\n";
        let s = take_apart(&Part::read(m));
        assert_eq!((s.plain.as_deref(), s.markup.as_deref()), (Some("plain"), Some("<p>Grüße<img src=\"cid:p1\"></p>")));
        assert_eq!(s.inline, [("p1".to_string(), "data:image/png;base64,AAEC".to_string())]);
        assert_eq!(s.files, [File { index: 3, name: "Müll.pdf".into(), kind: "application/pdf".into(), size: 3 }]);
    }
    #[test]
    fn nothing_makes_it_fail() {
        // parts in parts without an end, and every beginning of a message
        let deep = "Content-Type: multipart/mixed; boundary=x\n\n--x\n".repeat(5000); let _ = take_apart(&Part::read(deep.as_bytes()));
        let m = "From: \"ü\\\nSubject: =?utf-8?b?w7\nContent-Type: multipart/mixed; boundary=é\n\n--é\nContent-Type: text/html; charset=nope; name*=x\n\n=C3&#xffffffff;<a\n--é--".as_bytes();
        for n in 0..=m.len() { let p = Part::read(&m[..n]); let s = take_apart(&p); people(p.header("from").unwrap_or("")); super::super::html::clean(s.markup.as_deref().unwrap_or(""), &[]); }
    }
    #[test]
    fn base64_there_and_back() { for n in 0..9u8 { let b: Vec<u8> = (0..n).map(|x| x * 31).collect(); assert_eq!(from_base64(to_base64(&b).as_bytes()), b); } }
}
