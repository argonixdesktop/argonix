// The way from Rust to AppKit: objects, words, sizes and time. Everything here belongs to the main thread
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
pub mod menu;
pub mod paint;
pub mod view;
pub mod window;
use objc2::{class, encode::{Encode, Encoding}, rc::{Retained, autoreleasepool}, runtime::AnyObject};
use std::{cell::{Cell, RefCell}, collections::HashMap, ffi::{CStr, c_char, c_void}, fmt::Display, rc::Rc};

pub type Id = Retained<AnyObject>;
unsafe extern "C" { fn argon_memory_rest(); }
/// never called. It makes the linker keep the library that must come first, see build.rs
#[used] static FIRST: unsafe extern "C" fn() = argon_memory_rest;
/// A message that answers something, and one that does not
#[macro_export] macro_rules! ask { ($($t:tt)*) => { unsafe { ::objc2::msg_send![$($t)*] } } }
#[macro_export] macro_rules! tell { ($($t:tt)*) => { { let _: () = unsafe { ::objc2::msg_send![$($t)*] }; } } }

#[repr(C)] #[derive(Clone, Copy, Debug, Default, PartialEq)] pub struct Point { pub x: f64, pub y: f64 }
#[repr(C)] #[derive(Clone, Copy, Debug, Default, PartialEq)] pub struct Size { pub w: f64, pub h: f64 }
#[repr(C)] #[derive(Clone, Copy, Debug, Default, PartialEq)] pub struct Rect { pub x: f64, pub y: f64, pub w: f64, pub h: f64 }
unsafe impl Encode for Point { const ENCODING: Encoding = Encoding::Struct("CGPoint", &[f64::ENCODING, f64::ENCODING]); }
unsafe impl Encode for Size { const ENCODING: Encoding = Encoding::Struct("CGSize", &[f64::ENCODING, f64::ENCODING]); }
unsafe impl Encode for Rect { const ENCODING: Encoding = Encoding::Struct("CGRect", &[Point::ENCODING, Size::ENCODING]); }
pub fn rect(x: f64, y: f64, w: f64, h: f64) -> Rect { Rect { x, y, w, h } }
pub fn point(x: f64, y: f64) -> Point { Point { x, y } }
impl Rect {
    pub fn right(self) -> f64 { self.x + self.w }
    pub fn bottom(self) -> f64 { self.y + self.h }
    pub fn mid_x(self) -> f64 { self.x + self.w / 2. }
    pub fn mid_y(self) -> f64 { self.y + self.h / 2. }
    pub fn inset(self, x: f64, y: f64) -> Rect { rect(self.x + x, self.y + y, self.w - 2. * x, self.h - 2. * y) }
    pub fn has(self, p: Point) -> bool { p.x >= self.x && p.x < self.right() && p.y >= self.y && p.y < self.bottom() }
    pub fn meets(self, o: Rect) -> bool { self.x < o.right() && o.x < self.right() && self.y < o.bottom() && o.y < self.bottom() }
}

// --- words

