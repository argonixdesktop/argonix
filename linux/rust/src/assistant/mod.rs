// The assistant, "Hey Argonix": hears, thinks with the AI the person chose, and does things on the computer
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// It runs in the session of the person and never as root. Here is what its parts share
use serde_json::Value;
use std::ffi::CString;
use std::fs::{self, File, OpenOptions};
use std::io::{self, Read, Write};
use std::os::fd::AsRawFd;
use std::os::unix::fs::{DirBuilderExt, OpenOptionsExt};
use std::os::unix::process::CommandExt;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::{LazyLock, Mutex, MutexGuard, PoisonError};
use std::time::{SystemTime, UNIX_EPOCH};

pub mod alarms;
pub mod ears;
pub mod minds;
pub mod name;
pub mod programs;
pub mod say;
pub mod service;
pub mod tools;
pub mod turn;
pub mod voice;
pub mod web;
pub mod words;

/// Why something was not done.
#[derive(Debug, Clone, PartialEq)]
pub enum No {
    /// Told to the person in these words
    Trouble(String),
    /// Told to the AI, which tells the person
    Refused(String),
    /// Nothing went wrong, the person wants it no more
    Stopped,
}
pub type Res<T> = Result<T, No>;
pub fn trouble<T>(text: impl Into<String>) -> Res<T> { Err(No::Trouble(text.into())) }
pub fn refused<T>(text: impl Into<String>) -> Res<T> { Err(No::Refused(text.into())) }

/// What a lock holds, also after somebody holding it broke off: every change here is made in one step.
pub fn hold<T: ?Sized>(m: &Mutex<T>) -> MutexGuard<'_, T> { m.lock().unwrap_or_else(PoisonError::into_inner) }

pub fn log(text: &str) { let _ = writeln!(io::stderr(), "{} {text}", stamp("%F %T", now())); }

// --- places

fn variable(name: &str) -> Option<PathBuf> { std::env::var_os(name).filter(|v| !v.is_empty()).map(PathBuf::from) }
pub static HOME: LazyLock<PathBuf> = LazyLock::new(|| variable("HOME").unwrap_or_else(|| "/".into()));
/// Where the program itself lies, and its companions with it.
pub static HERE: LazyLock<PathBuf> = LazyLock::new(|| std::env::current_exe().ok().and_then(|p| p.parent().map(Path::to_path_buf)).unwrap_or_else(|| "/usr/lib/argonix/bin".into()));
// SAFETY: takes nothing and cannot fail
pub static RUN: LazyLock<PathBuf> = LazyLock::new(|| variable("XDG_RUNTIME_DIR").unwrap_or_else(|| format!("/run/user/{}", unsafe { libc::getuid() }).into()));
pub static KEPT: LazyLock<PathBuf> = LazyLock::new(|| variable("XDG_CONFIG_HOME").unwrap_or_else(|| HOME.join(".config")).join("argonix/assistant"));
pub static VOICE: LazyLock<PathBuf> = LazyLock::new(|| variable("ARGONIX_VOICE").unwrap_or_else(|| variable("XDG_DATA_HOME").unwrap_or_else(|| HOME.join(".local/share")).join("argonix/voice")));
pub static APP: LazyLock<PathBuf> = LazyLock::new(|| HERE.join("../System/Library/CoreServices/Argonix.app/Contents/MacOS/Argonix"));
pub fn socket_path() -> PathBuf { RUN.join("argonix-assistant.sock") }

// --- time, in the language of the person

