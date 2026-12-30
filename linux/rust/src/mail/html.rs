// The HTML of a message without what acts, and its words alone. The viewer forbids it all again, this is the first of two fences
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::message::from_percent;
use regex_lite::Regex;
use std::sync::LazyLock;

/// With everything in them
const DROP: [&str; 14] = ["script", "iframe", "frame", "frameset", "object", "embed", "applet", "noscript", "template", "svg", "math", "video", "audio", "noembed"];
/// Only the tag, what is in them stays
const SKIP: [&str; 13] = ["link", "meta", "base", "form", "input", "button", "textarea", "select", "option", "html", "head", "body", "plaintext"];
const VOID: [&str; 16] = ["area", "br", "col", "hr", "img", "source", "track", "wbr", "embed", "frame", "link", "meta", "base", "input", "param", "keygen"];
/// In these a < is only a letter
const RAW: [&str; 8] = ["script", "style", "iframe", "noembed", "noframes", "xmp", "textarea", "title"];

pub enum Token<'a> { Open(String, Vec<(String, String)>, bool), Close(String), Text(&'a str) }

fn find(t: &str, from: usize, what: &str) -> Option<usize> { t[from..].find(what).map(|i| from + i) }

/// Cuts a page into tags and text. Comments, declarations and tags without an end are nothing.
pub fn tokens<'a>(t: &'a str, each: &mut dyn FnMut(Token<'a>)) {
    let (b, mut at) = (t.as_bytes(), 0);
    while at < b.len() {
        let Some(lt) = find(t, at, "<") else { each(Token::Text(&t[at..])); return };
        if lt > at { each(Token::Text(&t[at..lt])); }
        let c = b.get(lt + 1).copied().unwrap_or(0);
        if t[lt..].starts_with("<!--") {
            // <!--> and <!---> are whole comments already
            let e = if t[lt + 4..].starts_with('>') { Some(lt + 5) } else if t[lt + 4..].starts_with("->") { Some(lt + 6) } else {
                match (find(t, lt + 4, "-->").map(|i| i + 3), find(t, lt + 4, "--!>").map(|i| i + 4)) { (Some(x), Some(y)) => Some(x.min(y)), (x, y) => x.or(y) } };
            let Some(e) = e else { return }; at = e; continue;
        }
        if c == b'!' || c == b'?' || (c == b'/' && !b.get(lt + 2).is_some_and(u8::is_ascii_alphabetic)) {
            let Some(e) = find(t, lt, ">") else { return }; at = e + 1; continue;
        }
        if c != b'/' && !c.is_ascii_alphabetic() { each(Token::Text(&t[lt..=lt])); at = lt + 1; continue; }
        let close = c == b'/'; let mut i = lt + 1 + usize::from(close); let from = i;
        while i < b.len() && !b[i].is_ascii_whitespace() && b[i] != b'/' && b[i] != b'>' { i += 1; }
        let name = t[from..i].to_ascii_lowercase(); let (mut attrs, mut own) = (Vec::<(String, String)>::new(), false);
        loop {
            while i < b.len() && (b[i].is_ascii_whitespace() || b[i] == b'/') { own = b[i] == b'/'; i += 1; }
            if i >= b.len() { return; }
            if b[i] == b'>' { i += 1; break; }
            own = false; let k = i; i += 1;
            while i < b.len() && !b[i].is_ascii_whitespace() && !matches!(b[i], b'/' | b'>' | b'=') { i += 1; }
            let key = t[k..i].to_ascii_lowercase(); let mut v = "";
            let mut j = i; while j < b.len() && b[j].is_ascii_whitespace() { j += 1; }
            if b.get(j) == Some(&b'=') {
                i = j + 1; while i < b.len() && b[i].is_ascii_whitespace() { i += 1; }
                match b.get(i) {
                    Some(&q @ (b'"' | b'\'')) => { let Some(e) = b[i + 1..].iter().position(|&x| x == q) else { return }; v = &t[i + 1..i + 1 + e]; i += e + 2; }
                    _ => { let s = i; while i < b.len() && !b[i].is_ascii_whitespace() && b[i] != b'>' { i += 1; } v = &t[s..i]; }
                }
            }
            // of two of the same name a browser takes the first
            if !attrs.iter().any(|(n, _)| *n == key) { attrs.push((key, unescape(v))); }
        }
        at = i;
        if close { each(Token::Close(name)); continue; }
        let raw = RAW.contains(&name.as_str()); let n = name.clone(); each(Token::Open(name, attrs, own));
        if raw {
            let mut e = at;
            let end = loop {
                let Some(x) = find(t, e, "</") else { break b.len() };
                let after = x + 2 + n.len();
                if t.get(x + 2..after).is_some_and(|s| s.eq_ignore_ascii_case(&n)) && b.get(after).is_none_or(|c| c.is_ascii_whitespace() || matches!(c, b'/' | b'>')) { break x; }
                e = x + 2;
            };
            if end > at { each(Token::Text(&t[at..end])); }
            at = end;
        }
    }
}