pub fn ns(s: &str) -> Id { let a = ask![class!(NSString), alloc]; let a: objc2::rc::Allocated<AnyObject> = a; ask![a, initWithBytes: s.as_ptr() as *const c_void, length: s.len(), encoding: 4usize] }
pub fn words(o: &AnyObject) -> String { let p: *const c_char = ask![o, UTF8String]; if p.is_null() { String::new() } else { unsafe { CStr::from_ptr(p) }.to_string_lossy().into_owned() } }
pub fn array(all: &[Id]) -> Id { let a: Id = ask![class!(NSMutableArray), array]; for o in all { tell![&a, addObject: &**o]; } a }
pub fn each(a: &AnyObject) -> Vec<Id> { let n: usize = ask![a, count]; (0..n).map(|i| ask![a, objectAtIndex: i]).collect() }
/// What the person reads, in their language
pub fn l(s: &'static str) -> &'static str {
    thread_local! { static ALL: RefCell<HashMap<&'static str, &'static str>> = RefCell::default(); }
    if let Some(t) = ALL.with_borrow(|a| a.get(s).copied()) { return t; }
    let b: Id = ask![class!(NSBundle), mainBundle]; let k = ns(s); let t: Option<Id> = ask![&b, localizedStringForKey: &*k, value: &*k, table: None::<&AnyObject>];
    let t: &'static str = t.map_or(s, |t| Box::leak(words(&t).into_boxed_str())); ALL.with_borrow_mut(|a| a.insert(s, t)); t
}
/// The same with things put into it: %d, %lld and %@ in their order
pub fn lf(s: &'static str, with: &[&dyn Display]) -> String { fill(l(s), with) }
fn fill(s: &str, with: &[&dyn Display]) -> String {
    let (mut out, mut rest, mut with) = (String::new(), s, with.iter());
    while let Some(i) = rest.find('%') {
        out += &rest[..i]; rest = &rest[i..];
        match ["%d", "%lld", "%@"].iter().find(|k| rest.starts_with(**k)) { Some(k) => { if let Some(w) = with.next() { out += &w.to_string(); } rest = &rest[k.len()..]; } None => { out.push('%'); rest = &rest[1..]; } }
    }
    out + rest
}

// --- things there is one of

pub fn app() -> Id { ask![class!(NSApplication), sharedApplication] }
pub fn setting(k: &str) -> bool { let d: Id = ask![class!(NSUserDefaults), standardUserDefaults]; ask![&d, boolForKey: &*ns(k)] }
pub fn open_url(u: &str) -> bool { let w: Id = ask![class!(NSWorkspace), sharedWorkspace]; let u: Option<Id> = ask![class!(NSURL), URLWithString: &*ns(u)]; u.is_some_and(|u| ask![&w, openURL: &*u]) }
pub fn open_file(p: &str) -> bool { let w: Id = ask![class!(NSWorkspace), sharedWorkspace]; ask![&w, openFile: &*ns(p)] }
pub fn copy_text(s: &str) { let b: Id = ask![class!(NSPasteboard), generalPasteboard]; let k = ns("NSStringPboardType"); let _: isize = ask![&b, declareTypes: &*array(&[k.clone()]), owner: None::<&AnyObject>]; let _: bool = ask![&b, setString: &*ns(s), forType: &*k]; }
pub fn play(effect: &str) { tell![class!(NSSound), argonPlayEffect: &*ns(effect)]; }
pub fn badge(s: Option<&str>) { let d: Option<Id> = ask![&app(), dockTile]; if let Some(d) = d { let s = s.map(ns); tell![&d, setBadgeLabel: s.as_deref()]; } }
/// A program of Argonix that has no window
pub fn program(name: &str) -> std::path::PathBuf { std::path::PathBuf::from(std::env::var_os("ARGON_ROOT").unwrap_or_else(|| "/usr/lib/argonix".into())).join("bin").join(name) }

// --- later, and from other threads

unsafe extern "C" {
    static _dispatch_main_q: c_void;
    fn dispatch_async_f(queue: *const c_void, with: *mut c_void, f: extern "C" fn(*mut c_void)); fn dispatch_after_f(when: u64, queue: *const c_void, with: *mut c_void, f: extern "C" fn(*mut c_void)); fn dispatch_time(from: u64, plus: i64) -> u64;
}
type Job = Box<dyn FnOnce()>;
extern "C" fn do_job(p: *mut c_void) { let job = unsafe { Box::from_raw(p as *mut Job) }; autoreleasepool(|_| job()); }
fn packed(j: Job) -> *mut c_void { Box::into_raw(Box::new(j)) as *mut c_void }
/// From any thread to the main one
pub fn on_main(f: impl FnOnce() + Send + 'static) { unsafe { dispatch_async_f(&raw const _dispatch_main_q, packed(Box::new(f)), do_job) } }
/// Something that happens later, unless this is dropped before
#[must_use] pub struct Timer(Rc<Cell<bool>>);
impl Drop for Timer { fn drop(&mut self) { self.0.set(false); } }
pub fn after(seconds: f64, f: impl FnOnce() + 'static) -> Timer {
    let on = Rc::new(Cell::new(true)); let k = on.clone(); let job: Job = Box::new(move || if k.replace(false) { f() });
    unsafe { dispatch_after_f(dispatch_time(0, (seconds * 1e9) as i64), &raw const _dispatch_main_q, packed(job), do_job) }; Timer(on)
}
/// As soon as what is happening now is over
pub fn soon(f: impl FnOnce() + 'static) { std::mem::forget(after(0., f)); }
pub fn now() -> f64 { std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0., |d| d.as_secs_f64()) }

#[cfg(test)]
mod tests {
    #[test] fn fills() { assert_eq!(super::fill("%d of %@, 100%", &[&3, &"x%d"]), "3 of x%d, 100%"); assert_eq!(super::fill("%lld unread", &[&7]), "7 unread"); }
    #[test] fn rects() { let r = super::rect(1., 2., 10., 10.); assert!(r.has(super::point(1., 2.)) && !r.has(super::point(11., 5.)) && r.inset(2., 3.) == super::rect(3., 5., 6., 4.) && r.meets(super::rect(10.9, 0., 5., 5.)) && !r.meets(super::rect(11., 0., 5., 5.))); }
}
