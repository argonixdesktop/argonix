// argonix-voice, the ears and the mouth, kept running while something can be heard or said
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::service::S;
use super::words::{has, regex, replace};
use super::{HERE, VOICE, ears, executable, head, hold, log, now, read_json, say, text};
use std::collections::VecDeque;
use std::fs;
use std::io::{BufRead, BufReader, Write};
use std::path::PathBuf;
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::{Arc, Mutex};
use std::time::Duration;

#[derive(Clone)]
pub struct Guest { pub id: String, pub name: String, program: PathBuf, text: bool }
/// Voices that are programs of their own, each in a folder: voice.json has a name, the program, and whether it reads text or sounds.
pub fn guests() -> Vec<Guest> {
    let Some(d) = VOICE.parent().map(|p| p.join("voices")) else { return vec![] };
    let mut all: Vec<Guest> = fs::read_dir(d).into_iter().flatten().flatten().filter_map(|e| {
        let g = read_json(&e.path().join("voice.json"))?; let program = e.path().join(PathBuf::from(g["program"].as_str()?).file_name()?); let id = e.file_name().into_string().ok()?;
        // it is told in one line where that is
        if !executable(&program) || program.as_os_str().len() >= 4000 || program.as_os_str().as_encoded_bytes().contains(&b'\n') { return None; }
        let name = text(&g, "name"); Some(Guest { name: head(if name.is_empty() { &id } else { name }, 40).into(), id, program, text: text(&g, "reads") != "sounds" })
    }).collect();
    all.sort_by(|a, b| a.id.cmp(&b.id)); all
}

struct Running { child: Mutex<Child>, to: Mutex<ChildStdin> }
#[derive(Default)]
struct State {
    p: Option<Arc<Running>>,
    /// How many sentences it has not said yet
    saying: usize,
    bad: u64,
    /// What it says about now
    own: VecDeque<String>,
    guest: Option<Guest>,
}
#[derive(Default)]
pub struct Voice(Mutex<State>);

impl Voice {
    pub fn there(&self) -> bool { VOICE.is_dir() }
    pub fn saying(&self) -> bool { hold(&self.0).saying > 0 }
    pub fn own(&self) -> String { hold(&self.0).own.iter().map(String::as_str).collect::<Vec<_>>().join(" ") }
    pub fn runs(&self) -> bool { hold(&self.0).p.is_some() }
    pub fn forgive(&self) { hold(&self.0).bad = 0; }
    pub fn wanted(&self, s: S) -> bool { let i = hold(&s.inner); i.config.flag("on") && i.config.flag("wake") && !i.locked }

