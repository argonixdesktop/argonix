// One kind of view for everything: what it shows and what it does is said by a Pane, which is Rust and nothing else
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{Id, Point, Rect, Size, array, each, menu::Menu, ns, paint::*, rect, words};
use crate::{ask, tell};
use objc2::{DefinedClass, MainThreadMarker, MainThreadOnly, class, define_class, extern_class, msg_send, rc::{Allocated, Retained}, runtime::{AnyClass, AnyObject, NSObject, Sel}};
use std::{cell::{Cell, RefCell}, rc::Rc};

pub const BAND: f64 = 52.;
pub const SHIFT: usize = 1 << 17; pub const CONTROL: usize = 1 << 18; pub const COMMAND: usize = 1 << 20;
pub const UP: char = '\u{f700}'; pub const DOWN: char = '\u{f701}'; pub const DELETE: char = '\u{f728}'; pub const HOME: char = '\u{f729}'; pub const END: char = '\u{f72b}'; pub const PAGE_UP: char = '\u{f72c}'; pub const PAGE_DOWN: char = '\u{f72d}';
/// What the mouse or the keyboard did. by is how far a wheel went, key the letter without its modifiers
#[derive(Clone, Copy, Debug, Default)] pub struct Event { pub at: Point, pub clicks: isize, pub mods: usize, pub by: Point, pub key: char }
impl Event { pub fn with(&self, m: usize) -> bool { self.mods & m != 0 } }

