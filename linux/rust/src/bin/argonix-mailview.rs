// argonix-mailview - draws one HTML message for Mail, in a process of its own
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// A message is written by a stranger. It is shown without scripts, forms, frames or plug-ins, and until the person
// asks for its pictures nothing in it reaches the network: the policy forbids it, and the session has a proxy
// that does not exist.
//
// usage: argonix-mailview FD     FD is a memory file for the pictures, shared with Mail
// Mail writes lines:   size W H SCALE | load BYTES IMAGES DARK, then the HTML | move X Y | leave
//                      down X Y COUNT | up X Y | scroll X Y DX DY | copy | all | zoom FACTOR
// and reads lines:     frame OFFSET W H STRIDE | link URI | hover URI | text BYTES, then the text | loaded | gone
use std::{cell::{Cell, RefCell}, ffi::{CStr, CString, c_char, c_int, c_uint, c_ulong, c_void}, io::{BufRead, Write}, process::exit, ptr::{null, null_mut}};

type Obj = *mut c_void;
#[repr(C)] struct Colour { red: f64, green: f64, blue: f64, alpha: f64 }
#[repr(C)] struct GError { domain: u32, code: c_int, message: *const c_char }
type Job = unsafe extern "C" fn(Obj) -> c_int;
#[link(name = "glib-2.0")] unsafe extern "C" { fn g_main_loop_new(c: Obj, running: c_int) -> Obj; fn g_main_loop_run(l: Obj); fn g_timeout_add(ms: c_uint, f: Job, d: Obj) -> c_uint; fn g_idle_add_full(priority: c_int, f: Job, d: Obj, free: Obj) -> c_uint; fn g_bytes_get_data(b: Obj, n: *mut usize) -> *const u8; fn g_get_monotonic_time() -> i64; }
#[link(name = "gobject-2.0")] unsafe extern "C" {
    fn g_object_new(t: usize, first: *const c_char, ...) -> Obj; fn g_object_ref_sink(o: Obj) -> Obj; fn g_object_unref(o: Obj); fn g_type_check_instance_is_a(o: Obj, t: usize) -> c_int;
    fn g_signal_connect_data(o: Obj, name: *const c_char, f: *const c_void, data: Obj, free: Obj, flags: c_int) -> c_ulong; fn g_signal_handlers_disconnect_matched(o: Obj, mask: c_int, id: c_uint, detail: u32, closure: Obj, f: Obj, data: Obj) -> c_uint;
}
#[link(name = "WPEWebKit-2.0")] unsafe extern "C" {
    fn wpe_display_headless_new() -> Obj; fn wpe_display_connect(d: Obj, e: *mut *mut GError) -> c_int; fn wpe_display_get_clipboard(d: Obj) -> Obj; fn wpe_clipboard_get_content(c: Obj) -> Obj; fn wpe_clipboard_content_get_text(c: Obj) -> *const c_char;
    fn wpe_buffer_get_width(b: Obj) -> c_int; fn wpe_buffer_get_height(b: Obj) -> c_int; fn wpe_buffer_import_to_pixels(b: Obj, e: *mut *mut GError) -> Obj; fn wpe_buffer_shm_get_type() -> usize; fn wpe_buffer_shm_get_stride(b: Obj) -> c_uint;
    fn wpe_view_get_toplevel(v: Obj) -> Obj; fn wpe_toplevel_scale_changed(t: Obj, s: f64); fn wpe_toplevel_resize(t: Obj, w: c_int, h: c_int) -> c_int; fn wpe_view_resized(v: Obj, w: c_int, h: c_int); fn wpe_view_set_visible(v: Obj, on: c_int); fn wpe_view_map(v: Obj); fn wpe_view_focus_in(v: Obj); fn wpe_view_event(v: Obj, e: Obj); fn wpe_event_unref(e: Obj);
    fn wpe_event_pointer_button_new(kind: c_int, v: Obj, source: c_int, time: u32, held: c_int, button: c_uint, x: f64, y: f64, count: c_uint) -> Obj; fn wpe_event_pointer_move_new(kind: c_int, v: Obj, source: c_int, time: u32, held: c_int, x: f64, y: f64, dx: f64, dy: f64) -> Obj;
    fn wpe_event_scroll_new(v: Obj, source: c_int, time: u32, held: c_int, dx: f64, dy: f64, precise: c_int, stop: c_int, x: f64, y: f64) -> Obj;
    fn webkit_web_view_get_type() -> usize; fn webkit_web_view_get_wpe_view(v: Obj) -> Obj; fn webkit_web_view_load_html(v: Obj, html: *const c_char, base: *const c_char); fn webkit_web_view_set_background_color(v: Obj, c: *const Colour); fn webkit_web_view_set_zoom_level(v: Obj, z: f64); fn webkit_web_view_execute_editing_command(v: Obj, what: *const c_char);
    fn webkit_settings_new_with_settings(first: *const c_char, ...) -> Obj; fn webkit_network_session_new_ephemeral() -> Obj; fn webkit_network_session_set_proxy_settings(s: Obj, mode: c_int, p: Obj); fn webkit_network_proxy_settings_new(uri: *const c_char, ignore: *const *const c_char) -> Obj; fn webkit_network_proxy_settings_free(p: Obj);
    fn webkit_navigation_policy_decision_get_navigation_action(d: Obj) -> Obj; fn webkit_navigation_action_get_navigation_type(a: Obj) -> c_int; fn webkit_navigation_action_get_request(a: Obj) -> Obj; fn webkit_uri_request_get_uri(r: Obj) -> *const c_char; fn webkit_policy_decision_use(d: Obj); fn webkit_policy_decision_ignore(d: Obj);
    fn webkit_hit_test_result_context_is_link(h: Obj) -> c_int; fn webkit_hit_test_result_get_link_uri(h: Obj) -> *const c_char;
}
/// what a message may be made of. The second is for one whose pictures were asked for
const POLICY: [&CStr; 2] = [c"default-src 'none'; style-src 'unsafe-inline'; font-src data:; img-src data:; form-action 'none'; frame-src 'none'; base-uri 'none'", c"default-src 'none'; style-src 'unsafe-inline'; font-src data:; img-src data: https: http:; form-action 'none'; frame-src 'none'; base-uri 'none'"];
const LARGEST: usize = 64 << 20;
// WPEEventType, WPEInputSource and WPEModifiers
const DOWN: c_int = 1; const UP: c_int = 2; const MOVE: c_int = 3; const LEAVE: c_int = 5; const MOUSE: c_int = 0; const TOUCHPAD: c_int = 4; const BUTTON: c_int = 256;

