// One question until its answer is complete, and what is read aloud of it
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::minds::{Call, Done, Mind};
use super::service::S;
use super::words::{has, regex};
use super::{No, Res, head, hold, log, now, stamp, text, tools};
use serde_json::{Map, Value, json};
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering::Relaxed};
use std::sync::{Arc, Condvar, Mutex, PoisonError};
use std::time::Duration;

/// Of tools for one question.
pub const STEPS: u32 = 16;

/// The first whole sentence of a text that is still coming, and the rest. An abbreviation or a number ends none.
pub fn sentence(t: &str) -> Option<(&str, &str)> {
    for m in regex!(r#"[.!?…]["”’)]*\s+|\n+"#).find_iter(t).flatten() {
        let h = &t[..m.end()];
        if m.as_str().starts_with('.') && has(regex!(r"\b(Mr|Mrs|Ms|Dr|St|Prof|Jr|Sr|vs|No|approx|(?<!\S)[A-Z]|e\.g|i\.e|\d{1,3})\.\s+$"), h) && !has(regex!(r"\b(at|to|by|in|is|of)\s\d+\.\s+$"), h) { continue; }
        if h.trim().chars().count() > 1 { return Some((h, &t[m.end()..])); }
    }
    None
}

fn doing(tool: &str) -> &'static str {
    match tool {
        "open_app" => "Opening", "list_mail" => "Looking through mail", "read_mail" => "Reading mail", "send_mail" => "Writing", "list_events" => "Looking at the calendar", "add_event" => "Adding to the calendar", "weather" => "Checking the weather",
        "look_up" => "Looking it up", "read_page" => "Reading the page", "find_files" => "Looking for files", "read_file" => "Reading the file", "run_command" => "Running a command", _ => "Working",
    }
}

pub struct Turn {
    text: String,
    pub spoken: bool,
    dead: AtomicBool,
    pub said: Mutex<String>,
    /// What is not read aloud yet
    rest: Mutex<String>,
    pub used: AtomicU32,
    over: (Mutex<bool>, Condvar),
}
impl Turn {
    pub fn new(text: &str, spoken: bool) -> Self { Turn { text: text.into(), spoken, dead: AtomicBool::new(false), said: Mutex::default(), rest: Mutex::default(), used: AtomicU32::new(0), over: Default::default() } }
    pub fn dead(&self) -> bool { self.dead.load(Relaxed) }
    pub fn stop(&self) { self.dead.store(true, Relaxed); }
    fn alive(&self) -> Res<()> { if self.dead() { Err(No::Stopped) } else { Ok(()) } }
    pub fn aloud(&self, s: S) -> bool { s.voice.there() && { let i = hold(&s.inner); let how = text(&i.config.0, "speak"); how == "always" || self.spoken && how == "voice" } }
    fn heard(&self, s: S, t: &str) {
        if self.dead() { return; }
        *hold(&self.said) += t; s.tell(&json!({"event": "reply", "text": t}));
        if self.aloud(s) { let mut r = hold(&self.rest); *r += t; while let Some((h, rest)) = sentence(&r) { let rest = rest.to_string(); s.voice.say(s, h); *r = rest; } }
    }
    pub fn flush(&self, s: S) { let r = std::mem::take(&mut *hold(&self.rest)); if !self.dead() && self.aloud(s) { s.voice.say(s, &r); } }
    /// What comes next begins on a line of its own.
    pub fn new_line(&self, s: S) { let mut t = hold(&self.said); if !t.is_empty() && !t.ends_with('\n') { t.push('\n'); s.tell(&json!({"event": "reply", "text": "\n"})); } }
    fn ended(&self, limit: Duration) -> bool { *self.over.1.wait_timeout_while(hold(&self.over.0), limit, |o| !*o).unwrap_or_else(PoisonError::into_inner).0 }

    pub fn run(self: Arc<Self>, s: S, before: Option<Arc<Turn>>) {
        // two in one conversation would mix it up. One that hangs keeps it, and this one begins a new one
        if before.is_some_and(|b| !b.ended(Duration::from_secs(5))) { s.set_mind(None); }
        let mut its: Option<(Arc<dyn Mind>, usize)> = None;
        let r = s.guarded("turn", || self.think(s, &mut its)).unwrap_or_else(|| { s.set_mind(None); Err(No::Trouble("Something went wrong in the assistant.".into())) });
        if let (Err(_), Some((m, at))) = (&r, &its) { m.cut(*at); }
        // a conversation can grow too long for a model, the next question begins a new one
        if matches!(&r, Err(No::Trouble(_) | No::Refused(_))) && its.is_some_and(|i| i.1 > 0) && !self.dead() { s.set_mind(None); }
        *hold(&self.over.0) = true; self.over.1.notify_all();
        s.finished(&self, match &r { Ok(e) => e, Err(No::Trouble(e) | No::Refused(e)) => e, Err(No::Stopped) => "" });
    }
    /// Gives what is to be said although there is an answer, or nothing.
    fn think(&self, s: S, its: &mut Option<(Arc<dyn Mind>, usize)>) -> Res<String> {
        self.alive()?; let m = s.ready_mind()?; *its = Some((m.clone(), m.len())); { let h = s.hands(); let mut w = hold(&h.words); w.push('\n'); *w += &self.text; }
        m.ask(&format!("[{}{}]\n{}", stamp("%A, %B %-d, %Y, %-I:%M %p", now()), if self.spoken { ", spoken" } else { "" }, self.text)); s.set_state("thinking");
        for _ in 0..STEPS {
            let (calls, why) = m.think(&mut |t| self.heard(s, t), &|| self.dead())?; self.alive()?; self.flush(s);
            if calls.is_empty() { return Ok(if why == "length" || why == "max_tokens" { "The answer was too long and was cut off.".into() } else { String::new() }); }
            self.new_line(s); let mut out: Vec<Done> = vec![];
            for Call { id, name, given } in calls { let (t, bad) = self.use_tool(s, &name, given)?; out.push((id, t, bad)); }
            m.results(out); self.alive()?;
        }
        Ok("That took too many steps, so it was stopped.".into())
    }
    /// What a tool says, and whether it went wrong.
    pub fn use_tool(&self, s: S, name: &str, given: Option<Map<String, Value>>) -> Res<(String, bool)> {
        self.alive()?; s.tell(&json!({"event": "doing", "tool": name, "text": doing(name)}));
        let r = s.guarded(name, || tools::checked(name, given).and_then(|a| s.hands().use_tool(s, name, &a))).unwrap_or_else(|| Err(No::Refused("It did not work.".into())));
        let (t, bad) = match r { Ok(t) => (t, false), Err(No::Refused(t) | No::Trouble(t)) => (t, true), Err(No::Stopped) => return Err(No::Stopped) };
        // an AI can make up any name
        log(&format!("tool {} {}", head(name, 40).escape_debug(), if bad { "refused or failed" } else { "done" })); let t = head(&t, 16000); Ok((if t.is_empty() { "Done.".into() } else { t.into() }, bad))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn sentences() {
        for (t, h) in [("It is 5. Then", Some("It is 5. ")), ("Dr. Who came. He", Some("Dr. Who came. ")), ("No end", None), ("1. First", None), ("Well! Go", Some("Well! ")), ("a\nb", None), ("One line\nb", Some("One line\n")), ("J. Smith", None), ("At 3.5 percent", None), ("He said “go.” Then", Some("He said “go.” "))] { assert_eq!(sentence(t).map(|s| s.0), h, "{t}"); }
    }
}