pub fn now() -> f64 { SystemTime::now().duration_since(UNIX_EPOCH).map_or(0., |d| d.as_secs_f64()) }
pub fn local(t: i64) -> libc::tm {
    // SAFETY: all zeros is a valid tm, and both pointers are good for the call
    unsafe { let mut m: libc::tm = std::mem::zeroed(); libc::localtime_r(&t, &mut m); m }
}
/// The moment a clock on the wall shows this, whether summer or winter.
pub fn moment(year: i32, month: i32, day: i32, hour: i32, minute: i32, second: i32) -> i64 {
    // SAFETY: as above
    unsafe {
        let mut m: libc::tm = std::mem::zeroed();
        (m.tm_year, m.tm_mon, m.tm_mday, m.tm_hour, m.tm_min, m.tm_sec, m.tm_isdst) = (year - 1900, month - 1, day, hour, minute, second, -1);
        libc::mktime(&mut m)
    }
}
pub fn stamp(format: &str, t: f64) -> String {
    let m = local(t as i64); let f = CString::new(format).unwrap_or_default(); let mut b = [0u8; 300];
    // SAFETY: it writes no more than the size it is told, and ends with a zero
    let n = unsafe { libc::strftime(b.as_mut_ptr().cast(), b.len(), f.as_ptr(), &m) };
    String::from_utf8_lossy(&b[..n]).into_owned()
}
/// The languages and formats the person chose, for `stamp`.
pub fn use_language() {
    // SAFETY: called once, before there are other threads
    unsafe { libc::setlocale(libc::LC_ALL, c"".as_ptr()); }
}

// --- files

pub fn private_dir(d: &Path) -> io::Result<()> { fs::DirBuilder::new().recursive(true).mode(0o700).create(d) }
pub fn private_file(p: &Path) -> io::Result<File> { OpenOptions::new().write(true).create(true).truncate(true).mode(0o600).open(p) }
fn beside(p: &Path) -> PathBuf { let mut n = p.as_os_str().to_owned(); n.push(".new"); n.into() }
/// Replaces a file in one step, for nobody else to read.
pub fn keep(p: &Path, b: &[u8]) -> io::Result<()> {
    if let Some(d) = p.parent() { private_dir(d)?; }
    let new = beside(p); private_file(&new)?.write_all(b)?; fs::rename(&new, p)
}
pub fn pretty(v: &Value) -> String {
    let mut b = vec![]; let mut s = serde_json::Serializer::with_formatter(&mut b, serde_json::ser::PrettyFormatter::with_indent(b" "));
    if serde::Serialize::serialize(v, &mut s).is_err() { return String::new(); }
    String::from_utf8(b).unwrap_or_default()
}
pub fn keep_json(p: &Path, v: &Value) { if let Err(e) = keep(p, pretty(v).as_bytes()) { log(&format!("{} is not kept: {e}", p.display())); } }
pub fn read_json(p: &Path) -> Option<Value> { serde_json::from_slice(&fs::read(p).ok()?).ok() }
pub fn executable(p: &Path) -> bool {
    let Ok(c) = CString::new(p.as_os_str().as_encoded_bytes()) else { return false };
    // SAFETY: a text that ends with a zero
    p.is_file() && unsafe { libc::access(c.as_ptr(), libc::X_OK) == 0 }
}

// --- text out of JSON

/// A text in it, or an empty one.
pub fn text<'a>(v: &'a Value, key: &str) -> &'a str { v[key].as_str().unwrap_or("") }
/// A text for people of whatever it is.
pub fn plain(v: &Value) -> String { match v { Value::String(s) => s.clone(), Value::Null => String::new(), o => o.to_string() } }
/// The first N characters.
pub fn head(t: &str, n: usize) -> &str { t.char_indices().nth(n).map_or(t, |(i, _)| &t[..i]) }
pub fn one_line(t: &str) -> String { t.split_whitespace().collect::<Vec<_>>().join(" ") }

// --- other programs

/// Lets a program lead a session of its own, so that all it starts can be ended with it.
pub fn apart(c: &mut Command) -> &mut Command {
    // SAFETY: setsid is allowed between fork and exec
    unsafe { c.pre_exec(|| { libc::setsid(); Ok(()) }) }
}
/// To a program started with `apart`, and all it started.
pub fn signal_all(pid: u32, signal: i32) {
    // SAFETY: takes numbers only. 0 and 1 would mean others than the program
    if let Ok(p @ 2..) = i32::try_from(pid) { unsafe { libc::killpg(p, signal); } }
}
pub fn signal(pid: u32, signal: i32) {
    // SAFETY: as above
    if let Ok(p @ 2..) = i32::try_from(pid) { unsafe { libc::kill(p, signal); } }
}

