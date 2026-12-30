// argonix-maild - the mail of one person: fetched, kept searchable, sent, and announced. "argonix-mail" is the same from a shell
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::assistant::{pretty, private_dir, stamp};
use argonix::mail::{DATA, herald::open_app, log, service::{Service, call}, socket_path, store::{Row, int, text}};
use argonix::{arguments, fail, is_root, say};
use serde_json::{Value, json};
use std::os::fd::AsRawFd;
use std::os::unix::{fs::{MetadataExt, OpenOptionsExt}, net::UnixListener};
use std::time::Duration;

const USAGE: &str = "usage: argonix-mail list | unread | search WORDS | read ID | show ID | check | write ADDRESS | calendar [FILE] | call METHOD [JSON]";
fn main() {
    let shell = std::env::args_os().next().is_some_and(|a| std::path::Path::new(&a).file_name() == Some("argonix-mail".as_ref()));
    let a = arguments(USAGE); let a: Vec<&str> = a.iter().map(String::as_str).collect();
    if !shell { if is_root() { fail("Mail belongs to a person and does not run as root.", 1); } return serve(); }
    let (method, p) = match a[..] {
        ["list"] => ("list", json!({"role": "inbox", "limit": 30})), ["unread"] => ("list", json!({"role": "inbox", "unread": true})), ["search", ref w @ ..] if !w.is_empty() => ("search", json!({"query": w.join(" ")})),
        ["read", i] => ("get", json!({"id": number(i)})), ["show", i] => ("show", json!({"message": number(i)})), ["write", to] => ("show", json!({"mailto": to})), ["calendar"] => ("cal_show", json!({})), ["calendar", f] => ("cal_show", json!({"path": f})),
        ["check"] => ("check", json!({})), ["call", m] => (m, json!({})), ["call", m, j] => (m, serde_json::from_str(j).unwrap_or_else(|e| fail(&format!("This is no JSON: {e}"), 2))), _ => fail(USAGE, 2),
    };
    let r = match call(method, &p) {
        Ok(Ok(r)) => r, Ok(Err(e)) => fail(&e, 1),
        // without an account nothing runs yet, Mail starts it
        Err(_) => match a[..] { ["write", to] => return open_app("Mail", &["--mailto".into(), to.into()]), ["calendar", ref f @ ..] => return open_app("Calendar", &f.iter().map(|f| (*f).to_string()).collect::<Vec<_>>()), _ => fail("The mail service is not running.", 1) },
    };
    match a[0] {
        "call" => say(&pretty(&r)), "read" => if let Value::Object(m) = &r { say(&format!("From: {} <{}>\nSubject: {}\n\n{}", text(m, "sender"), text(m, "address"), text(m, "subject"), text(m, "text"))); },
        "list" | "unread" | "search" => for m in r.as_array().into_iter().flatten().filter_map(Value::as_object) { line(m); }, _ => {}
    }
}
fn number(t: &str) -> i64 { t.parse().unwrap_or_else(|_| fail(USAGE, 2)) }
fn line(m: &Row) { let who = if text(m, "sender").is_empty() { text(m, "address") } else { text(m, "sender") }; say(&format!("{:>6} {} {}  {:24}  {}", int(m, "id"), if int(m, "seen") == 0 { '*' } else { ' ' }, stamp("%F %H:%M", int(m, "date") as f64), who.chars().take(24).collect::<String>(), text(m, "subject"))); }

fn serve() {
    // SAFETY: takes a number only
    unsafe { libc::umask(0o077); }
    let none = |e: std::io::Error| -> ! { fail(&format!("There is no place to run in: {e}"), 1) }; private_dir(&DATA).unwrap_or_else(|e| none(e));
    // one at a time: a second one waits here until the first is gone, two would fetch everything twice
    let hold = std::fs::OpenOptions::new().write(true).create(true).truncate(false).mode(0o600).open(DATA.join("lock")).unwrap_or_else(|e| none(e)); hold.lock().unwrap_or_else(|e| none(e));
    let at = socket_path(); let _ = std::fs::remove_file(&at); let l = UnixListener::bind(&at).unwrap_or_else(|e| fail(&format!("It cannot be reached: {e}"), 1)); let mine = std::fs::metadata(&at).map(|m| m.ino()).ok();
    // the directory of the session goes when the person logs out, nobody could reach this one any more
    std::thread::spawn(move || loop { std::thread::sleep(Duration::from_secs(10)); if std::fs::metadata(&at).map(|m| m.ino()).ok() != mine { std::process::exit(0); } });
    let s = Service::begin().unwrap_or_else(|e| fail(&e.to_string(), 1)); log("ready");
    for c in l.incoming().flatten() {
        let mut who = libc::ucred { pid: 0, uid: u32::MAX, gid: 0 }; let mut n = size_of::<libc::ucred>() as libc::socklen_t;
        // SAFETY: an open socket, and a place as large as it is said to be
        let same = unsafe { libc::getsockopt(c.as_raw_fd(), libc::SOL_SOCKET, libc::SO_PEERCRED, (&raw mut who).cast(), &mut n) == 0 && who.uid == libc::getuid() };
        if same { let s = s.clone(); std::thread::spawn(move || s.serve(c)); }
    }
}