struct Shared { at: *mut u8, half: usize, second: bool }
struct Viewer { display: Obj, memory: c_int, view: Cell<Obj>, images: Cell<bool>, size: Cell<(c_int, c_int, f64)>, zoom: Cell<f64>, last: Cell<(f64, f64)>, held: Cell<bool>, first: Cell<bool>, shared: RefCell<Shared> }
thread_local! { static ONE: std::cell::OnceCell<Viewer> = const { std::cell::OnceCell::new() }; }
/// the signals of a view that is given up are taken off by this
const MARK: Obj = 1 as Obj;

fn say(s: &[u8]) { let mut o = std::io::stdout().lock(); if o.write_all(s).and_then(|_| o.flush()).is_err() { exit(0); } }
/// a line of its own, whatever the page put into it
fn one_line(what: &str, uri: &[u8]) -> Vec<u8> { let mut l = format!("{what} ").into_bytes(); if uri.len() <= 8000 { l.extend(uri.iter().map(|c| if *c < 0x20 || *c == 0x7f { b' ' } else { *c })); } l.push(b'\n'); l }
fn say_uri(what: &str, uri: *const c_char) { say(&one_line(what, if uri.is_null() { b"" } else { unsafe { CStr::from_ptr(uri) }.to_bytes() })); }
fn one(f: impl FnOnce(&Viewer)) { ONE.with(|o| if let Some(v) = o.get() { f(v); }); }