/// All of it can be left out
pub trait Pane {
    fn draw(&self, v: &PaneView, dirty: Rect);
    fn down(&self, v: &PaneView, e: Event) { v.click(e.at); }
    fn dragged(&self, _v: &PaneView, _e: Event) {}
    fn up(&self, _v: &PaneView, _e: Event) {}
    fn moved(&self, _v: &PaneView, _e: Event) {}
    fn left(&self, _v: &PaneView) {}
    fn wheel(&self, _v: &PaneView, _e: Event) -> bool { false }
    fn key(&self, _v: &PaneView, _e: Event) -> bool { false }
    fn menu(&self, _v: &PaneView, _e: Event) -> Option<Menu> { None }
    fn resized(&self, _v: &PaneView) {}
    /// from light to dark or back
    fn looks(&self, v: &PaneView) { v.redraw(); }
    fn focusable(&self) -> bool { false }
    fn opaque(&self) -> bool { false }
    fn is_sheet(&self) -> bool { false }
    /// what the menu bar sends to whoever has the keyboard: undo:, copy:, selectAll:, send:, chooseFiles:
    fn can(&self, _what: &str) -> bool { false }
    fn act(&self, _v: &PaneView, _what: &str) {}
    // its fields
    fn typed(&self, _v: &PaneView, _field: &AnyObject) {}
    fn ended(&self, _v: &PaneView, _field: &AnyObject) {}
    fn command(&self, _v: &PaneView, _field: &AnyObject, _what: &str) -> bool { false }
    // files over it
    fn hover(&self, _v: &PaneView, _on: bool) {}
    fn dropped(&self, _v: &PaneView, _files: Vec<String>) {}
    // its window
    fn may_close(&self, _v: &PaneView) -> bool { true }
    fn closed(&self, _v: &PaneView) {}
}
struct Hit { at: Rect, tip: Option<&'static str>, act: Rc<dyn Fn()> }
#[derive(Default)] pub struct Held { pane: RefCell<Option<Rc<dyn Pane>>>, hits: RefCell<Vec<Hit>>, mouse: Cell<Point> }

extern_class!(#[unsafe(super(NSObject))] #[thread_kind = MainThreadOnly] #[name = "NSView"] pub struct NSView;);
define_class!(
    #[unsafe(super(NSView))]
    #[thread_kind = MainThreadOnly]
    #[name = "ArgonixPane"]
    #[ivars = Held]
    pub struct PaneView;
    impl PaneView {
        #[unsafe(method(isFlipped))] fn __flipped(&self) -> bool { true }
        #[unsafe(method(isOpaque))] fn __opaque(&self) -> bool { self.pane().is_some_and(|p| p.opaque()) }
        #[unsafe(method(acceptsFirstMouse:))] fn __first_mouse(&self, _e: Option<&AnyObject>) -> bool { true }
        #[unsafe(method(acceptsFirstResponder))] fn __accepts(&self) -> bool { self.pane().is_some_and(|p| p.focusable()) }
        #[unsafe(method(becomeFirstResponder))] fn __become(&self) -> bool { self.redraw(); true }
        #[unsafe(method(resignFirstResponder))] fn __resign(&self) -> bool { self.redraw(); true }
        #[unsafe(method(drawRect:))] fn __draw(&self, dirty: Rect) { self.ivars().hits.borrow_mut().clear(); if let Some(p) = self.pane() { p.draw(self, dirty); } }
        #[unsafe(method(mouseDown:))] fn __down(&self, e: &AnyObject) { if let Some(p) = self.pane() { p.down(self, self.event(e, true)); } }
        #[unsafe(method(mouseDragged:))] fn __dragged(&self, e: &AnyObject) { if let Some(p) = self.pane() { p.dragged(self, self.event(e, true)); } }
        #[unsafe(method(mouseUp:))] fn __up(&self, e: &AnyObject) { if let Some(p) = self.pane() { p.up(self, self.event(e, true)); } }
        #[unsafe(method(mouseMoved:))] fn __moved(&self, e: &AnyObject) {
            let e = self.event(e, false); let (was, now) = (self.hit_at(self.ivars().mouse.get()), self.hit_at(e.at)); self.ivars().mouse.set(e.at);
            if was != now { let t = now.and_then(|i| self.ivars().hits.borrow()[i].tip).map(ns); tell![self, setToolTip: t.as_deref()]; self.redraw(); }
            if let Some(p) = self.pane() { p.moved(self, e); }
        }
        #[unsafe(method(mouseExited:))] fn __left(&self, _e: &AnyObject) { let was = self.ivars().mouse.replace(Point { x: -1., y: -1. }); if self.hit_at(was).is_some() { self.redraw(); } if let Some(p) = self.pane() { p.left(self); } }
        #[unsafe(method(scrollWheel:))] fn __wheel(&self, e: &AnyObject) {
            let mut w = self.event(e, false); let fine: bool = ask![e, hasPreciseScrollingDeltas];
            w.by = if fine { Point { x: 0., y: ask![e, scrollingDeltaY] } } else { let (x, y): (f64, f64) = (ask![e, deltaX], ask![e, deltaY]); Point { x: x * 24., y: y * 24. } };
            if !self.pane().is_some_and(|p| p.wheel(self, w)) { tell![super(self), scrollWheel: e]; }
        }
        #[unsafe(method(keyDown:))] fn __key(&self, e: &AnyObject) {
            let mut k = Event { mods: ask![e, modifierFlags], ..Event::default() }; let s: Option<Id> = ask![e, charactersIgnoringModifiers]; k.key = s.and_then(|s| words(&s).chars().next()).unwrap_or('\0');
            if !self.pane().is_some_and(|p| p.key(self, k)) { tell![super(self), keyDown: e]; }
        }
        #[unsafe(method(menuForEvent:))] fn __menu(&self, e: &AnyObject) -> *mut AnyObject { match self.pane().and_then(|p| p.menu(self, self.event(e, false))) { Some(m) => Retained::autorelease_return(m.0), None => std::ptr::null_mut() } }
        #[unsafe(method(setFrameSize:))] fn __resize(&self, s: Size) { let was = self.bounds(); tell![super(self), setFrameSize: s]; if (was.w, was.h) != (s.w, s.h) && let Some(p) = self.pane() { p.resized(self); } }
        #[unsafe(method(viewDidChangeEffectiveAppearance))] fn __looks(&self) { if let Some(p) = self.pane() { p.looks(self); } }
        #[unsafe(method(updateTrackingAreas))] fn __areas(&self) {
            tell![super(self), updateTrackingAreas]; let all: Id = ask![self, trackingAreas];
            for a in each(&all) { let o: *const AnyObject = ask![&a, owner]; if std::ptr::eq(o, self.object()) { tell![self, removeTrackingArea: &*a]; } }
            // where it is seen, while the program is the active one, for coming, going and moving
            let a: Allocated<AnyObject> = ask![class!(NSTrackingArea), alloc]; let a: Id = ask![a, initWithRect: self.bounds(), options: 0x243usize, owner: self.object(), userInfo: None::<&AnyObject>]; tell![self, addTrackingArea: &*a];
        }

        // only what the pane can do is there for the menu bar
        #[unsafe(method(respondsToSelector:))] fn __responds(&self, s: Sel) -> bool { let n = s.name().to_str().unwrap_or(""); if ACTS.contains(&n) { self.pane().is_some_and(|p| p.can(n)) } else { ask![super(self), respondsToSelector: s] } }
        #[unsafe(method(validateMenuItem:))] fn __valid(&self, i: &AnyObject) -> bool { let s: Option<Sel> = ask![i, action]; s.is_some_and(|s| self.pane().is_some_and(|p| p.can(s.name().to_str().unwrap_or("")))) }
        #[unsafe(method(undo:))] fn __undo(&self, _s: Option<&AnyObject>) { self.act("undo:"); }
        #[unsafe(method(copy:))] fn __copy(&self, _s: Option<&AnyObject>) { self.act("copy:"); }
        #[unsafe(method(selectAll:))] fn __all(&self, _s: Option<&AnyObject>) { self.act("selectAll:"); }
        #[unsafe(method(send:))] fn __send(&self, _s: Option<&AnyObject>) { self.act("send:"); }
        #[unsafe(method(chooseFiles:))] fn __files(&self, _s: Option<&AnyObject>) { self.act("chooseFiles:"); }

        #[unsafe(method(controlTextDidChange:))] fn __typed(&self, n: &AnyObject) { let f: Id = ask![n, object]; if let Some(p) = self.pane() { p.typed(self, &f); } }
        #[unsafe(method(textDidChange:))] fn __typed_text(&self, n: &AnyObject) { let f: Id = ask![n, object]; if let Some(p) = self.pane() { p.typed(self, &f); } }
        #[unsafe(method(controlTextDidEndEditing:))] fn __ended(&self, n: &AnyObject) { let f: Id = ask![n, object]; if let Some(p) = self.pane() { p.ended(self, &f); } }
        #[unsafe(method(control:textView:doCommandBySelector:))] fn __command(&self, f: &AnyObject, _t: Option<&AnyObject>, s: Sel) -> bool { self.pane().is_some_and(|p| p.command(self, f, s.name().to_str().unwrap_or(""))) }

        #[unsafe(method(draggingEntered:))] fn __drag(&self, _i: &AnyObject) -> usize { if let Some(p) = self.pane() { p.hover(self, true); } 1 }
        #[unsafe(method(draggingExited:))] fn __drag_out(&self, _i: Option<&AnyObject>) { if let Some(p) = self.pane() { p.hover(self, false); } }
        #[unsafe(method(performDragOperation:))] fn __drop(&self, i: &AnyObject) -> bool {
            let b: Id = ask![i, draggingPasteboard]; let f: Option<Id> = ask![&b, propertyListForType: &*ns("NSFilenamesPboardType")]; if let Some(p) = self.pane() { p.hover(self, false); p.dropped(self, f.map_or(vec![], |f| each(&f).iter().map(|f| words(f)).collect())); } true
        }

        #[unsafe(method(windowDidBecomeKey:))] fn __key_window(&self, _n: Option<&AnyObject>) { self.redraw_all(); }
        #[unsafe(method(windowDidResignKey:))] fn __not_key(&self, _n: Option<&AnyObject>) { self.redraw_all(); }
        #[unsafe(method(windowShouldClose:))] fn __may_close(&self, _w: Option<&AnyObject>) -> bool { self.pane().is_none_or(|p| p.may_close(self)) }
        #[unsafe(method(windowWillClose:))] fn __closed(&self, _n: Option<&AnyObject>) { if let Some(p) = self.pane() { p.closed(self); } }
    }
);
const ACTS: [&str; 5] = ["undo:", "copy:", "selectAll:", "send:", "chooseFiles:"];
pub type View = Retained<PaneView>;

