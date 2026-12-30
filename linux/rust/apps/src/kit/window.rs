// Windows, the question that hangs from the top of one, and the program itself
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{Id, Rect, Size, app, l, lf, menu::Menu, ns, paint::*, rect, view::{COMMAND, Event, Pane, PaneView, SHIFT, Shown, BAND}};
use crate::{ask, tell};
use objc2::{DefinedClass, MainThreadMarker, MainThreadOnly, class, define_class, msg_send, rc::{Allocated, Retained, autoreleasepool}, runtime::{AnyObject, NSObject}, sel};
use std::{cell::{Cell, RefCell}, rc::Rc};

/// titled, with what is drawn going up under the title bar. The pane is told what happens to it
pub struct Window(pub Id);
impl Window {
    pub fn new(title: &str, size: Size, least: Size, offset: f64, resizable: bool, content: &PaneView) -> Window {
        let screen: Option<Id> = ask![class!(NSScreen), mainScreen]; let s: Rect = screen.map_or(rect(0., 0., 1280., 800.), |s| ask![&s, visibleFrame]); let (w, h) = (size.w.min(s.w - 32.), size.h.min(s.h - 80.));
        let r = rect((s.mid_x() - w / 2. + offset).floor(), (s.mid_y() - h / 2. + 40. - offset).floor(), w, h); let a: Allocated<AnyObject> = ask![class!(NSWindow), alloc];
        // titled, closable, miniaturizable, the content under all of it
        let o: Id = ask![a, initWithContentRect: r, styleMask: 1usize | 2 | 4 | (1 << 15) | if resizable { 8 } else { 0 }, backing: 2usize, defer: false];
        tell![&o, setTitlebarAppearsTransparent: true]; tell![&o, setTitleVisibility: 1isize]; tell![&o, setToolbarStyle: 3isize]; tell![&o, _pdSetTitlebarBandHeight: BAND]; tell![&o, setMinSize: least]; tell![&o, setReleasedWhenClosed: false];
        tell![&o, setTitle: &*ns(title)]; tell![&o, setAcceptsMouseMovedEvents: true]; tell![&o, setContentView: content.object()]; tell![&o, setDelegate: content.object()]; Window(o)
    }
    pub fn front(&self) { if ask![&self.0, isMiniaturized] { tell![&self.0, deminiaturize: None::<&AnyObject>]; } tell![&self.0, makeKeyAndOrderFront: None::<&AnyObject>]; }
    pub fn close(&self) { tell![&self.0, close]; }
    pub fn let_go(&self) { tell![&self.0, setDelegate: None::<&AnyObject>]; }
}

// --- a question

