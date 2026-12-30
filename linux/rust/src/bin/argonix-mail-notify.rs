// argonix-mail-notify - shows the notifications of argonix-maild and tells it what the person did with them
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// usage: argonix-mail-notify MAIL.app CALENDAR.app
// reads lines   KEY <tab> mail|open|event|invite <tab> TITLE <tab> BODY
// writes lines  KEY <tab> default|read|trash|snooze|accept|decline|inline-reply [<tab> TEXT, line ends as \n]
use std::{collections::VecDeque, ffi::{CStr, CString, c_char, c_int, c_void}, io::Write, ptr::{null, null_mut}};

#[repr(C)] struct BusError { name: *const c_char, message: *const c_char, free: c_int }
type Heard = unsafe extern "C" fn(*mut c_void, *mut c_void, *mut BusError) -> c_int;
#[link(name = "systemd")] unsafe extern "C" {
    fn sd_bus_open_user(b: *mut *mut c_void) -> c_int; fn sd_bus_get_fd(b: *mut c_void) -> c_int; fn sd_bus_get_events(b: *mut c_void) -> c_int; fn sd_bus_process(b: *mut c_void, m: *mut *mut c_void) -> c_int;
    fn sd_bus_match_signal(b: *mut c_void, slot: *mut *mut c_void, from: *const c_char, path: *const c_char, interface: *const c_char, member: *const c_char, f: Heard, data: *mut c_void) -> c_int;
    fn sd_bus_message_new_method_call(b: *mut c_void, m: *mut *mut c_void, to: *const c_char, path: *const c_char, interface: *const c_char, member: *const c_char) -> c_int;
    fn sd_bus_message_append(m: *mut c_void, types: *const c_char, ...) -> c_int; fn sd_bus_message_read(m: *mut c_void, types: *const c_char, ...) -> c_int; fn sd_bus_message_open_container(m: *mut c_void, kind: c_char, contents: *const c_char) -> c_int; fn sd_bus_message_close_container(m: *mut c_void) -> c_int;
    fn sd_bus_call(b: *mut c_void, m: *mut c_void, usec: u64, e: *mut BusError, answer: *mut *mut c_void) -> c_int; fn sd_bus_error_free(e: *mut BusError); fn sd_bus_message_unref(m: *mut c_void) -> *mut c_void;
}
const NAME: &CStr = c"org.freedesktop.Notifications";
const PATH: &CStr = c"/org/freedesktop/Notifications";
const KEPT: usize = 256;
type Shown = VecDeque<(u32, String)>;

fn text(s: &str) -> CString { CString::new(s.replace('\0', "")).unwrap_or_default() }
/// the body may carry marks, what a stranger wrote must not
fn escaped(s: &str) -> String {
    let mut out = String::new(); for c in s.chars() { if out.len() > 2000 { break; } match c { '<' => out += "&lt;", '>' => out += "&gt;", '&' => out += "&amp;", c => out.push(c) } } out
}
fn answer(key: &str, action: &str, reply: Option<&str>) -> String { let mut s = format!("{key}\t{action}"); if let Some(r) = reply { s.push('\t'); s += &r.replace('\r', "").replace('\n', "\\n"); } s.push('\n'); s }
fn say(s: &str) { let mut o = std::io::stdout().lock(); if o.write_all(s.as_bytes()).and_then(|_| o.flush()).is_err() { std::process::exit(0); } }

/// what a signal says: the key of the notification, and a text
unsafe fn heard(m: *mut c_void, data: *mut c_void) -> Option<(String, String)> {
    let (mut id, mut s) = (0u32, null::<c_char>()); if unsafe { sd_bus_message_read(m, c"us".as_ptr(), &mut id as *mut u32, &mut s as *mut *const c_char) } < 0 || s.is_null() { return None; }
    let shown = unsafe { &*(data as *const std::cell::RefCell<Shown>) }; let key = shown.borrow().iter().find(|k| k.0 == id && id != 0)?.1.clone(); Some((key, unsafe { CStr::from_ptr(s) }.to_string_lossy().into()))
}
unsafe extern "C" fn acted(m: *mut c_void, data: *mut c_void, _e: *mut BusError) -> c_int { if let Some((key, action)) = unsafe { heard(m, data) } && action != "inline-reply" { say(&answer(&key, &action, None)); } 0 }
unsafe extern "C" fn replied(m: *mut c_void, data: *mut c_void, _e: *mut BusError) -> c_int { if let Some((key, words)) = unsafe { heard(m, data) } { say(&answer(&key, "inline-reply", Some(&words))); } 0 }