impl PaneView {
    pub fn new(frame: Rect, pane: Rc<dyn Pane>) -> View {
        let m = MainThreadMarker::new().expect("windows belong to the main thread"); let v = Self::alloc(m).set_ivars(Held { mouse: Cell::new(Point { x: -1., y: -1. }), ..Held::default() }); let v: View = unsafe { msg_send![super(v), initWithFrame: frame] };
        *v.ivars().pane.borrow_mut() = Some(pane); v
    }
    pub fn the_pane(&self) -> Option<Rc<dyn Pane>> { self.pane() }
    fn pane(&self) -> Option<Rc<dyn Pane>> { self.ivars().pane.borrow().clone() }
    /// The view and its pane hold each other, a window that is gone for good lets go
    pub fn let_go(&self) { self.ivars().hits.borrow_mut().clear(); let p = self.ivars().pane.borrow_mut().take(); drop(p); }
    pub fn object(&self) -> &AnyObject { self }
    fn act(&self, what: &str) { if let Some(p) = self.pane() { p.act(self, what); } }
    fn event(&self, e: &AnyObject, clicks: bool) -> Event { let p: Point = ask![e, locationInWindow]; Event { at: ask![self, convertPoint: p, fromView: None::<&AnyObject>], clicks: if clicks { ask![e, clickCount] } else { 0 }, mods: ask![e, modifierFlags], ..Event::default() } }
    pub fn bounds(&self) -> Rect { ask![self, bounds] }
    pub fn frame(&self) -> Rect { ask![self, frame] }
    pub fn set_frame(&self, r: Rect) { tell![self, setFrame: r]; }
    pub fn hide(&self, h: bool) { tell![self, setHidden: h]; }
    pub fn hidden(&self) -> bool { ask![self, isHidden] }
    pub fn redraw(&self) { tell![self, setNeedsDisplay: true]; }
    pub fn redraw_in(&self, r: Rect) { tell![self, setNeedsDisplayInRect: r]; }
    fn redraw_all(&self) { self.redraw(); let all: Id = ask![self, subviews]; for v in each(&all) { tell![&v, setNeedsDisplay: true]; } }
    pub fn add(&self, v: &AnyObject) { tell![self, addSubview: v]; }
    pub fn window(&self) -> Option<Id> { ask![self, window] }
    pub fn is_key(&self) -> bool { self.window().is_some_and(|w| ask![&w, isKeyWindow]) }
    pub fn dark(&self) -> bool { is_dark(ask![self, effectiveAppearance]) }
    pub fn scale(&self) -> f64 { self.window().map_or(1., |w| { let s: f64 = ask![&w, backingScaleFactor]; s.max(1.) }) }
    pub fn focused(&self, on: &AnyObject) -> bool { self.window().is_some_and(|w| { let f: *const AnyObject = ask![&w, firstResponder]; std::ptr::eq(f, on) }) }
    pub fn focus(&self, on: &AnyObject) { if let Some(w) = self.window() { let _: bool = ask![&w, makeFirstResponder: on]; } }
    pub fn drag_window(&self) { let e: Option<Id> = ask![&super::app(), currentEvent]; if let (Some(w), Some(e)) = (self.window(), e) { tell![&w, performWindowDragWithEvent: &*e]; } }
    pub fn take_files(&self) { tell![self, registerForDraggedTypes: &*array(&[ns("NSFilenamesPboardType")])]; }
    pub fn has_sheet(&self) -> bool { let all: Id = ask![self, subviews]; each(&all).iter().any(|v| v.downcast_ref::<PaneView>().is_some_and(|v| v.pane().is_some_and(|p| p.is_sheet()))) }