/// a finished picture goes into the half of the memory Mail is not reading
unsafe extern "C" fn rendered(_v: Obj, buffer: Obj, _d: Obj) { one(|o| unsafe {
    let (w, h) = (wpe_buffer_get_width(buffer), wpe_buffer_get_height(buffer)); let pixels = wpe_buffer_import_to_pixels(buffer, null_mut()); if pixels.is_null() || w < 1 || h < 1 { return; } let (w, h) = (w as usize, h as usize);
    let (mut size, stride) = (0, w * 4); let bytes = g_bytes_get_data(pixels, &mut size); let from = if g_type_check_instance_is_a(buffer, wpe_buffer_shm_get_type()) != 0 { wpe_buffer_shm_get_stride(buffer) as usize } else { size / h };
    if bytes.is_null() || from < stride || size < from * (h - 1) + stride { return; }
    // a view that has just begun hands over a picture with nothing on it. The paper has a colour of its own, so nothing in a real one is clear
    if [0, h / 2, h - 1].iter().all(|y| *bytes.add(y * from + w / 2 * 4 + 3) == 0) { return; }
    let mut s = o.shared.borrow_mut();
    if stride * h > s.half {
        if !s.at.is_null() { libc::munmap(s.at.cast(), s.half * 2); } s.half = (stride * h).next_multiple_of(1 << 20); if libc::ftruncate(o.memory, (s.half * 2) as i64) != 0 { exit(1); }
        let m = libc::mmap(null_mut(), s.half * 2, libc::PROT_READ | libc::PROT_WRITE, libc::MAP_SHARED, o.memory, 0); if m == libc::MAP_FAILED { exit(1); } s.at = m.cast();
    }
    s.second = !s.second; let start = if s.second { s.half } else { 0 }; for y in 0..h { std::ptr::copy_nonoverlapping(bytes.add(y * from), s.at.add(start + y * stride), stride); } say(format!("frame {start} {w} {h} {stride}\n").as_bytes());
}) }
unsafe extern "C" fn decide(_v: Obj, decision: Obj, kind: c_int, _d: Obj) -> c_int {
    // an answer of a server, which the policy of the page has judged already
    if kind == 2 { return 0; } let mut mine = false; one(|o| mine = kind == 0 && o.first.replace(false));
    unsafe {
        if mine { webkit_policy_decision_use(decision); return 1; }
        // the message itself never goes anywhere, a link that was clicked is Mail's to open
        let a = webkit_navigation_policy_decision_get_navigation_action(decision); if webkit_navigation_action_get_navigation_type(a) == 0 { say_uri("link", webkit_uri_request_get_uri(webkit_navigation_action_get_request(a))); } webkit_policy_decision_ignore(decision);
    }
    1
}
unsafe extern "C" fn hovered(_v: Obj, hit: Obj, _m: c_uint, _d: Obj) { unsafe { say_uri("hover", if webkit_hit_test_result_context_is_link(hit) != 0 { webkit_hit_test_result_get_link_uri(hit) } else { null() }); } }
unsafe extern "C" fn loaded(_v: Obj, event: c_int, _d: Obj) { if event == 3 { say(b"loaded\n"); } }
unsafe extern "C" fn refuse(_v: Obj, _what: Obj, _d: Obj) -> c_int { 1 }
unsafe extern "C" fn ended(_v: Obj, _why: c_int, _d: Obj) { say(b"gone\n"); exit(2); }
unsafe extern "C" fn copied(_d: Obj) -> c_int {
    one(|o| unsafe { let c = wpe_clipboard_get_content(wpe_display_get_clipboard(o.display)); let t = if c.is_null() { null() } else { wpe_clipboard_content_get_text(c) }; if t.is_null() { return; } let t = CStr::from_ptr(t).to_bytes(); if !t.is_empty() { let mut l = format!("text {}\n", t.len()).into_bytes(); l.extend(t); say(&l); } }); 0
}

