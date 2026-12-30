// For tests/mail/parts.py, which compares it with another reader: a message on stdin, what was read from it on stdout
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::mail::{html, message::{Part, flat, people, take_apart, when, words}};
use std::io::{Read, Write};
/// Messages one after the other, each with its length in four bytes before it.
fn main() {
    let mut i = std::io::stdin().lock(); let mut n = [0; 4];
    while i.read_exact(&mut n).is_ok() {
        let mut raw = vec![0; u32::from_le_bytes(n) as usize]; i.read_exact(&mut raw).expect("a whole message");
        let p = Part::read(&raw); let s = take_apart(&p); let h = |k| p.header(k).unwrap_or("");
        let who = |k| people(h(k)).into_iter().map(|p| serde_json::json!([p.name, p.address])).collect::<Vec<_>>();
        let c = html::clean(s.markup.as_deref().unwrap_or(""), &s.inline);
        let o = serde_json::json!({"subject": words(h("subject")), "from": who("from"), "to": who("to"), "date": when(h("date")), "msgid": h("message-id"), "plain": s.plain.as_deref().map(flat), "words": flat(&html::text_of(s.markup.as_deref().unwrap_or(""))),
            "remote": c.remote, "page": c.page, "inline": s.inline.len(), "files": s.files.iter().map(|f| serde_json::json!([f.index, f.name, f.kind, f.size])).collect::<Vec<_>>()});
        writeln!(std::io::stdout(), "{o}").expect("somebody reads this");
    }
}
