// What is done with mail before anybody sees it, and how junk goes away
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// A rule looks only at what newly arrives in the inbox. It never deletes for good: what it deletes is in the Trash.
use super::{Res, hold, log, now, refused, service::{Given, Service}, store::{Ask, LIST, Row, int, noted, text}, worker::boxes};
use rusqlite::Connection;
use serde_json::{Value, json};

pub const SCHEMA: &str = "
create table if not exists settings(key text primary key, value text);
create table if not exists rules(id integer primary key, account int default 0, field text, value text, act text, box text default '', active int default 1, hits int default 0, last int default 0);
create table if not exists ruled(msgid text primary key, at int);";
const LONGEST: usize = 200;
/// Of one message what a rule can ask about
struct About { sender: String, address: String, subject: String, body: String }

/// A message that a rule has seen, or that the person put into the inbox, is left alone from then on.
pub fn leave_alone(d: &Connection, id: i64) -> Res<()> { d.run("insert or replace into ruled select msgid,? from messages where id=? and msgid!=''", &[&(now() as i64), &id])?; Ok(()) }
fn hits(r: &Row, m: &About) -> bool {
    let v = text(r, "value").to_lowercase(); if v.is_empty() { return false; }
    match text(r, "field") {
        "sender" => match v.split_once('@') {
            Some((name, _)) if !name.is_empty() => m.address == v,
            // everybody at a place, also at the smaller places inside of it
            Some((_, place)) => m.address.rsplit_once('@').is_some_and(|(_, d)| d == place || d.strip_suffix(place).is_some_and(|d| d.ends_with('.'))),
            None => m.sender.contains(&v) || m.address.contains(&v),
        },
        "subject" => m.subject.contains(&v), "words" => m.subject.contains(&v) || m.body.contains(&v), _ => false,
    }
}
fn about(d: &Connection, m: &Row, body: bool) -> Res<About> {
    let low = |k| text(m, k).to_lowercase(); let b = if body { d.one("select body from words where rowid=?", &[&int(m, "id")])?.map_or(String::new(), |r| text(&r, "body").to_lowercase()) } else { String::new() };
    Ok(About { sender: low("sender"), address: low("address"), subject: low("subject"), body: b })
}

impl Service {
    fn do_rule(&self, r: &Row, ids: &[i64]) -> Res<()> {
        if ids.is_empty() { return Ok(()); }
        self.store.together(|d| { for i in ids { leave_alone(d, *i)?; } Ok(()) })?;
        let to = |role: &str| self.moved(&Given(&json!({"ids": ids, "role": role})));
        match text(r, "act") {
            "delete" => to("trash")?, "archive" => to("archive")?, "read" => self.flag(&Given(&json!({"ids": ids, "flag": "seen"})))?,
            "move" => { let Some(b) = self.store.one("select id from mailboxes where account=? and raw=?", &[&int(r, "account"), &text(r, "box")])? else { return refused("The mailbox of a rule is gone.") }; self.moved(&Given(&json!({"ids": ids, "mailbox": int(&b, "id")})))? } _ => Value::Null,
        };
        self.store.run("update rules set hits=hits+?, last=? where id=?", &[&(ids.len() as i64), &(now() as i64), &int(r, "id")])?; self.tell(&json!({"event": "rules"}), "mail"); Ok(())
    }
    /// What arrived in this inbox and was not looked at yet: the rules first, then the person hears of the rest.
    pub fn arrived(&self, account: i64, mailbox: i64) -> Res<()> {
        let fresh = self.store.all("select id,msgid,sender,address,subject from messages where mailbox=? and fresh=1", &[&mailbox])?; if fresh.is_empty() { return Ok(()); }
        let rules = self.store.all("select * from rules where active=1 and (account=0 or account=?) order by id", &[&account])?; let words = rules.iter().any(|r| text(r, "field") == "words"); let mut todo: Vec<Vec<i64>> = vec![vec![]; rules.len()];
        if !rules.is_empty() {
            let d = self.store.db();
            for m in &fresh {
                if d.one("select 1 from ruled where msgid=? and msgid!=''", &[&text(m, "msgid")])?.is_some() { continue; } let a = about(&d, m, words)?;
                // the first that takes it away is the last one asked
                for (n, r) in rules.iter().enumerate() { if hits(r, &a) { todo[n].push(int(m, "id")); if text(r, "act") != "read" { break; } } }
            }
        }
        for (r, ids) in rules.iter().zip(&todo) { noted("a rule", self.do_rule(r, ids)); }
        self.store.run("update messages set fresh=0 where mailbox=? and fresh=1", &[&mailbox])?; self.announce(&fresh.iter().map(|m| int(m, "id")).collect::<Vec<_>>()); Ok(())
    }