impl Viewer {
    fn resize(&self) { let (w, h, s) = self.size.get(); unsafe { let v = webkit_web_view_get_wpe_view(self.view.get()); let top = wpe_view_get_toplevel(v); if !top.is_null() { wpe_toplevel_scale_changed(top, s); if wpe_toplevel_resize(top, w, h) != 0 { return; } } wpe_view_resized(v, w, h); } }
    fn make(&self, images: bool) {
        unsafe {
            let session = webkit_network_session_new_ephemeral(); let (no, end) = (0 as c_int, null::<c_char>());
            let settings = webkit_settings_new_with_settings(c"enable-javascript".as_ptr(), no, c"enable-javascript-markup".as_ptr(), no, c"enable-media".as_ptr(), no, c"enable-webgl".as_ptr(), no, c"enable-html5-local-storage".as_ptr(), no, c"enable-page-cache".as_ptr(), no,
                c"default-font-family".as_ptr(), c"Inter".as_ptr(), c"sans-serif-font-family".as_ptr(), c"Inter".as_ptr(), c"default-font-size".as_ptr(), 14 as c_uint, end);
            // a port nothing listens on: even what the policy might miss gets no further than this computer
            if !images { let nowhere = webkit_network_proxy_settings_new(c"http://127.0.0.1:9".as_ptr(), null()); webkit_network_session_set_proxy_settings(session, 2, nowhere); webkit_network_proxy_settings_free(nowhere); }
            let old = self.view.get(); if !old.is_null() { for o in [old, webkit_web_view_get_wpe_view(old)] { g_signal_handlers_disconnect_matched(o, 16, 0, 0, null_mut(), null_mut(), MARK); } g_object_unref(old); }
            let view = g_object_new(webkit_web_view_get_type(), c"display".as_ptr(), self.display, c"network-session".as_ptr(), session, c"settings".as_ptr(), settings, c"default-content-security-policy".as_ptr(), POLICY[images as usize].as_ptr(), end);
            g_object_ref_sink(view); g_object_unref(session); g_object_unref(settings); self.view.set(view); self.images.set(images); webkit_web_view_set_background_color(view, &Colour { red: 1., green: 1., blue: 1., alpha: 1. }); webkit_web_view_set_zoom_level(view, self.zoom.get());
            let on = |o: Obj, name: &CStr, f: *const c_void| { g_signal_connect_data(o, name.as_ptr(), f, MARK, null_mut(), 0); };
            on(view, c"decide-policy", decide as *const c_void); on(view, c"mouse-target-changed", hovered as *const c_void); on(view, c"load-changed", loaded as *const c_void); on(view, c"web-process-terminated", ended as *const c_void); on(view, c"permission-request", refuse as *const c_void); on(view, c"script-dialog", refuse as *const c_void);
            let v = webkit_web_view_get_wpe_view(view); on(v, c"buffer-rendered", rendered as *const c_void); self.resize(); wpe_view_set_visible(v, 1); wpe_view_map(v); wpe_view_focus_in(v);
        }
    }
    fn pointer(&self, kind: c_int, x: f64, y: f64, count: c_uint) {
        if self.view.get().is_null() { return; } let held = if self.held.get() { BUTTON } else { 0 }; let (lx, ly) = self.last.replace((x, y));
        unsafe { let v = webkit_web_view_get_wpe_view(self.view.get()); let e = if kind == DOWN || kind == UP { wpe_event_pointer_button_new(kind, v, MOUSE, time(), held, 1, x, y, count) } else { wpe_event_pointer_move_new(kind, v, MOUSE, time(), held, x, y, x - lx, y - ly) }; wpe_view_event(v, e); wpe_event_unref(e); }
    }
    fn command(&self, c: Command) {
        let view = self.view.get(); let there = !view.is_null();
        match c {
            Command::Size(w, h, s) => { self.size.set((w, h, s)); if there { self.resize(); } }
            Command::Load(html, images) => { if !there || self.images.get() != images { self.make(images); } self.first.set(true); unsafe { webkit_web_view_load_html(self.view.get(), html.as_ptr(), null()); } }
            Command::Move(x, y) => self.pointer(MOVE, x, y, 0), Command::Leave => { let (x, y) = self.last.get(); self.pointer(LEAVE, x, y, 0); }
            Command::Down(x, y, n) => { self.pointer(MOVE, x, y, 0); self.held.set(true); self.pointer(DOWN, x, y, n); } Command::Up(x, y) => { self.held.set(false); self.pointer(UP, x, y, 0); }
            Command::Zoom(z) => { self.zoom.set(z); if there { unsafe { webkit_web_view_set_zoom_level(view, z); } } } _ if !there => {}
            Command::Scroll(x, y, dx, dy) => unsafe { let v = webkit_web_view_get_wpe_view(view); let e = wpe_event_scroll_new(v, TOUCHPAD, time(), 0, dx, dy, 1, 0, x, y); wpe_view_event(v, e); wpe_event_unref(e); },
            Command::All => unsafe { webkit_web_view_execute_editing_command(view, c"SelectAll".as_ptr()) },
            // the web process hands the text over in its own time
            Command::Copy => unsafe { webkit_web_view_execute_editing_command(view, c"Copy".as_ptr()); g_timeout_add(120, copied, null_mut()); },
        }
    }
}
fn time() -> u32 { (unsafe { g_get_monotonic_time() } / 1000) as u32 }

