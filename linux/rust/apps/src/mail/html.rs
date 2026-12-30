// Shows what argonix-mailview draws. That program meets the stranger's HTML, this one only gets pictures of it
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use crate::{compose, model::mail};
use argonix_apps::{ask, kit::{Id, Point, Rect, Timer, after, copy_text, on_main, open_url, paint::*, program, rect, view::*}, tell, words::mailto};
use objc2::class;
use std::{cell::{Cell, RefCell}, ffi::{c_int, c_void}, io::{BufRead, BufReader, Read, Write}, os::{fd::{AsRawFd, FromRawFd, OwnedFd}, unix::process::CommandExt}, process::{Child, ChildStdin, Command, Stdio}, rc::Rc};

struct Viewer { program: Child, to: ChildStdin, memory: OwnedFd, seen: *mut c_void, size: usize }
impl Drop for Viewer { fn drop(&mut self) { if !self.seen.is_null() { unsafe { libc::munmap(self.seen, self.size); } } let _ = self.program.kill(); let _ = self.program.wait(); } }
#[derive(Clone, Copy)] struct Picture { offset: usize, w: usize, h: usize, stride: usize }
#[derive(Default)] pub struct Html { pub shown: Shown, viewer: RefCell<Option<Viewer>>, run: Cell<u64>, page: RefCell<Option<Rc<str>>>, dark: Cell<bool>, failed: Cell<bool>, scroll: Cell<f64>, zoom: Cell<Option<f64>>, picture: Cell<Option<Picture>>, over: RefCell<String>, ending: RefCell<Option<Timer>> }
enum Said { Line(String), Text(String), End }