    // --- what the window asks for

    /// Made of what came with the question, with nothing left out that it needs.
    fn rule_of(&self, g: &Given) -> Res<Row> {
        let (field, act) = (g.need("field")?, g.need("act")?); let value = g.need("value")?.trim().to_string(); let mut account = g.int("account").unwrap_or(0); let mut raw = String::new();
        if !["sender", "subject", "words"].contains(&field) || !["delete", "archive", "move", "read"].contains(&act) { return refused("There is no such rule."); }
        if value.chars().count() < 3 { return refused("That is too short, it would fit nearly every message."); } if value.chars().count() > LONGEST { return refused("That is too long."); }
        if act == "move" { let Some(b) = self.store.one("select account,raw,role from mailboxes where id=?", &[&g.id("mailbox")?])? else { return refused("That mailbox is gone.") }; if text(&b, "role") == "inbox" { return refused("It is in the inbox already."); } account = int(&b, "account"); raw = text(&b, "raw").into(); }
        let Value::Object(r) = json!({"id": 0, "account": account, "field": field, "value": value, "act": act, "box": raw}) else { return refused("There is no such rule.") }; Ok(r)
    }
    /// The messages in the inbox now that a rule would take.
    fn would(&self, r: &Row) -> Res<Vec<Row>> {
        let a = int(r, "account"); let mut q = format!("select {LIST} from messages m join mailboxes b on b.id=m.mailbox where b.role='inbox' and m.hidden=0"); if a != 0 { q += &format!(" and m.account={a}"); }
        let all = self.store.all(&(q + " order by m.date desc"), &[])?; let d = self.store.db(); let words = text(r, "field") == "words"; let mut out = vec![]; for m in all { if hits(r, &about(&d, &m, words)?) { out.push(m); } } Ok(out)
    }
    pub fn rules(&self) -> Res<Value> {
        Ok(json!(self.store.all("select r.id,r.account,r.field,r.value,r.act,r.active,r.hits,r.last,b.id as mailbox,ifnull(b.name,r.box) as mailbox_name,r.act='move' and b.id is null as broken from rules r left join mailboxes b on b.account=r.account and b.raw=r.box and r.act='move' order by r.id", &[])?))
    }
    pub fn try_rule(&self, g: &Given) -> Res<Value> { let m = self.would(&self.rule_of(g)?)?; Ok(json!({"count": m.len(), "messages": m.into_iter().take(5).collect::<Vec<_>>()})) }
    /// With "now" also for what is in the inbox already.
    pub fn add_rule(&self, g: &Given) -> Res<Value> {
        let mut r = self.rule_of(g)?; let v = [int(&r, "account").into(), Value::from(text(&r, "field")), text(&r, "value").into(), text(&r, "act").into(), text(&r, "box").into()];
        let i = self.store.together(|d| {
            let (a, f, w, c, b) = (v[0].as_i64(), v[1].as_str(), v[2].as_str(), v[3].as_str(), v[4].as_str());
            if let Some(o) = d.one("select id from rules where account=? and field=? and value=? collate nocase and act=? and box=?", &[&a, &f, &w, &c, &b])? { d.run("update rules set active=1 where id=?", &[&int(&o, "id")])?; return Ok(int(&o, "id")); }
            d.run("insert into rules(account,field,value,act,box) values(?,?,?,?,?)", &[&a, &f, &w, &c, &b])
        })?;
        r.insert("id".into(), i.into()); let mut n = 0; if g.on("now") { let m: Vec<i64> = self.would(&r)?.iter().map(|m| int(m, "id")).collect(); n = m.len(); self.do_rule(&r, &m)?; }
        self.tell(&json!({"event": "rules"}), "mail"); Ok(json!({"id": i, "count": n}))
    }
    pub fn edit_rule(&self, g: &Given) -> Res<Value> {
        let i = g.id("id")?; if self.store.one("select 1 from rules where id=?", &[&i])?.is_none() { return refused("That rule is gone."); }
        if g.text("field").is_some() { let r = self.rule_of(g)?; self.store.run("update rules set account=?,field=?,value=?,act=?,box=? where id=?", &[&int(&r, "account"), &text(&r, "field"), &text(&r, "value"), &text(&r, "act"), &text(&r, "box"), &i])?; }
        if !g.0["active"].is_null() { self.store.run("update rules set active=? where id=?", &[&g.on("active"), &i])?; } self.tell(&json!({"event": "rules"}), "mail"); Ok(Value::Null)
    }
    pub fn remove_rule(&self, g: &Given) -> Res<Value> { self.store.run("delete from rules where id=?", &[&g.id("id")?])?; self.tell(&json!({"event": "rules"}), "mail"); Ok(Value::Null) }

