// Menus, of which each entry is something in Rust
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{Id, Point, Rect, app, ns, view::PaneView};
use crate::{ask, tell};
use objc2::{DefinedClass, MainThreadMarker, MainThreadOnly, class, define_class, msg_send, rc::{Allocated, Retained}, runtime::{AnyObject, NSObject, Sel}, sel};

pub struct Entry { act: Box<dyn Fn()>, state: Box<dyn Fn() -> (bool, bool)> }
define_class!(
    #[unsafe(super(NSObject))]
    #[thread_kind = MainThreadOnly]
    #[name = "ArgonixEntry"]
    #[ivars = Entry]
    struct Target;
    impl Target {
        #[unsafe(method(choose:))] fn __choose(&self, _s: Option<&AnyObject>) { (self.ivars().act)(); }
        #[unsafe(method(validateMenuItem:))] fn __valid(&self, i: &AnyObject) -> bool { let (on, ticked) = (self.ivars().state)(); tell![i, setState: ticked as isize]; on }
    }
);
#[derive(Clone)] pub struct Menu(pub Id);
impl Menu {
    pub fn new(title: &str) -> Menu { let a: Allocated<AnyObject> = ask![class!(NSMenu), alloc]; Menu(ask![a, initWithTitle: &*ns(title)]) }
    fn add(&self, title: &str, what: Option<Sel>, key: &str, mods: usize) -> Id {
        let a: Allocated<AnyObject> = ask![class!(NSMenuItem), alloc]; let i: Id = ask![a, initWithTitle: &*ns(title), action: what, keyEquivalent: &*ns(key)]; if mods != 0 { tell![&i, setKeyEquivalentModifierMask: mods]; } tell![&self.0, addItem: &*i]; i
    }
    /// state says whether it can be chosen now and whether it is ticked
    pub fn full(&self, title: &str, key: &str, mods: usize, state: impl Fn() -> (bool, bool) + 'static, act: impl Fn() + 'static) {
        let i = self.add(title, Some(sel!(choose:)), key, mods); let t = Target::alloc(MainThreadMarker::new().expect("menus belong to the main thread")).set_ivars(Entry { act: Box::new(act), state: Box::new(state) }); let t: Retained<Target> = unsafe { msg_send![super(t), init] };
        // the entry does not hold its target, but it holds what it represents
        tell![&i, setTarget: &*t]; tell![&i, setRepresentedObject: &*t];
    }
    pub fn item(&self, title: &str, act: impl Fn() + 'static) { self.full(title, "", 0, || (true, false), act); }
    pub fn ticked(&self, title: &str, on: bool, act: impl Fn() + 'static) { self.full(title, "", 0, move || (true, on), act); }
    /// for whoever has the keyboard
    pub fn send(&self, title: &str, what: Sel, key: &str, mods: usize) { self.add(title, Some(what), key, mods); }
    pub fn dead(&self, title: &str) { let i = self.add(title, None, "", 0); tell![&i, setEnabled: false]; }
    pub fn sub(&self, title: &str, m: &Menu) { let i = self.add(title, None, "", 0); tell![&i, setSubmenu: &*m.0]; }
    pub fn line(&self) { let i: Id = ask![class!(NSMenuItem), separatorItem]; tell![&self.0, addItem: &*i]; }
    pub fn len(&self) -> usize { let n: isize = ask![&self.0, numberOfItems]; n.max(0) as usize }
    /// opens below something in a view
    pub fn under(&self, v: &PaneView, r: Rect) {
        let Some(w) = v.window() else { return }; let now: Option<Id> = ask![&app(), currentEvent]; let when: f64 = now.map_or(0., |e| ask![&e, timestamp]); let p: Point = ask![v, convertPoint: Point { x: r.x, y: r.bottom() + 4. }, toView: None::<&AnyObject>]; let number: isize = ask![&w, windowNumber];
        let e: Id = ask![class!(NSEvent), mouseEventWithType: 1usize, location: p, modifierFlags: 0usize, timestamp: when, windowNumber: number, context: None::<&AnyObject>, eventNumber: 0isize, clickCount: 1isize, pressure: 1f32];
        tell![class!(NSMenu), popUpContextMenu: &*self.0, withEvent: &*e, forView: v.object()];
    }
}
/// The menu bar is a program of its own with a copy of the menus. It gets a new one, soon, when what they say may have changed
pub fn refresh() {
    thread_local! { static LATER: std::cell::RefCell<Option<super::Timer>> = const { std::cell::RefCell::new(None) }; }
    LATER.with_borrow_mut(|l| if l.is_none() { *l = Some(super::after(0.1, || { LATER.with_borrow_mut(|l| *l = None); let bar: Option<Id> = ask![&app(), mainMenu]; if let Some(b) = bar { tell![&b, update]; } tell![&app(), _publishMainMenu]; })); });
}
