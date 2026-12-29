// Timers and reminders, kept over a restart
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::service::S;
use super::{KEPT, head, hold, keep_json, now, read_json, text, tools};
use serde_json::{Value, json};
use std::sync::{Condvar, Mutex, PoisonError};
use std::time::Duration;

#[derive(Clone)]
pub struct Alarm { pub id: i64, pub due: f64, pub text: String, pub timer: bool }
impl Alarm { fn json(&self) -> Value { json!({"id": self.id, "due": self.due, "text": self.text, "kind": if self.timer { "timer" } else { "reminder" }}) } }

pub struct Alarms { list: Mutex<Vec<Alarm>>, change: Condvar }
impl Default for Alarms {
    fn default() -> Self {
        let l = read_json(&KEPT.join("alarms.json")).unwrap_or_default();
        let list = l.as_array().into_iter().flatten().filter_map(|a| Some(Alarm { id: a["id"].as_i64()?, due: a["due"].as_f64()?, text: a["text"].as_str()?.into(), timer: a["kind"].as_str()? == "timer" })).collect();
        Alarms { list: Mutex::new(list), change: Condvar::new() }
    }
}
impl Alarms {
    fn save(&self, s: S, l: &[Alarm]) { let j = Value::Array(l.iter().map(Alarm::json).collect()); keep_json(&KEPT.join("alarms.json"), &j); s.tell(&json!({"event": "alarms", "alarms": j})); }
    pub fn add(&self, s: S, due: f64, text: &str, timer: bool) {
        let mut l = hold(&self.list); let id = l.iter().map(|a| a.id).max().unwrap_or(0) + 1;
        l.push(Alarm { id, due, text: head(text, 300).into(), timer }); l.sort_by(|a, b| a.due.total_cmp(&b.due)); self.save(s, &l); self.change.notify_all();
    }
    pub fn drop(&self, s: S, id: i64) -> bool { let mut l = hold(&self.list); let n = l.len(); l.retain(|a| a.id != id); self.save(s, &l); self.change.notify_all(); l.len() < n }
    pub fn all(&self) -> Vec<Alarm> { hold(&self.list).clone() }
    pub fn json(&self) -> Value { Value::Array(self.all().iter().map(Alarm::json).collect()) }
    /// Rings them. Does not come back.
    pub fn run(&self, s: S) {
        let mut l = hold(&self.list);
        loop {
            let left = l.first().map(|a| a.due - now());
            match left {
                None => l = self.change.wait(l).unwrap_or_else(PoisonError::into_inner),
                // in short steps: the clock can be set, and the computer can have slept
                Some(t) if t > 0. => l = self.change.wait_timeout(l, Duration::from_secs_f64(t.clamp(0.05, 20.))).unwrap_or_else(PoisonError::into_inner).0,
                Some(_) => { let a = l.remove(0); self.save(s, &l); drop(l); ring(s, &a); l = hold(&self.list); }
            }
        }
    }
}
fn ring(s: S, a: &Alarm) {
    let late = if now() - a.due > 120. { format!(" ({})", tools::when(a.due as i64, false)) } else { String::new() };
    s.announce(&format!("{}{late}", if a.timer { "Timer" } else { "Reminder" }), if a.text.is_empty() { "Time is up." } else { &a.text });
    let (aloud, busy) = { let i = hold(&s.inner); (i.config.flag("on") && text(&i.config.0, "speak") != "never" && !i.locked, i.turn.is_some()) };
    if aloud && !busy && s.voice.there() {
        s.voice.say(s, &if a.timer { format!("Your timer{} is done.", if a.text.is_empty() { String::new() } else { format!(" for {}", a.text) }) } else { format!("Reminder: {}", a.text) });
    }
}