pub fn escape(t: &str) -> String {
    let mut o = String::with_capacity(t.len() + 8);
    for c in t.chars() { match c { '&' => o += "&amp;", '<' => o += "&lt;", '>' => o += "&gt;", '"' => o += "&quot;", '\'' => o += "&#x27;", c => o.push(c) } }
    o
}

const LATIN: &str = "nbsp iexcl cent pound curren yen brvbar sect uml copy ordf laquo not shy reg macr deg plusmn sup2 sup3 acute micro para middot cedil sup1 ordm raquo frac14 frac12 frac34 iquest Agrave Aacute Acirc Atilde Auml Aring AElig Ccedil Egrave Eacute Ecirc Euml Igrave Iacute Icirc Iuml ETH Ntilde Ograve Oacute Ocirc Otilde Ouml times Oslash Ugrave Uacute Ucirc Uuml Yacute THORN szlig agrave aacute acirc atilde auml aring aelig ccedil egrave eacute ecirc euml igrave iacute icirc iuml eth ntilde ograve oacute ocirc otilde ouml divide oslash ugrave uacute ucirc uuml yacute thorn yuml";
const NAMED: [(&str, char); 47] = [("amp", '&'), ("lt", '<'), ("gt", '>'), ("quot", '"'), ("apos", '\''), ("ndash", '–'), ("mdash", '—'), ("lsquo", '‘'), ("rsquo", '’'), ("sbquo", '‚'), ("ldquo", '“'), ("rdquo", '”'), ("bdquo", '„'),
    ("hellip", '…'), ("bull", '•'), ("trade", '™'), ("euro", '€'), ("ensp", '\u{2002}'), ("emsp", '\u{2003}'), ("thinsp", '\u{2009}'), ("zwnj", '\u{200c}'), ("zwj", '\u{200d}'), ("lrm", '\u{200e}'), ("rlm", '\u{200f}'), ("larr", '←'), ("uarr", '↑'),
    ("rarr", '→'), ("darr", '↓'), ("lsaquo", '‹'), ("rsaquo", '›'), ("dagger", '†'), ("Dagger", '‡'), ("permil", '‰'), ("prime", '′'), ("minus", '−'), ("infin", '∞'), ("ne", '≠'), ("le", '≤'), ("ge", '≥'), ("star", '☆'), ("starf", '★'),
    ("check", '✓'), ("hearts", '♥'), ("OElig", 'Œ'), ("oelig", 'œ'), ("Scaron", 'Š'), ("scaron", 'š')];
fn named(n: &str) -> Option<char> {
    NAMED.iter().find(|(k, _)| *k == n).map(|(_, c)| *c).or_else(|| LATIN.split(' ').position(|k| k == n).and_then(|i| char::from_u32(160 + i as u32)))
}

/// &amp; and the like made into what they stand for. A name nobody knows stays as it is.
pub fn unescape(t: &str) -> String {
    let (mut o, mut rest) = (String::with_capacity(t.len()), t);
    while let Some(i) = rest.find('&') {
        o += &rest[..i]; rest = &rest[i..];
        let end = rest[1..].find(|c: char| !(c.is_ascii_alphanumeric() || c == '#')).map_or(rest.len(), |e| e + 1); let name = &rest[1..end];
        let c = if let Some(n) = name.strip_prefix('#') {
            let v = if let Some(h) = n.strip_prefix(['x', 'X']) { u32::from_str_radix(h, 16).ok() } else { n.parse().ok() };
            v.map(|v| match v { 0x80..=0x9f => encoding_rs::WINDOWS_1252.decode_without_bom_handling(&[v as u8]).0.chars().next().unwrap_or('\u{fffd}'), v => char::from_u32(v).filter(|&c| c != '\0').unwrap_or('\u{fffd}') })
        } else { named(name).filter(|_| rest[end..].starts_with(';') || !rest[end..].starts_with('=')) };
        match c { Some(c) => { o.push(c); rest = rest[end..].strip_prefix(';').unwrap_or(&rest[end..]); } None => { o.push('&'); rest = &rest[1..]; } }
    }
    o + rest
}