// --- notify(3) of the desktop, see linux/objc-compat/notify-compat.c: a file for each name with a count and a state

fn notes() -> PathBuf { RUN.join("argon-notify") }
pub fn record(name: &str) -> (u64, u64) {
    match fs::read(notes().join(name)) {
        Ok(b) if b.len() >= 16 => { let n = |at: usize| u64::from_ne_bytes(b[at..at + 8].try_into().unwrap_or_default()); (n(0), n(8)) }
        _ => (0, 0),
    }
}
pub fn post(name: &str, state: Option<u64>) {
    let go = || -> io::Result<()> {
        let d = notes(); private_dir(&d)?;
        let l = OpenOptions::new().read(true).write(true).create(true).truncate(false).mode(0o600).open(d.join(".lock"))?; l.lock()?;
        let (count, old) = record(name); let new = d.join(format!(".{name}.{}", std::process::id()));
        let mut b = (count.wrapping_add(1)).to_ne_bytes().to_vec(); b.extend(state.unwrap_or(old).to_ne_bytes());
        private_file(&new)?.write_all(&b)?; fs::rename(&new, d.join(name))
    };
    if let Err(e) = go() { log(&format!("{name} is not posted: {e}")); }
}
/// Calls `heard` with the name after each post of one of these. Does not come back.
pub fn watch(names: &[&str], heard: impl Fn(&str)) {
    let d = notes(); let _ = private_dir(&d); let mut seen: Vec<u64> = names.iter().map(|n| record(n).0).collect();
    let Ok(at) = CString::new(d.as_os_str().as_encoded_bytes()) else { return };
    // SAFETY: the number that comes back is a new file that belongs to nobody else
    let mut f = unsafe {
        let n = libc::inotify_init1(libc::IN_CLOEXEC);
        if n < 0 { return log("the desktop cannot be listened to"); }
        <File as std::os::fd::FromRawFd>::from_raw_fd(n)
    };
    // SAFETY: an open file and a text that ends with a zero
    if unsafe { libc::inotify_add_watch(f.as_raw_fd(), at.as_ptr(), libc::IN_MOVED_TO) } < 0 { return log("the desktop cannot be listened to"); }
    let mut b = vec![0u8; 65536];
    loop {
        match f.read(&mut b) { Ok(0) => return, Ok(_) => {} Err(e) if e.kind() == io::ErrorKind::Interrupted => continue, Err(_) => return }
        // which it was is looked up in the files: messages can be lost when many come at once
        for (i, n) in names.iter().enumerate() {
            let c = record(n).0;
            if c != seen[i] { seen[i] = c; heard(n); }
        }
    }
}

/// The name of the person, from the list of accounts.
pub fn person() -> String {
    // SAFETY: takes nothing and cannot fail
    let id = unsafe { libc::getuid() }.to_string();
    let l = crate::Run::session("getent").args(["passwd", &id]).seconds(10).done().map(|s| s.text()).unwrap_or_default();
    l.split(':').nth(4).and_then(|g| g.split(',').next()).unwrap_or("").trim().to_string()
}
/// How the person's language writes numbers and dates, such as en_US.
pub fn region() -> String {
    ["LC_ALL", "LC_CTYPE", "LANG"].iter().find_map(|v| std::env::var(v).ok().filter(|v| !v.is_empty())).map(|v| v.split(['.', '@']).next().unwrap_or("").to_string()).filter(|v| v != "C" && v != "POSIX").unwrap_or_else(|| "en_US".into())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn times() {
        let t = moment(2026, 12, 28, 15, 4, 5);
        assert_eq!(stamp("%Y-%m-%d %H:%M:%S", t as f64), "2026-12-28 15:04:05");
        assert_eq!(moment(2026, 12, 32, 0, 0, 0), moment(2027, 1, 1, 0, 0, 0));
    }
    #[test]
    fn heads() { assert_eq!((head("äbc", 2), head("a", 5), head("", 1)), ("äb", "a", "")); }
}