#[derive(Debug, PartialEq)] enum Command { Size(c_int, c_int, f64), Load(CString, bool), Move(f64, f64), Leave, Down(f64, f64, c_uint), Up(f64, f64), Scroll(f64, f64, f64, f64), Zoom(f64), Copy, All }
/// None at the end, and Some(None) for a line that says nothing
fn read(from: &mut impl BufRead) -> Option<Option<Command>> {
    let mut l = String::new(); if from.read_line(&mut l).ok()? == 0 { return None; } let mut w = l.split_whitespace(); let what = w.next().unwrap_or(""); let n: Vec<f64> = w.map_while(|x| x.parse().ok().filter(|x: &f64| x.is_finite())).collect();
    Some(Some(match (what, &n[..]) {
        ("size", &[w, h, s, ..]) => Command::Size(w.clamp(1., 8000.) as c_int, h.clamp(1., 8000.) as c_int, s.clamp(1., 4.)),
        ("load", &[size, images, _dark, ..]) if size >= 0. && size <= LARGEST as f64 => { let mut b = vec![0; size as usize]; from.read_exact(&mut b).ok()?; if let Some(e) = b.iter().position(|c| *c == 0) { b.truncate(e); } Command::Load(CString::new(b).ok()?, images != 0.) }
        ("move", &[x, y, ..]) => Command::Move(x, y), ("leave", _) => Command::Leave, ("down", &[x, y, n, ..]) => Command::Down(x, y, n as c_uint), ("up", &[x, y, ..]) => Command::Up(x, y), ("scroll", &[x, y, dx, dy, ..]) => Command::Scroll(x, y, dx, dy), ("zoom", &[z, ..]) => Command::Zoom(z.clamp(0.5, 3.)), ("copy", _) => Command::Copy, ("all", _) => Command::All, _ => return Some(None),
    }))
}
unsafe extern "C" fn arrived(d: Obj) -> c_int { let c = unsafe { Box::from_raw(d as *mut Command) }; one(|o| o.command(*c)); 0 }

fn main() {
    let Some(memory) = std::env::args().nth(1).and_then(|a| a.parse::<c_int>().ok()).filter(|f| *f >= 3 && std::env::args().len() == 2) else { eprintln!("usage: argonix-mailview FD"); exit(1) };
    unsafe {
        libc::prctl(libc::PR_SET_PDEATHSIG, libc::SIGTERM);
        // drawn by the processor: the pictures have to come to Mail anyway, and a stranger's message stays away from the
        // graphics driver
        std::env::set_var("LIBGL_ALWAYS_SOFTWARE", "1"); let main_loop = g_main_loop_new(null_mut(), 0); let display = wpe_display_headless_new(); let mut e = null_mut();
        if wpe_display_connect(display, &mut e) == 0 { eprintln!("argonix-mailview: {}", if e.is_null() { "no display".into() } else { CStr::from_ptr((*e).message).to_string_lossy() }); exit(1); }
        ONE.with(|o| { let _ = o.set(Viewer { display, memory, view: Cell::new(null_mut()), images: Cell::new(false), size: Cell::new((600, 400, 1.)), zoom: Cell::new(1.), last: Cell::new((0., 0.)), held: Cell::new(false), first: Cell::new(false), shared: RefCell::new(Shared { at: null_mut(), half: 0, second: false }) }); });
        // Mail is gone when nothing more comes. What was read waits its turn in the main loop
        std::thread::spawn(|| { let mut i = std::io::stdin().lock(); while let Some(c) = read(&mut i) { if let Some(c) = c { g_idle_add_full(0, arrived, Box::into_raw(Box::new(c)) as Obj, null_mut()); } } libc::_exit(0); });
        g_main_loop_run(main_loop);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test] fn reads() {
        let mut i = &b"size 640 99999 9\nload 5 1 0\n<b>\n!zoom 7\nnothing here\nmove 1 nan\ndown 1.5 2 2\nload 99 0 0\nshort"[..]; let mut got = vec![]; while let Some(c) = read(&mut i) { got.push(c); }
        assert_eq!(got, [Some(Command::Size(640, 8000, 4.)), Some(Command::Load(c"<b>\n!".into(), true)), Some(Command::Zoom(3.)), None, None, Some(Command::Down(1.5, 2., 2))]);
    }
    #[test] fn a_page_writes_no_lines() { assert_eq!(one_line("link", b"https://a\nframe 0 1 1 4"), b"link https://a frame 0 1 1 4\n"); assert_eq!(one_line("hover", &[b'a'; 9000]), b"hover \n"); }
}