fn actions(kind: &str) -> &'static [&'static CStr] {
    match kind {
        "mail" => &[c"default", c"Open", c"inline-reply", c"Reply", c"read", c"Mark as Read", c"trash", c"Move to Trash"], "event" => &[c"default", c"Open", c"snooze", c"Snooze"],
        "invite" => &[c"default", c"Open", c"accept", c"Accept", c"decline", c"Decline"], _ => &[c"default", c"Open"],
    }
}
fn show(bus: *mut c_void, line: &str, icons: &[CString; 2], shown: &std::cell::RefCell<Shown>) {
    let mut p = line.splitn(4, '\t'); let (Some(key), Some(kind), Some(title), Some(body)) = (p.next(), p.next(), p.next(), p.next()) else { return };
    // a key with a c is about the calendar. What is due stays until somebody has seen it
    let (dates, due) = (key.starts_with('c'), kind == "event"); let (title, body) = (text(title), text(&escaped(body)));
    unsafe {
        let (mut m, mut back, mut id) = (null_mut(), null_mut(), 0u32); let mut e = BusError { name: null(), message: null(), free: 0 }; if sd_bus_message_new_method_call(bus, &mut m, NAME.as_ptr(), PATH.as_ptr(), NAME.as_ptr(), c"Notify".as_ptr()) < 0 { return; }
        sd_bus_message_append(m, c"susss".as_ptr(), if dates { c"Calendar" } else { c"Mail" }.as_ptr(), 0u32, icons[dates as usize].as_ptr(), title.as_ptr(), body.as_ptr());
        sd_bus_message_open_container(m, b'a' as c_char, c"s".as_ptr()); for a in actions(kind) { sd_bus_message_append(m, c"s".as_ptr(), a.as_ptr()); } sd_bus_message_close_container(m);
        let sound = if due { c"appointment-soon" } else if dates { c"message-new-instant" } else { c"message-new-email" };
        sd_bus_message_append(m, c"a{sv}i".as_ptr(), 2 as c_int, c"category".as_ptr(), c"s".as_ptr(), if dates { c"x-argonix.calendar" } else { c"email.arrived" }.as_ptr(), c"sound-name".as_ptr(), c"s".as_ptr(), sound.as_ptr(), if due { 0 } else { -1 as c_int });
        let r = sd_bus_call(bus, m, 10_000_000, &mut e, &mut back);
        if r >= 0 && sd_bus_message_read(back, c"u".as_ptr(), &mut id as *mut u32) >= 0 { let mut s = shown.borrow_mut(); s.push_back((id, key.into())); if s.len() > KEPT { s.pop_front(); } }
        else { eprintln!("argonix-mail-notify: {}", if e.message.is_null() { std::io::Error::from_raw_os_error(-r).to_string() } else { CStr::from_ptr(e.message).to_string_lossy().into() }); }
        sd_bus_error_free(&mut e); sd_bus_message_unref(m); sd_bus_message_unref(back);
    }
}
fn main() {
    let a: Vec<String> = std::env::args().collect(); let [_, mail, calendar] = &a[..] else { eprintln!("usage: argonix-mail-notify MAIL.app CALENDAR.app"); std::process::exit(1) };
    let icons = [mail, calendar].map(|a| text(&format!("{a}/Contents/Resources/AppIcon.png"))); let shown = std::cell::RefCell::new(Shown::new()); let data = &raw const shown as *mut c_void; let mut bus = null_mut();
    unsafe {
        libc::prctl(libc::PR_SET_PDEATHSIG, libc::SIGTERM); let r = sd_bus_open_user(&mut bus); if r < 0 { eprintln!("argonix-mail-notify: no session bus: {}", std::io::Error::from_raw_os_error(-r)); std::process::exit(1); }
        for (member, f) in [(c"ActionInvoked", acted as Heard), (c"NotificationReplied", replied)] { sd_bus_match_signal(bus, null_mut(), NAME.as_ptr(), PATH.as_ptr(), NAME.as_ptr(), member.as_ptr(), f, data); }
    }
    let (mut have, mut piece) = (Vec::new(), [0u8; 8192]);
    loop {
        let mut r; while { r = unsafe { sd_bus_process(bus, null_mut()) }; r > 0 } {} if r < 0 { std::process::exit(1); }
        let mut p = [libc::pollfd { fd: 0, events: libc::POLLIN, revents: 0 }, libc::pollfd { fd: unsafe { sd_bus_get_fd(bus) }, events: unsafe { sd_bus_get_events(bus) } as i16, revents: 0 }];
        if unsafe { libc::poll(p.as_mut_ptr(), 2, -1) } < 0 { if std::io::Error::last_os_error().kind() == std::io::ErrorKind::Interrupted { continue; } std::process::exit(1); } if p[0].revents == 0 { continue; }
        // not through std's buffer, poll would not know what waits in there
        let n = unsafe { libc::read(0, piece.as_mut_ptr().cast(), piece.len()) }; if n <= 0 { return; } have.extend_from_slice(&piece[..n as usize]);
        while let Some(end) = have.iter().position(|b| *b == b'\n') { let line: Vec<u8> = have.drain(..=end).collect(); show(bus, &String::from_utf8_lossy(&line[..end]), &icons, &shown); } if have.len() > 65536 { have.clear(); }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test] fn a_stranger_writes_no_marks() { assert_eq!(escaped("<b>a & b</b>"), "&lt;b&gt;a &amp; b&lt;/b&gt;"); let long = escaped(&"ü<".repeat(5000)); assert!(long.len() < 2010 && (long.ends_with('ü') || long.ends_with("&lt;"))); }
    #[test] fn answers_are_one_line() { assert_eq!(answer("m7", "read", None), "m7\tread\n"); assert_eq!(answer("m7", "inline-reply", Some("a\r\nb")), "m7\tinline-reply\ta\\nb\n"); }
    #[test] fn actions_come_in_pairs() { for k in ["mail", "event", "invite", "open"] { assert_eq!(actions(k).len() % 2, 0); assert_eq!(actions(k)[0], c"default"); } }
}