#[derive(Clone, Copy, PartialEq)] pub enum Kind { Plain, Go, Danger }
unsafe extern "C" { fn PDThemeHasPart(n: *const AnyObject) -> u8; fn PDThemeMetric(n: *const AnyObject) -> f64; fn PDThemeDrawPart(n: *const AnyObject, state: *const AnyObject, r: Rect, flipped: u8, dark: u8) -> u8; }
struct Sheet { shown: Shown, title: String, message: String, buttons: Vec<(&'static str, Kind)>, focus: Cell<usize>, done: RefCell<Option<Box<dyn FnOnce(usize)>>> }
const HANGS: f64 = 44.;
/// The last button is the one the return key presses, Escape is "Cancel" or the only one there is
pub fn question(on: &PaneView, title: &str, message: &str, buttons: &[(&'static str, Kind)], done: impl FnOnce(usize) + 'static) {
    // one that is still open comes first
    if on.has_sheet() { return; }
    let s = Rc::new(Sheet { shown: Shown::default(), title: title.into(), message: message.into(), buttons: buttons.to_vec(), focus: Cell::new(buttons.len() - 1), done: RefCell::new(Some(Box::new(done))) });
    let v = PaneView::new(on.bounds(), s.clone()); s.shown.set(&v); tell![&v, setAutoresizingMask: 2usize | 16]; on.add(v.object()); v.focus(v.object());
}
impl Sheet {
    fn panel(&self, b: Rect) -> Rect { let w = (b.w - 24.).min(440.); let h = put_lines(&self.message, rect(0., 0., w - 102., 1000.), plain(12., WHITE), false); rect((b.mid_x() - w / 2.).floor(), HANGS, w, 132. + (h - 16.).max(0.)) }
    fn finish(&self, i: usize) {
        let v = self.shown.get(); let w = v.window(); tell![&v, removeFromSuperview]; if let Some(w) = w { let c: Option<Id> = ask![&w, contentView]; let _: bool = ask![&w, makeFirstResponder: c.as_deref()]; }
        let done = self.done.borrow_mut().take(); if let Some(f) = done { f(i); } super::soon(move || v.let_go());
    }
    fn step() -> bool { ask![&app(), isFullKeyboardAccessEnabled] }
}
impl Pane for Sheet {
    fn focusable(&self) -> bool { true }
    fn is_sheet(&self) -> bool { true }
    fn draw(&self, v: &PaneView, _d: Rect) {
        let b = v.bounds(); let p = self.panel(b); let part = ns("pushButton"); let themed = unsafe { PDThemeHasPart(&*part) } != 0; let y = p.y + 20.; let g = class!(NSGraphicsContext);
        fill(rect(0., HANGS, b.w, b.h), Colour::Rgb(0, 0.08)); tell![g, saveGraphicsState]; let s: Id = ask![class!(NSShadow), new]; tell![&s, setShadowBlurRadius: 20f64]; tell![&s, setShadowOffset: Size { w: 0., h: -8. }]; tell![&s, setShadowColor: &*Colour::Rgb(0, 0.3).ns()]; tell![&s, set];
        fill_rounded(p, if themed { unsafe { PDThemeMetric(&*ns("sheetCornerRadius")) } } else { 12. }, either(0xf6f3f1, 0x2c2a2c)); tell![g, restoreGraphicsState];
        put_picture("AppIcon", rect(p.x + 20., y, 48., 48.)); put(&self.title, p.x + 82., y, p.w - 102., medium(13., either(0x1b1b1b, 0xeeeeee))); put_lines(&self.message, rect(p.x + 82., y + 22., p.w - 102., 200.), plain(12., either(0x6e6e6e, 0xa0a0a0)), true);
        let mut x = p.right() - 20.;
        for (i, (title, kind)) in self.buttons.iter().enumerate().rev() {
            let z = plain(12.5, WHITE).size(title); let r = rect(x - z.w - 28., p.bottom() - 40., z.w + 28., 26.); let mut c = if *kind == Kind::Plain { either(0x1b1b1b, 0xeeeeee) } else { WHITE };
            if themed { let st = (*kind == Kind::Go).then(|| ns("default")); unsafe { PDThemeDrawPart(&*part, st.as_deref().map_or(std::ptr::null(), |s| s), r, 1, dark() as u8) }; c = match kind { Kind::Go => WHITE, Kind::Danger => either(0x8e1020, 0xff8a94), Kind::Plain => either(0, 0xeeeeee) }; }
            else { fill_rounded(r, 6., match kind { Kind::Go => ACCENT, Kind::Danger => fixed(0xc9433a), Kind::Plain => either(0xffffff, 0x3a3537) }); if *kind == Kind::Plain { stroke_rounded(r.inset(0.5, 0.5), 6., 1., shade(0.15)); } }
            plain(12.5, c).draw(title, r.x + 14., (r.mid_y() - z.h / 2.).floor());
            if i == self.focus.get() && Self::step() && v.focused(v.object()) { stroke_rounded(r.inset(-2.5, -2.5), 8., 3., ACCENT); }
            let me = self.shown.get(); v.hit(r, None, move || if let Some(p) = me.the_pane() { p.act(&me, &i.to_string()); }); x = r.x - 8.;
        }
    }
    fn key(&self, v: &PaneView, e: Event) -> bool {
        let n = self.buttons.len();
        match e.key {
            '\u{1b}' => { if let Some(i) = if n == 1 { Some(0) } else { self.buttons.iter().position(|b| b.0 == l("Cancel")) } { self.finish(i); } }
            '\r' => self.finish(n - 1), ' ' if Self::step() => self.finish(self.focus.get()),
            '\t' | '\u{19}' => if Self::step() { self.focus.set((self.focus.get() + if e.key == '\t' && !e.with(SHIFT) { 1 } else { n - 1 }) % n); v.redraw(); }, _ => return false,
        }
        true
    }
    fn act(&self, _v: &PaneView, what: &str) { if let Ok(i) = what.parse() { self.finish(i); } }
}
// --- the program

pub trait Program { fn started(&self); fn reopened(&self); fn ending(&self); }
define_class!(
    #[unsafe(super(NSObject))]
    #[thread_kind = MainThreadOnly]
    #[name = "ArgonixProgram"]
    #[ivars = Rc<dyn Program>]
    struct Delegate;
    impl Delegate {
        #[unsafe(method(applicationDidFinishLaunching:))] fn __started(&self, _n: Option<&AnyObject>) { self.ivars().started(); }
        #[unsafe(method(applicationWillTerminate:))] fn __ending(&self, _n: Option<&AnyObject>) { self.ivars().ending(); }
        #[unsafe(method(applicationShouldTerminateAfterLastWindowClosed:))] fn __last(&self, _a: Option<&AnyObject>) -> bool { true }
        #[unsafe(method(applicationShouldHandleReopen:hasVisibleWindows:))] fn __reopen(&self, _a: Option<&AnyObject>, _any: bool) -> bool { self.ivars().reopened(); true }
    }
);
pub fn run(p: Rc<dyn Program>) {
    // a fault in Rust ends the program with a word about it, it does not wander off through the Objective-C above it
    let hook = std::panic::take_hook(); std::panic::set_hook(Box::new(move |i| { hook(i); std::process::abort(); }));
    // another program may end while something is written to it
    unsafe { libc::signal(libc::SIGPIPE, libc::SIG_IGN); }
    autoreleasepool(|_| { let d = Delegate::alloc(MainThreadMarker::new().expect("main is the main thread")).set_ivars(p); let d: Retained<Delegate> = unsafe { msg_send![super(d), init] }; let a = app(); tell![&a, setDelegate: &*d]; tell![&a, run]; });
}
pub fn activate() { tell![&app(), activateIgnoringOtherApps: true]; }
pub fn quit() { tell![&app(), terminate: None::<&AnyObject>]; }

/// The menu bar with what every program has. own goes into the menu with the program's name, more between that and "Window"
pub fn menu_bar(name: &str, own: impl FnOnce(&Menu), more: impl FnOnce(&Menu)) {
    let bar = Menu::new("MainMenu"); let a = Menu::new(name); a.dead(&lf("About %@", &[&name])); a.line(); own(&a); a.line(); a.send(&lf("Hide %@", &[&name]), sel!(hide:), "h", 0); a.send(&lf("Quit %@", &[&name]), sel!(terminate:), "q", 0); bar.sub(name, &a);
    more(&bar); let w = Menu::new(l("Window")); w.send(l("Minimize"), sel!(performMiniaturize:), "m", 0); w.send(l("Zoom"), sel!(performZoom:), "", 0); bar.sub(l("Window"), &w); tell![&app(), setMainMenu: &*bar.0];
}
/// Undo to Select All, in every program the same
pub fn edit_menu() -> Menu {
    let e = Menu::new(l("Edit")); e.send(l("Undo"), sel!(undo:), "z", 0); e.send(l("Redo"), sel!(redo:), "z", COMMAND | SHIFT); e.line(); e.send(l("Cut"), sel!(cut:), "x", 0); e.send(l("Copy"), sel!(copy:), "c", 0); e.send(l("Paste"), sel!(paste:), "v", 0); e.send(l("Select All"), sel!(selectAll:), "a", 0); e
}
/// Files the person picks
pub fn pick_files() -> Vec<String> { let p: Id = ask![class!(NSOpenPanel), openPanel]; tell![&p, setAllowsMultipleSelection: true]; let r: isize = ask![&p, runModal]; if r != 1 { return vec![]; } let f: Id = ask![&p, filenames]; super::each(&f).iter().map(|f| super::words(f)).collect() }