    /// Tells it something, and starts it for that if need be.
    pub fn send(&self, s: S, line: &str) -> bool { self.line(s, &mut hold(&self.0), line, true) }
    /// Only if it runs.
    pub fn tell(&self, s: S, line: &str) -> bool { self.line(s, &mut hold(&self.0), line, false) }
    fn line(&self, s: S, st: &mut State, line: &str, start: bool) -> bool {
        if !self.there() { return false; }
        let alive = st.p.as_ref().is_some_and(|p| p.child.try_lock().is_ok_and(|mut c| matches!(c.try_wait(), Ok(None))));
        if !alive {
            if !start || st.bad > 5 { return false; }
            let mut child = match Command::new(HERE.join("argonix-voice")).arg(&*VOICE).stdin(Stdio::piped()).stdout(Stdio::piped()).spawn() { Ok(c) => c, Err(e) => { log(&format!("no voice: {e}")); return false; } };
            let (Some(to), Some(from)) = (child.stdin.take(), child.stdout.take()) else { return false };
            let p = Arc::new(Running { child: Mutex::new(child), to: Mutex::new(to) }); st.p = Some(p.clone()); st.saying = 0;
            std::thread::spawn(move || s.voice.hear(s, &p, BufReader::new(from))); self.setup_in(s, st);
        }
        Self::write(st, line)
    }
    fn write(st: &State, line: &str) -> bool { st.p.as_ref().is_some_and(|p| { let mut l = line.replace('\n', " "); l.push('\n'); let mut to = hold(&p.to); to.write_all(l.as_bytes()).and_then(|()| to.flush()).is_ok() }) }
    fn setup_in(&self, s: S, st: &mut State) {
        let wake = self.wanted(s); let i = hold(&s.inner); let c = &i.config; let guest = text(&c.0, "guest");
        st.guest = if guest.is_empty() { None } else { guests().into_iter().find(|g| g.id == guest) };
        let known = i.me.as_ref().filter(|_| c.flag("only_me")).map(|m| format!(" {}", m.print.iter().map(|x| format!("{x:.5}")).collect::<Vec<_>>().join(","))).unwrap_or_default(); let on = |x| if x { "on" } else { "off" };
        let all = [format!("guest{}", st.guest.as_ref().map(|g| format!(" {}", g.program.display())).unwrap_or_default()), format!("voice {} {:.2}", c.0[if ears::natural(&VOICE) { "person" } else { "voice" }].as_i64().unwrap_or(0), c.0["speed"].as_f64().unwrap_or(1.)),
            format!("known{known}"), format!("over {}", on(c.flag("flow"))), format!("learn {}", on(i.learnt.is_some())), format!("wake {}", on(wake))];
        drop(i);
        for l in all { Self::write(st, &l); }
    }
    pub fn setup(&self, s: S) { let mut st = hold(&self.0); if st.p.is_some() { self.setup_in(s, &mut st); } }
    /// After a change of the settings or the lock.
    pub fn tune(&self, s: S) {
        let wanted = self.wanted(s); let (learning, on) = { let i = hold(&s.inner); (i.learnt.is_some(), i.config.flag("on")) };
        if wanted || learning { if self.send(s, if wanted { "wake on" } else { "wake off" }) { self.setup(s); } }
        else if self.runs() { self.setup(s); self.tell(s, "cancel"); self.tell(s, "wake off"); }
        if !on { self.end(); }
    }
    pub fn end(&self) {
        let Some(p) = hold(&self.0).p.take() else { return }; let mut c = hold(&p.child); super::signal(c.id(), libc::SIGTERM);
        for _ in 0..100 { if !matches!(c.try_wait(), Ok(None)) { return; } std::thread::sleep(Duration::from_millis(10)); }
        let _ = c.kill(); let _ = c.wait();
    }
    pub fn say(&self, s: S, words: &str) {
        let taught = hold(&s.inner).config.taught(); let mut st = hold(&self.0);
        let t = if st.guest.as_ref().is_some_and(|g| g.text) { say::written(words, &taught) } else { say::aloud(words, &taught) };
        if !has(regex!(r"\w"), &t) { return; }
        let keep = st.saying + 2; while st.own.len() > keep { st.own.pop_front(); }
        st.own.push_back(say::plain(words));
        // no word and no sounds are cut in two
        let t = if t.chars().count() <= 1500 { t } else { replace(regex!(r"(?:\s|\[\[)\S*$"), head(&t, 1500), "") };
        if self.line(s, &mut st, &format!("say {t}"), true) { st.saying += 1; }
    }
    pub fn quiet(&self, s: S) { let mut st = hold(&self.0); st.saying = 0; self.line(s, &mut st, "quiet", false); }

    fn hear(&self, s: S, p: &Arc<Running>, mut from: BufReader<std::process::ChildStdout>) {
        let born = now(); let mut l = vec![];
        while { l.clear(); from.read_until(b'\n', &mut l).unwrap_or(0) > 0 } {
            let t = String::from_utf8_lossy(&l); let t = t.trim_end_matches('\n'); let (what, rest) = t.split_once(' ').unwrap_or((t, ""));
            if what == "spoken" { let mut st = hold(&self.0); st.saying = st.saying.saturating_sub(1); }
            s.guarded("voice", || s.from_voice(what, rest));
        }
        let code = hold(&p.child).wait();
        let bad = {
            let mut st = hold(&self.0); if !st.p.as_ref().is_some_and(|x| Arc::ptr_eq(x, p)) { return; }
            st.p = None; st.saying = 0; st.bad = if now() - born < 60. { st.bad + 1 } else { 1 }; st.bad
        };
        log(&format!("the voice ended, {}", code.map_or_else(|e| e.to_string(), |c| c.to_string()))); s.from_voice("gone", "");
        if bad <= 5 { std::thread::sleep(Duration::from_secs(2 * bad)); self.tune(s); }
    }
}