    // --- what can be clicked, said anew each time it is drawn

    pub fn over(&self, r: Rect) -> bool { r.has(self.ivars().mouse.get()) }
    pub fn hit(&self, at: Rect, tip: Option<&'static str>, act: impl Fn() + 'static) { self.ivars().hits.borrow_mut().push(Hit { at, tip, act: Rc::new(act) }); }
    fn hit_at(&self, p: Point) -> Option<usize> { self.ivars().hits.borrow().iter().rposition(|h| h.at.has(p)) }
    pub fn click(&self, p: Point) -> bool { let Some(i) = self.hit_at(p) else { return false }; let act = self.ivars().hits.borrow()[i].act.clone(); act(); true }
    pub fn button_width(title: &str) -> f64 { medium(12.5, WHITE).width(title).ceil() + 28. }
    /// without something to do it is a button that cannot be used now
    pub fn button<F: Fn() + 'static>(&self, title: &str, x: f64, y: f64, go: bool, act: Option<F>) -> f64 {
        let r = rect(x, y, Self::button_width(title), 28.); let (on, over) = (act.is_some(), self.over(r)); let a = medium(12.5, if go { WHITE } else if on { ink() } else { soft() });
        fill_rounded(r, 7., if go { Colour::Accent(if !on { 0.45 } else if over { 0.88 } else { 1. }) } else { shade(if over && on { 0.13 } else { 0.08 }) }); put_middle(title, r.mid_x(), (r.mid_y() - a.size(title).h / 2.).floor(), a); if let Some(f) = act { self.hit(r, None, f); } r.w
    }
}

// --- where something is written