impl Html {
    fn tell(&self, s: &str) { if let Some(v) = &mut *self.viewer.borrow_mut() { let _ = v.to.write_all(s.as_bytes()); } }
    fn start(&self) -> bool {
        if self.viewer.borrow().is_some() { return true; } let run = self.run.get() + 1; self.run.set(run);
        let made = (|| -> std::io::Result<(Viewer, std::process::ChildStdout)> {
            let f = unsafe { libc::memfd_create(c"mailview".as_ptr(), libc::MFD_CLOEXEC | libc::MFD_ALLOW_SEALING) }; if f < 0 { return Err(std::io::Error::last_os_error()); } let memory = unsafe { OwnedFd::from_raw_fd(f) };
            // never smaller again, or reading it could fail
            if unsafe { libc::fcntl(f, libc::F_ADD_SEALS, libc::F_SEAL_SHRINK) } != 0 { return Err(std::io::Error::last_os_error()); }
            let mut c = Command::new(program("argonix-mailview")); c.arg(f.to_string()).stdin(Stdio::piped()).stdout(Stdio::piped()); unsafe { c.pre_exec(move || if libc::fcntl(f, libc::F_SETFD, 0) == 0 { Ok(()) } else { Err(std::io::Error::last_os_error()) }); }
            let mut program = c.spawn()?; let (to, from) = (program.stdin.take(), program.stdout.take()); let (Some(to), Some(from)) = (to, from) else { return Err(std::io::ErrorKind::BrokenPipe.into()) }; Ok((Viewer { program, to, memory, seen: std::ptr::null_mut(), size: 0 }, from))
        })();
        let Ok((v, from)) = made else { return false }; self.viewer.replace(Some(v)); std::thread::spawn(move || hear(from, move |s| on_main(move || { let h = mail().html.clone(); if h.run.get() == run { h.said(s); } }))); true
    }
    fn stop(&self) { self.run.set(self.run.get() + 1); self.viewer.take(); self.picture.set(None); }
    fn send_size(&self) { let v = self.shown.get(); let b = v.bounds(); if b.w >= 1. && b.h >= 1. { self.tell(&format!("size {} {} {}\n", b.w as i64, b.h as i64, v.scale())); } }
    pub fn show(&self, html: &str, words: &str, images: bool, dark: bool) {
        self.ending.replace(None); self.page.replace(Some(words.into())); self.over.take(); self.dark.set(dark); self.scroll.set(0.); self.picture.set(None);
        // one program for every message costs a moment, so it stays. Only pictures of an earlier message must not be shown
        self.failed.set(!self.start()); self.send_size(); self.tell(&format!("zoom {}\n", self.zoom.get().unwrap_or(1.))); self.tell(&format!("load {} {} {}\n{html}", html.len(), images as i32, dark as i32)); self.shown.get().redraw();
    }
    /// Shows nothing, and is quick with the next message for a minute
    pub fn rest(&self) {
        if self.page.borrow().is_none() { return; }
        // the stranger's page does not stay open behind the notice
        self.show("", "", false, self.dark.get()); self.page.replace(None); self.ending.replace(Some(after(60., || { let h = mail().html.clone(); h.stop(); h.failed.set(false); h.shown.get().redraw(); })));
    }
    /// 0 is back to normal
    pub fn zoom(&self, by: f64) { let z = if by == 0. { 1. } else { (self.zoom.get().unwrap_or(1.) * by).clamp(0.5, 3.) }; self.zoom.set(Some(z)); self.tell(&format!("zoom {z}\n")); }
    fn said(&self, s: Said) {
        let s = match s { Said::Text(t) => return copy_text(&t), Said::Line(s) => s, Said::End => { self.failed.set(self.page.borrow().is_some()); self.stop(); return self.shown.get().redraw(); } };
        let (what, rest) = s.split_once(' ').unwrap_or((&s, ""));
        match what {
            "frame" => { let n: Vec<usize> = rest.split(' ').filter_map(|n| n.parse().ok()).collect(); if let [offset, w, h, stride] = n[..] && self.take(Picture { offset, w, h, stride }) { self.shown.get().redraw(); } }
            "link" => { let k = rest.split(':').next().unwrap_or("").to_lowercase(); if k == "mailto" { compose::open(mailto(rest)); } else if k == "http" || k == "https" { open_url(rest); } }
            "hover" => { self.over.replace(rest.into()); let c: Id = if rest.is_empty() { ask![class!(NSCursor), arrowCursor] } else { ask![class!(NSCursor), pointingHandCursor] }; tell![&c, set]; self.shown.get().redraw(); } _ => {}
        }
    }
    fn take(&self, p: Picture) -> bool {
        let mut v = self.viewer.borrow_mut(); let Some(v) = &mut *v else { return false }; let mut s: libc::stat = unsafe { std::mem::zeroed() }; if unsafe { libc::fstat(v.memory.as_raw_fd(), &mut s) } != 0 { return false; } let size = s.st_size as usize;
        if p.w < 1 || p.h < 1 || p.w > 32000 || p.h > 32000 || p.stride < p.w * 4 || p.stride > 200000 || p.offset > size || p.stride * p.h > size - p.offset { return false; }
        if size > v.size {
            if !v.seen.is_null() { unsafe { libc::munmap(v.seen, v.size); } } (v.seen, v.size) = (std::ptr::null_mut(), 0); self.picture.set(None);
            let m = unsafe { libc::mmap(std::ptr::null_mut(), size, libc::PROT_READ, libc::MAP_SHARED, v.memory.as_raw_fd(), 0) }; if m == libc::MAP_FAILED { return false; } (v.seen, v.size) = (m, size);
        }
        self.picture.set(Some(p)); true
    }
    fn scroll(&self, by: Point, at: Point) { if self.failed.get() { self.scroll.set((self.scroll.get() - by.y).max(0.)); self.shown.get().redraw(); } else { self.tell(&format!("scroll {} {} {} {}\n", at.x, at.y, by.x, by.y)); } }
    fn by_page(&self, by: f64) { let b = self.shown.get().bounds(); self.scroll(Point { x: 0., y: by }, Point { x: b.mid_x(), y: b.mid_y() }); }
    pub fn page(&self, down: bool) { let h = self.shown.get().bounds().h - 40.; self.by_page(if down { -h } else { h }); }
}
/// Lines, and text of a length that a line announced
fn hear(from: impl Read, say: impl Fn(Said)) {
    let mut r = BufReader::new(from); let mut b = vec![];
    // no line of it is long, whoever wrote the page
    while { b.clear(); matches!(r.by_ref().take(1 << 16).read_until(b'\n', &mut b), Ok(n) if n > 0) } {
        if b.pop() != Some(b'\n') { break; } let s = String::from_utf8_lossy(&b).into_owned();
        if let Some(n) = s.strip_prefix("text ") { let Some(n) = n.parse::<usize>().ok().filter(|n| *n < 64 << 20) else { break }; let mut t = vec![0; n]; if r.read_exact(&mut t).is_err() { break; } if let Ok(t) = String::from_utf8(t) { say(Said::Text(t)); } } else { say(Said::Line(s)); }
    }
    say(Said::End);
}
#[repr(C)] struct Context([u8; 0]);
unsafe impl objc2::RefEncode for Context { const ENCODING_REF: objc2::Encoding = objc2::Encoding::Pointer(&objc2::Encoding::Struct("CGContext", &[])); }
unsafe extern "C" {
    fn CGColorSpaceCreateDeviceRGB() -> *mut c_void; fn CGColorSpaceRelease(s: *mut c_void); fn CGDataProviderCreateWithData(i: *mut c_void, d: *const c_void, n: usize, f: *const c_void) -> *mut c_void; fn CGDataProviderRelease(p: *mut c_void);
    fn CGImageCreate(w: usize, h: usize, bits: usize, pixel: usize, row: usize, space: *mut c_void, info: u32, data: *mut c_void, decode: *const f64, smooth: bool, intent: c_int) -> *mut c_void; fn CGImageRelease(i: *mut c_void);
    fn CGContextSaveGState(c: *mut c_void); fn CGContextRestoreGState(c: *mut c_void); fn CGContextTranslateCTM(c: *mut c_void, x: f64, y: f64); fn CGContextScaleCTM(c: *mut c_void, x: f64, y: f64); fn CGContextSetInterpolationQuality(c: *mut c_void, q: c_int); fn CGContextDrawImage(c: *mut c_void, r: Rect, i: *mut c_void);
}
impl Pane for Html {
    fn opaque(&self) -> bool { true }
    fn focusable(&self) -> bool { true }
    fn resized(&self, _v: &PaneView) { self.send_size(); }
    fn draw(&self, v: &PaneView, _d: Rect) {
        let b = v.bounds(); fill(b, if self.page.borrow().is_some() && !self.dark.get() { WHITE } else { paper() });
        if self.failed.get() { put_lines(self.page.borrow().as_deref().unwrap_or(""), rect(20., 16. - self.scroll.get(), b.w - 40., 200000.), plain(13., if self.dark.get() { ink() } else { fixed(0x1d1d1f) }), true); return; }
        let (Some(p), Some(seen)) = (self.picture.get(), self.viewer.borrow().as_ref().map(|v| v.seen)) else { return }; if seen.is_null() { return; } let s = v.scale(); let g: Id = ask![class!(NSGraphicsContext), currentContext];
        unsafe {
            let c: *mut Context = ask![&g, graphicsPort]; let c = c as *mut c_void; let space = CGColorSpaceCreateDeviceRGB(); let data = CGDataProviderCreateWithData(std::ptr::null_mut(), seen.byte_add(p.offset), p.stride * p.h, std::ptr::null()); let i = CGImageCreate(p.w, p.h, 8, 32, p.stride, space, 6 | (2 << 12), data, std::ptr::null(), false, 0);
            CGContextSaveGState(c); CGContextTranslateCTM(c, 0., p.h as f64 / s); CGContextScaleCTM(c, 1., -1.); CGContextSetInterpolationQuality(c, 1); CGContextDrawImage(c, rect(0., 0., p.w as f64 / s, p.h as f64 / s), i); CGContextRestoreGState(c); CGImageRelease(i); CGDataProviderRelease(data); CGColorSpaceRelease(space);
        }
        // where a link really goes
        let o = self.over.borrow(); if !o.is_empty() { let a = plain(11., WHITE); let t = a.fitted(&o, b.w - 40.); fill_rounded(rect(8., b.h - 30., a.width(&t) + 16., 22.), 6., Colour::Rgb(0x262626, 0.92)); a.draw(&t, 16., b.h - 26.); }
    }
    fn moved(&self, v: &PaneView, e: Event) { if v.bounds().has(e.at) { self.tell(&format!("move {} {}\n", e.at.x, e.at.y)); } else if !self.over.borrow().is_empty() { self.left(v); } }
    fn left(&self, _v: &PaneView) { self.tell("leave\n"); if !self.over.borrow().is_empty() { self.said(Said::Line("hover".into())); } }
    fn down(&self, v: &PaneView, e: Event) { v.focus(v.object()); self.tell(&format!("down {} {} {}\n", e.at.x, e.at.y, e.clicks)); }
    fn dragged(&self, _v: &PaneView, e: Event) { self.tell(&format!("move {} {}\n", e.at.x, e.at.y)); }
    fn up(&self, _v: &PaneView, e: Event) { self.tell(&format!("up {} {}\n", e.at.x, e.at.y)); }
    fn wheel(&self, _v: &PaneView, e: Event) -> bool { self.scroll(e.by, e.at); true }
    fn key(&self, _v: &PaneView, e: Event) -> bool { match e.key { ' ' => self.page(!e.with(SHIFT)), PAGE_DOWN => self.page(true), PAGE_UP => self.page(false), HOME => self.by_page(1e6), END => self.by_page(-1e6), DELETE | '\u{7f}' | '\u{8}' => mail().act("trash"), _ => return false } true }
    fn can(&self, what: &str) -> bool { what == "copy:" || what == "selectAll:" }
    fn act(&self, _v: &PaneView, what: &str) { self.tell(if what == "copy:" { "copy\n" } else { "all\n" }); }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test] fn hears() {
        let got = RefCell::new(vec![]); hear("frame 0 1 2 8\ntext 5\na\nb chover\nlink x\nhalf".as_bytes(), |s| got.borrow_mut().push(match s { Said::Line(s) => s, Said::Text(t) => format!("[{t}]"), Said::End => "end".into() }));
        assert_eq!(got.borrow().join("|"), "frame 0 1 2 8|[a\nb c]|hover|link x|end");
    }
}
