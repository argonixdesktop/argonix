// Takes what is due from the outbox. A message whose fate is unknown is never sent a second time by itself
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{No, accounts::password_of, compose, hold, log, message::{people, words}, now, service::Service, smtp::{Sent, Smtp}, store::{Ask, Row, int, noted, text}, worker::file_sent};
use serde_json::{Value, json};
use std::sync::Arc;
use std::time::Duration;

pub fn run(s: &Arc<Service>) {
    noted("outbox", s.store.run("update outbox set state='failed', error='It is not known whether this was sent, the computer went off meanwhile.' where state='sending'", &[]));
    loop {
        s.post.clear();
        for o in noted("outbox", s.store.all("select * from outbox where state='waiting' and due<=? order by due", &[&now()])).unwrap_or_default() { noted("sending", send(s, &o)); }
        let due = noted("outbox", s.store.one("select min(due) as due from outbox where state='waiting'", &[])).flatten().and_then(|r| r.get("due").and_then(Value::as_f64));
        s.post.wait(Duration::from_secs_f64(due.map_or(60., |d| (d - now()).clamp(0.1, 60.))));
    }
}
fn send(s: &Arc<Service>, o: &Row) -> super::Res<()> {
    let id = int(o, "id"); let Some(a) = s.store.one("select * from accounts where id=?", &[&int(o, "account")])? else { s.store.run("delete from outbox where id=?", &[&id])?; return Ok(()) };
    let fail = |t: String| -> super::Res<()> { s.store.run("update outbox set state='failed', error=? where id=?", &[&t, &id])?; s.tell(&json!({"event": "unsent", "id": id, "error": t}), "mail"); s.not_sent(id, &t); Ok(()) };
    let d: Value = serde_json::from_str(text(o, "draft")).unwrap_or_default();
    let m = match compose::message(&d, &a) { Ok(m) => m, Err(f) => return fail(format!("The attachment {f} cannot be read.")) };
    let mut c = match password_of(int(&a, "id")).and_then(|p| Smtp::open(text(&a, "smtp_host"), int(&a, "smtp_port") as u16, text(&a, "login"), &p)) {
        Ok(c) => c, Err(No::Password) => return fail("The server did not accept the password.".into()),
        Err(e) => { log(&format!("no line to send on yet: {e}")); s.store.run("update outbox set due=? where id=?", &[&(now() + 60.), &id])?; return Ok(()); }
    };
    // it may have been taken back while the line was opened
    { let db = s.store.db(); if db.one("select id from outbox where id=? and state='waiting'", &[&id])?.is_none() { return Ok(()); } db.run("update outbox set state='sending' where id=?", &[&id])?; }
    let to: Vec<String> = ["to", "cc", "bcc"].iter().flat_map(|h| people(d[*h].as_str().unwrap_or(""))).map(|p| p.address).collect();
    let not = match c.send(text(&a, "address"), &to, &m) {
        Ok(Sent::Yes(n)) => n, Ok(Sent::No(t)) => return fail(format!("The server refused it: {}", words(&t).chars().take(300).collect::<String>())), Ok(Sent::Nobody(n)) => return fail(format!("The server knows none of these addresses: {}", n.join(", "))),
        Err(e) => { log(&format!("sending: {e}")); return fail("The connection broke while sending. Look in Sent before trying again.".into()); }
    };
    c.quit(); s.store.run("delete from outbox where id=?", &[&id])?;
    if let Some(i) = d["draft"].as_i64() { s.store.run("delete from drafts where id=?", &[&i])?; }
    if let Some(i) = d["reply_id"].as_i64() { s.store.run("update messages set answered=1 where id=?", &[&i])?; s.later(int(&a, "id"), "flag", &json!({"ids": [i], "flag": "\\Answered", "on": true}))?; }
    s.tell(&json!({"event": "sent", "id": id}), "mail"); if !not.is_empty() { s.not_sent(0, &format!("Not delivered to {}", not.join(", "))); }
    // Gmail files what it sends by itself
    if text(&a, "provider") == "Gmail" { if let Some(w) = hold(&s.workers).get(&int(&a, "id")) { w.round.store(true, std::sync::atomic::Ordering::SeqCst); w.bell.ring(); } }
    else { let s = s.clone(); std::thread::spawn(move || file_sent(&s, &a, &m)); }
    Ok(())
}