/// A page to show: what is in it, the attributes of its body, and whether it would fetch something from elsewhere.
#[derive(Debug, Default, PartialEq)]
pub struct Clean { pub page: String, pub body: String, pub remote: bool }

fn far(u: &str) -> bool { let u = u.to_ascii_lowercase(); u.starts_with("//") || u.starts_with("http://") || u.starts_with("https://") }

fn attributes(attrs: &[(String, String)], inline: &[(String, String)], remote: &mut bool) -> String {
    static AWAY: LazyLock<Regex> = LazyLock::new(|| Regex::new(r#"(?i)url\s*\(\s*["']?\s*(https?:)?//"#).expect("fixed"));
    let mut s = String::new();
    for (k, v) in attrs {
        let mut v = v.clone();
        if k.starts_with("on") || ["srcdoc", "action", "formaction", "ping", "srcset"].contains(&k.as_str()) { continue; }
        if !k.starts_with(|c: char| c.is_ascii_lowercase()) || !k.bytes().all(|c| c.is_ascii_lowercase() || c.is_ascii_digit() || b":_-".contains(&c)) { continue; }
        if ["src", "href", "background", "poster", "xlink:href"].contains(&k.as_str()) {
            let u: String = v.chars().filter(|&c| c > ' ').collect(); let low = u.to_ascii_lowercase();
            if low.starts_with("cid:") {
                let id = String::from_utf8_lossy(&from_percent(&u[4..])).trim_matches(['<', '>']).to_string();
                v = inline.iter().rev().find(|(c, _)| *c == id).map(|(_, d)| d.clone()).unwrap_or_default();
            } else if k == "href" { if !["http:", "https:", "mailto:", "tel:", "#"].iter().any(|p| low.starts_with(p)) { continue; } }
            else if far(&u) { *remote = true; if u.starts_with("//") { v = format!("https:{u}"); } }
            else if !low.starts_with("data:image/") { continue; }
        }
        if k == "style" && AWAY.is_match(&v) { *remote = true; }
        s += &format!(" {k}=\"{}\"", escape(&v));
    }
    s
}

pub fn clean(markup: &str, inline: &[(String, String)]) -> Clean {
    static AWAY: LazyLock<Regex> = LazyLock::new(|| Regex::new(r#"(?i)url\s*\(\s*["']?\s*(https?:)?//|@import"#).expect("fixed"));
    let (mut c, mut inside, mut style) = (Clean::default(), Vec::<String>::new(), false);
    tokens(markup, &mut |t| match t {
        Token::Open(n, a, own) => {
            let n = n.as_str(); style = n == "style" && inside.is_empty();
            // these never close, what follows is not theirs
            if DROP.contains(&n) { if !VOID.contains(&n) && !(own && matches!(n, "svg" | "math")) { inside.push(n.to_string()); } }
            else if !inside.is_empty() || !n.bytes().all(|c| c.is_ascii_alphanumeric() || b":_-".contains(&c)) {}
            else if n == "body" { c.body = attributes(&a, inline, &mut c.remote); }
            else if !SKIP.contains(&n) { let a = attributes(&a, inline, &mut c.remote); c.page += &format!("<{n}{a}>"); }
        }
        Token::Close(n) => {
            let n = n.as_str(); style = false;
            if !inside.is_empty() { if let Some(i) = inside.iter().rposition(|x| x == n) { inside.truncate(i); } }
            else if !SKIP.contains(&n) && !DROP.contains(&n) && !VOID.contains(&n) && n.bytes().all(|c| c.is_ascii_alphanumeric() || b":_-".contains(&c)) { c.page += &format!("</{n}>"); }
        }
        Token::Text(t) => if inside.is_empty() {
            if style { c.remote |= AWAY.is_match(t); c.page += t; } else { c.page += &t.replace('<', "&lt;"); }
        },
    });
    c
}

/// Only the words, for the preview and the search.
pub fn text_of(markup: &str) -> String {
    let (mut out, mut off) = (String::new(), 0u32);
    tokens(markup, &mut |t| match t {
        Token::Open(n, ..) => match n.as_str() { "style" | "script" | "title" => off += 1, "p" | "br" | "div" | "tr" | "td" | "li" | "h1" | "h2" | "h3" => out.push(' '), _ => {} },
        Token::Close(n) => if matches!(n.as_str(), "style" | "script" | "title") { off = off.saturating_sub(1); },
        Token::Text(t) => if off == 0 { out += &unescape(t); },
    });
    out
}

/// Plain text as HTML: addresses can be clicked, and what is quoted is seen to be.
pub fn page_of_text(text: &str) -> String {
    static LINK: LazyLock<Regex> = LazyLock::new(|| Regex::new(r#"https?://[^\s<>"]+[^\s<>".,;:!?')\]]|[\w.+-]+@[\w-]+(?:\.[\w-]+)+"#).expect("fixed"));
    let (mut out, mut depth) = (String::new(), 0);
    for line in text.replace("\r\n", "\n").split('\n') {
        let (mut rest, mut d) = (line, 0);
        while let Some(r) = rest.strip_prefix('>') { d += 1; rest = r.strip_prefix(' ').unwrap_or(r); }
        // so deep nobody quotes, and a page of a million boxes is slow
        let d = d.min(30);
        while depth < d { out += "<blockquote>"; depth += 1; }
        while depth > d { out += "</blockquote>"; depth -= 1; }
        let mut at = 0;
        for m in LINK.find_iter(rest) {
            let e = escape(m.as_str()); out += &escape(&rest[at..m.start()]); at = m.end();
            out += &format!("<a href=\"{}{e}\">{e}</a>", if m.as_str().contains("://") { "" } else { "mailto:" });
        }
        out += &escape(&rest[at..]); out.push('\n');
    }
    out + &"</blockquote>".repeat(depth)
}

#[cfg(test)]
mod tests {
    use super::*;
    fn page(t: &str) -> String { clean(t, &[("p1".into(), "data:image/png;base64,AA".into())]).page }
    #[test]
    fn nothing_acts() {
        for t in ["<script>alert(1)</script>", "<SCRIPT\n>x</script >", "<iframe src=x>y</iframe>", "<svg><a onload=x></svg>", "<embed src=x>", "<!-- <b> -->", "<!--><!-- x -->", "<object><object></object>x</object>", "<meta http-equiv=refresh>"] { assert_eq!(page(t), "", "{t}"); }
        assert_eq!(page("<b onclick=x ONLOAD='y'>a</b>"), "<b>a</b>");
        assert_eq!(page("<a href=' java\nscript:x'>a</a><a href=\"HTTPS://x.y/?a&amp;b\">b</a>"), "<a>a</a><a href=\"HTTPS://x.y/?a&amp;b\">b</a>");
        assert_eq!(page("<a title='\"><script>x</script>'>a</a>"), "<a title=\"&quot;&gt;&lt;script&gt;x&lt;/script&gt;\">a</a>");
        assert_eq!(page("<a<script>x"), "x"); assert_eq!(page("a < b <"), "a &lt; b &lt;");
    }
    #[test]
    fn what_follows_stays() { assert_eq!(page("<embed src=x>after<frame>more"), "aftermore"); assert_eq!(page("<style>a>b{}</style><p>x"), "<style>a>b{}</style><p>x"); }
    #[test]
    fn pictures() {
        assert_eq!(page("<img src='cid:p1'>"), "<img src=\"data:image/png;base64,AA\">");
        assert_eq!(page("<img src='file:///etc/passwd'>"), "<img>");
        assert!(clean("<img src=//x.y/a>", &[]).remote && clean("<p style='background:url( \"http://x\")'>", &[]).remote && clean("<style>@import 'x'</style>", &[]).remote && !clean("<a href='https://x'>", &[]).remote);
        assert_eq!(clean("<body bgcolor=red onload=x>a", &[]).body, " bgcolor=\"red\"");
    }
    #[test]
    fn only_words() { assert_eq!(text_of("<title>t</title><p>Gr&uuml;&szlig;e&nbsp;&#8364;&#x41; &nope; a&b<style>x</style>").trim(), "Grüße\u{a0}€A &nope; a&b"); }
    #[test]
    fn plain_pages() {
        assert_eq!(page_of_text("> a\n>> b\nsee https://x.y/z. or me@x.org"), "<blockquote>a\n<blockquote>b\n</blockquote></blockquote>see <a href=\"https://x.y/z\">https://x.y/z</a>. or <a href=\"mailto:me@x.org\">me@x.org</a>\n");
    }
}