#[repr(C)] struct Range(usize, usize);
unsafe impl objc2::Encode for Range { const ENCODING: objc2::Encoding = objc2::Encoding::Struct("_NSRange", &[usize::ENCODING, usize::ENCODING]); }
fn letters(dark: bool) -> Colour { fixed(if dark { 0xe8e8ea } else { 0x1d1d1f }) }
fn new(c: &AnyClass, r: Rect) -> Id { let a: Allocated<AnyObject> = ask![c, alloc]; ask![a, initWithFrame: r] }
/// One line
pub struct Field(pub Id);
impl Field {
    pub fn new(hint: &str, on: &PaneView, secret: bool) -> Field {
        let f = Field(new(if secret { class!(NSSecureTextField) } else { class!(NSTextField) }, rect(0., 0., 200., 20.))); let o = &f.0;
        tell![o, setBordered: false]; tell![o, setBezeled: false]; tell![o, setDrawsBackground: false]; tell![o, setFocusRingType: 1usize]; tell![o, setFont: &*font("Inter-Regular", 13.)]; f.hint(hint); tell![o, setDelegate: on.object()]; on.add(o); f
    }
    pub fn hint(&self, s: &str) { if s.is_empty() { return; } let a: Allocated<AnyObject> = ask![class!(NSAttributedString), alloc]; let a: Id = ask![a, initWithString: &*ns(s), attributes: &*plain(13., fixed(0x8a8a8f)).attributes()]; let c: Id = ask![&self.0, cell]; tell![&c, setPlaceholderAttributedString: &*a]; }
    pub fn text(&self) -> String { let s: Id = ask![&self.0, stringValue]; words(&s) }
    pub fn set(&self, s: &str) { tell![&self.0, setStringValue: &*ns(s)]; }
    pub fn place(&self, r: Rect) { tell![&self.0, setFrame: r]; }
    pub fn hide(&self, h: bool) { tell![&self.0, setHidden: h]; }
    pub fn hidden(&self) -> bool { ask![&self.0, isHidden] }
    pub fn colour(&self, dark: bool) { tell![&self.0, setTextColor: &*letters(dark).ns()]; }
    pub fn is(&self, o: &AnyObject) -> bool { std::ptr::eq(&*self.0, o) }
    /// its editor, while the person writes in it
    pub fn editor(&self) -> Option<Id> { ask![&self.0, currentEditor] }
    pub fn to_end(&self) { if let Some(e) = self.editor() { tell![&e, setSelectedRange: Range(self.text().encode_utf16().count(), 0)]; } }
}
/// Many lines, with a scroller
pub struct Area { pub scroll: Id, pub text: Id }
impl Area {
    pub fn new(on: &PaneView, size: f64, margin: Size) -> Area {
        let (scroll, text) = (new(class!(NSScrollView), rect(0., 0., 300., 90.)), new(class!(NSTextView), rect(0., 0., 300., 90.)));
        tell![&scroll, setHasVerticalScroller: true]; tell![&scroll, setBorderType: 0usize]; tell![&scroll, setDrawsBackground: false];
        tell![&text, setRichText: false]; tell![&text, setAllowsUndo: true]; tell![&text, setDrawsBackground: false]; tell![&text, setFont: &*font("Inter-Regular", size)]; tell![&text, setTextContainerInset: margin]; tell![&text, setDelegate: on.object()];
        tell![&scroll, setDocumentView: &*text]; on.add(&scroll); Area { scroll, text }
    }
    pub fn text(&self) -> String { let s: Id = ask![&self.text, string]; words(&s) }
    pub fn set(&self, s: &str) { tell![&self.text, setString: &*ns(s)]; tell![&self.text, setSelectedRange: Range(0, 0)]; }
    pub fn colour(&self, dark: bool) { let c = letters(dark).ns(); tell![&self.text, setTextColor: &*c]; tell![&self.text, setInsertionPointColor: &*c]; }
    pub fn hide(&self, h: bool) { tell![&self.scroll, setHidden: h]; }
    pub fn place(&self, r: Rect) {
        tell![&self.scroll, setFrame: r]; let inner: Size = ask![&self.scroll, contentSize]; let t = &self.text; let now: Rect = ask![t, frame];
        tell![t, setMinSize: inner]; tell![t, setMaxSize: Size { w: 1e6, h: 1e6 }]; tell![t, setVerticallyResizable: true]; tell![t, setHorizontallyResizable: false]; tell![t, setAutoresizingMask: 2usize]; tell![t, setFrameSize: Size { w: inner.w, h: inner.h.max(now.h) }];
        let c: Id = ask![t, textContainer]; tell![&c, setWidthTracksTextView: true];
    }
}
/// The view a pane is shown in, for what comes back later
#[derive(Default)] pub struct Shown(RefCell<Option<View>>);
impl Shown { pub fn set(&self, v: &View) { *self.0.borrow_mut() = Some(v.clone()); } pub fn get(&self) -> View { self.0.borrow().clone().expect("a pane is shown before it is used") } }