    /// Junk or Trash, for good, on the server too. Not what arrives while this is on its way.
    pub fn empty(&self, g: &Given) -> Res<Value> {
        let role = g.need("role")?; if !["junk", "trash"].contains(&role) { return refused("Only Junk and Trash can be emptied."); } let only = g.int("account"); let mut n = 0;
        for a in self.store.all("select id from accounts where enabled=1 and mail=1", &[])?.iter().map(|a| int(a, "id")).filter(|a| only.is_none_or(|o| o == *a)) {
            for b in boxes(self, a)?.iter().filter(|b| text(b, "role") == role) {
                let (ids, upto) = self.store.together(|d| {
                    let m = d.all("select id,uid from messages where mailbox=? and hidden=0", &[&int(b, "id")])?; for m in &m { d.run("update messages set hidden=1 where id=?", &[&int(m, "id")])?; }
                    // also those that are too old to be listed here
                    Ok((m.iter().map(|m| int(m, "id")).collect::<Vec<_>>(), int(b, "uidnext") - 1))
                })?;
                n += ids.len(); self.later(a, "empty", &json!({"ids": ids, "mailbox": int(b, "id"), "upto": upto, "valid": int(b, "uidvalidity")}))?;
            }
        }
        self.tell(&json!({"event": "changed"}), "mail"); Ok(json!({"count": n}))
    }
    pub fn junk_days(&self) -> i64 { self.store.setting("junk_days").and_then(|v| v.as_i64()).unwrap_or(0) }
    /// junk_days: after how many days junk is deleted for good, 0 for never.
    pub fn mail_settings(&self, g: &Given) -> Res<Value> {
        if !g.0["junk_days"].is_null() {
            let n = g.id("junk_days")?; if !(0..=365).contains(&n) { return refused("Between 1 and 365 days, or 0 for never."); } self.store.set("junk_days", &n.into())?; self.store.run("delete from settings where key like 'junk_done %'", &[])?;
            if n > 0 { for w in hold(&self.workers).values() { w.bell.ring(); } } self.tell(&json!({"event": "settings"}), "mail");
        }
        Ok(json!({"junk_days": self.junk_days()}))
    }
    /// Whether the junk of this account is to be looked through now, once a day. The days it may stay.
    pub fn junk_due(&self, account: i64) -> Option<i64> { let n = self.junk_days(); let done = self.store.setting(&format!("junk_done {account}")).and_then(|v| v.as_i64()).unwrap_or(0); (n > 0 && (now() as i64 - done).abs() > 20 * 3600).then_some(n) }
    pub fn junk_done(&self, account: i64, n: usize) -> Res<()> { if n > 0 { log(&format!("{n} old junk messages deleted")); } self.store.run("delete from ruled where at<?", &[&(now() as i64 - 400 * 86400)])?; self.store.set(&format!("junk_done {account}"), &(now() as i64).into()) }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn fits() {
        let m = About { sender: "shop, the".into(), address: "news@mail.shop.example".into(), subject: "sale: 50% off".into(), body: "unsubscribe here".into() };
        let h = |f: &str, v: &str| { let Value::Object(r) = json!({"field": f, "value": v}) else { panic!() }; hits(&r, &m) };
        assert!(h("sender", "News@mail.shop.example") && h("sender", "@shop.example") && h("sender", "@mail.shop.example") && h("sender", "The") && h("subject", "SALE") && h("words", "Unsubscribe") && h("words", "50%"));
        assert!(!h("sender", "ews@mail.shop.example") && !h("sender", "@hop.example") && !h("sender", "@example.org") && !h("subject", "unsubscribe") && !h("sender", "") && !h("x", "sale"));
    }
}
