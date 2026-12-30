// The line to argonix-maild, which does the work whether a window is open or not
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use crate::kit::{l, on_main, program};
use serde_json::{Value, json};
use std::{cell::RefCell, collections::HashMap, io::{BufRead, BufReader, Write}, os::unix::{net::UnixStream, process::CommandExt}, process::{Child, Command, Stdio}, rc::Rc, time::Duration};

type Done = Box<dyn FnOnce(Result<Value, String>)>;
#[derive(Default)] struct Line { out: Option<UnixStream>, next: i64, open: HashMap<i64, Done>, waiting: Vec<String>, event: Option<Rc<dyn Fn(Value)>> }
thread_local! { static LINE: RefCell<Line> = RefCell::default(); }

/// The events are those of the service, and "connected" and "lost" of this line itself
pub fn start(app: &'static str, event: impl Fn(Value) + 'static) { LINE.with_borrow_mut(|l| l.event = Some(Rc::new(event))); std::thread::spawn(move || listen(app)); }
/// Asks the service for something. Before it is there the question waits
pub fn call(method: &str, params: Value, done: impl FnOnce(Result<Value, String>) + 'static) {
    LINE.with_borrow_mut(|k| { k.next += 1; let i = k.next; k.open.insert(i, Box::new(done)); let s = format!("{}\n", json!({"id": i, "method": method, "params": params})); if let Some(o) = &mut k.out { let _ = o.write_all(s.as_bytes()); } else { k.waiting.push(s); } });
}
fn event(v: Value) { if let Some(f) = LINE.with_borrow(|l| l.event.clone()) { f(v); } }
fn heard(mut v: Value) {
    if !v["event"].is_null() { return event(v); }
    let Some(done) = v["id"].as_i64().and_then(|i| LINE.with_borrow_mut(|l| l.open.remove(&i))) else { return }; done(match v["error"].as_str() { Some(e) if !e.is_empty() => Err(e.into()), _ => Ok(v["result"].take()) });
}
fn found(app: &'static str, mut s: UnixStream) {
    let _ = s.write_all(format!("{}\n", json!({"id": 0, "method": "subscribe", "params": {"app": app}})).as_bytes());
    LINE.with_borrow_mut(|l| { for w in l.waiting.drain(..) { let _ = s.write_all(w.as_bytes()); } l.out = Some(s); }); event(json!({"event": "connected"}));
}
fn lost() { let left = LINE.with_borrow_mut(|l| { l.out = None; std::mem::take(&mut l.open) }); for d in left.into_values() { d(Err(l("The mail service stopped. It is started again.").into())); } event(json!({"event": "lost"})); }
/// The session starts it with the first account, before that the program does
fn start_service(was: &mut Option<Child>) {
    if was.as_mut().is_some_and(|c| matches!(c.try_wait(), Ok(None))) { return; }
    let mut c = Command::new(program("argonix-maild")); c.stdin(Stdio::null()); unsafe { c.pre_exec(|| { libc::setsid(); Ok(()) }); } *was = c.spawn().ok();
}
fn listen(app: &'static str) {
    let at = std::path::PathBuf::from(std::env::var_os("XDG_RUNTIME_DIR").unwrap_or_else(|| format!("/run/user/{}", unsafe { libc::getuid() }).into())).join("argonix-mail.sock"); let (mut tries, mut service) = (0, None);
    loop {
        let Some((s, out)) = UnixStream::connect(&at).ok().and_then(|s| s.try_clone().ok().map(|o| (s, o))) else { if tries % 20 == 0 { start_service(&mut service); } tries += 1; std::thread::sleep(Duration::from_millis(150)); continue };
        tries = 0; on_main(move || found(app, out)); let mut lines = BufReader::with_capacity(1 << 16, s); let mut one = vec![];
        while { one.clear(); matches!(lines.read_until(b'\n', &mut one), Ok(n) if n > 0) } { if let Ok(v) = serde_json::from_slice::<Value>(&one) { on_main(move || heard(v)); } }
        on_main(lost); std::thread::sleep(Duration::from_millis(300));
    }
}
