// argonix-assistant - "Hey Argonix": hears, thinks with the AI the person chose, and does things on the computer
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::assistant::{log, pretty, service, socket_path, use_language};
use argonix::{arguments, fail, is_root, say};
use service::Service;
use std::fs::{self, OpenOptions};
use std::io::Read;
use std::os::fd::IntoRawFd;
use std::os::unix::fs::OpenOptionsExt;
use std::os::unix::net::{UnixListener, UnixStream};
use std::sync::atomic::{AtomicI32, Ordering::Relaxed};
use std::time::Duration;

const USAGE: &str = "usage: argonix-assistant [call METHOD [JSON]]";
static BELL: AtomicI32 = AtomicI32::new(-1);
extern "C" fn rung(_: libc::c_int) {
    // SAFETY: write is allowed here, and the number stays open
    unsafe { libc::write(BELL.load(Relaxed), b"x".as_ptr().cast(), 1); }
}

fn main() {
    let a = arguments(USAGE); let a: Vec<&str> = a.iter().map(String::as_str).collect();
    match a[..] {
        ["call", method] => call(method, "{}"),
        ["call", method, json, ..] => call(method, json),
        [] => serve(),
        _ => fail(USAGE, 2),
    }
}
fn call(method: &str, json: &str) {
    let p = serde_json::from_str(json).unwrap_or_else(|e| fail(&format!("This is no JSON: {e}"), 2));
    match UnixStream::connect(socket_path()).and_then(|s| service::asked(s, method, p, 0)) { Ok(Ok(r)) => say(&pretty(&r)), Ok(Err(e)) => fail(&e, 1), Err(e) => fail(&e.to_string(), 1) }
}
fn serve() {
    if is_root() { fail("The assistant belongs to a person and does not run as root.", 1); }
    use_language(); let at = socket_path();
    // one of an earlier start of the desktop gives way, its window has lost its display
    if UnixStream::connect(&at).and_then(|s| service::asked(s, "quit", serde_json::json!({}), 5)).is_ok() { std::thread::sleep(Duration::from_millis(500)); }
    let mut name = at.clone().into_os_string(); name.push(".lock");
    let hold = OpenOptions::new().write(true).create(true).truncate(false).mode(0o600).open(name).unwrap_or_else(|e| fail(&format!("There is no place to run in: {e}"), 1));
    if !(0..50).any(|_| hold.try_lock().is_ok() || { std::thread::sleep(Duration::from_millis(100)); false }) { log("another one is running"); return; }
    let _ = fs::remove_file(&at);
    // SAFETY: takes a number only
    unsafe { libc::umask(0o077); }
    let l = UnixListener::bind(&at).unwrap_or_else(|e| fail(&format!("It cannot be reached: {e}"), 1));
    let (mut bell, to) = std::io::pipe().unwrap_or_else(|e| fail(&e.to_string(), 1)); BELL.store(to.into_raw_fd(), Relaxed);
    // SAFETY: the handler only writes a byte
    for n in [libc::SIGTERM, libc::SIGINT, libc::SIGHUP] { unsafe { libc::signal(n, rung as extern "C" fn(libc::c_int) as libc::sighandler_t); } }
    let s = Service::begin();
    std::thread::spawn(move || { let mut b = [0u8]; let _ = bell.read(&mut b); s.end() });
    s.serve(&l);
}
