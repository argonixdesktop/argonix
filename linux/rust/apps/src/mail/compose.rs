// Writing a message
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use crate::model::{What, id, mail};
use argonix_apps::{client::call, kit::{Rect, Size, Timer, after, l, menu::Menu, now, paint::*, rect, soon, view::*, window::{Kind, Window, pick_files, question}}, words::{addressed, last_part, list, num, text}};
use objc2::runtime::AnyObject;
use serde_json::{Value, json};
use std::{cell::{Cell, OnceCell, RefCell}, rc::{Rc, Weak}};

const HIGH: f64 = 38.;
const TO: usize = 0; const CC: usize = 1; const BCC: usize = 2; const SUBJECT: usize = 3;
#[derive(Default)] struct Compose {
    me: OnceCell<Weak<Compose>>, shown: Shown, window: OnceCell<Window>, fields: OnceCell<[Field; 4]>, body: OnceCell<Area>, people: OnceCell<Rc<People>>, draft: RefCell<Value>, files: RefCell<Vec<String>>,
    copies: Cell<bool>, changed: Cell<bool>, sending: Cell<bool>, over: Cell<bool>, done: Cell<bool>, saver: RefCell<Option<Timer>>, asking: Cell<u64>, asked_for: Cell<usize>,
}
/// The addresses that fit what is being typed
#[derive(Default)] struct People { shown: Shown, all: RefCell<Vec<Value>>, chosen: Cell<usize>, of: OnceCell<Weak<Compose>> }
thread_local! { static OPEN: RefCell<Vec<Rc<Compose>>> = RefCell::default(); }
pub fn any() -> bool { OPEN.with_borrow(|o| !o.is_empty()) }

pub fn open(draft: Value) {
    // a draft that is open already comes forward
    let n = num(&draft, "draft"); if let Some(c) = OPEN.with_borrow(|o| o.iter().find(|c| n != 0 && num(&c.draft.borrow(), "draft") == n).cloned()) { return c.window().front(); }
    let c = Rc::new(Compose::default()); let _ = c.me.set(Rc::downgrade(&c)); let v = PaneView::new(rect(0., 0., 680., 560.), c.clone()); c.shown.set(&v);
    let _ = c.fields.set(std::array::from_fn(|_| Field::new("", &v, false))); let _ = c.body.set(Area::new(&v, 14., Size { w: 15., h: 12. })); let p = Rc::new(People::default()); let _ = p.of.set(Rc::downgrade(&c)); let pv = PaneView::new(rect(0., 0., 10., 10.), p.clone()); p.shown.set(&pv); pv.hide(true); v.add(pv.object()); let _ = c.people.set(p); v.take_files();
    let many = OPEN.with_borrow_mut(|o| { o.push(c.clone()); o.len() }); let _ = c.window.set(Window::new(l("New Message"), Size { w: 680., h: 560. }, Size { w: 480., h: 380. }, 24. * many as f64, true, &v)); c.window().front(); c.fill(if draft.is_object() { draft } else { json!({}) }); c.save_later();
}
impl Compose {
    fn window(&self) -> &Window { self.window.get().expect("made with a window") }
    fn fields(&self) -> &[Field; 4] { self.fields.get().expect("made with fields") }
    fn body(&self) -> &Area { self.body.get().expect("made with a body") }
    fn people(&self) -> &Rc<People> { self.people.get().expect("made with it") }
    fn me(&self) -> Weak<Compose> { self.me.get().cloned().unwrap_or_default() }
    /// something for later, when the window may be gone
    fn then<T>(&self, f: impl FnOnce(&Compose, T) + 'static) -> impl FnOnce(T) + 'static { let me = self.me(); move |t| if let Some(c) = me.upgrade() { f(&c, t); } }
    fn hit(&self, f: impl Fn(&Compose) + 'static) -> impl Fn() + 'static { let me = self.me(); move || if let Some(c) = me.upgrade() { f(&c); } }

    fn fill(&self, d: Value) {
        for (f, k) in self.fields().iter().zip(["to", "cc", "bcc", "subject"]) { f.set(text(&d, k)); } self.copies.set(!text(&d, "cc").is_empty() || !text(&d, "bcc").is_empty()); self.files.replace(list(&d, "files").iter().filter_map(|f| f.as_str().map(String::from)).collect());
        // a new message gets the signature, an answer brings it along
        let fresh = d["text"].is_null(); let body = text(&d, "text").to_string(); self.draft.replace(d.clone()); let sign = self.account().map_or(String::new(), |a| text(&a, "signature").into()); self.body().set(&if fresh && !sign.is_empty() { format!("\n\n{sign}") } else { body });
        self.colours(); self.place(); let v = self.shown.get(); v.focus(if text(&d, "to").is_empty() { &self.fields()[TO].0 } else if text(&d, "subject").is_empty() { &self.fields()[SUBJECT].0 } else { &self.body().text });
    }
    fn account(&self) -> Option<Value> {
        let m = mail(); let all = m.accounts(); let of = |i: i64| all.iter().find(|a| id(a) == i).cloned();
        // a new one comes from the account being looked at
        of(num(&self.draft.borrow(), "account")).or_else(|| { let p = m.place(); m.boxes().iter().find(|b| p.what == What::Mailbox && id(b) == p.mailbox).and_then(|b| of(num(b, "account"))) }).or_else(|| all.first().cloned())
    }
    fn collected(&self) -> Value {
        let mut d = self.draft.borrow().clone(); let f = self.fields(); let copy = |i: usize| if self.copies.get() { f[i].text() } else { String::new() }; d["to"] = f[TO].text().into(); d["cc"] = copy(CC).into(); d["bcc"] = copy(BCC).into(); d["subject"] = f[SUBJECT].text().into(); d["text"] = self.body().text().into(); d["files"] = json!(*self.files.borrow()); if let Some(a) = self.account() { d["account"] = a["id"].clone(); } d
    }
    fn empty(&self) -> bool { let b = self.body().text(); let f = self.fields(); self.files.borrow().is_empty() && f[TO].text().is_empty() && f[SUBJECT].text().is_empty() && (b.trim().is_empty() || self.account().is_some_and(|a| text(&a, "signature").trim() == b.trim())) }
    fn save(&self) {
        if !self.changed.get() || self.sending.get() || self.empty() { return; } self.changed.set(false);
        call("save_draft", json!({"draft": self.collected()}), self.then(|c, r: Result<Value, String>| match r { Ok(v) => if !v["id"].is_null() { c.draft.borrow_mut()["draft"] = v["id"].clone(); }, Err(_) => c.changed.set(true) }));
    }
    fn save_later(&self) { let f = self.then(|c, ()| { c.save(); c.save_later(); }); self.saver.replace(Some(after(15., move || f(())))); }

    // --- where everything is

    fn several(&self) -> bool { mail().accounts().len() > 1 }
    fn top(&self, i: usize) -> f64 { let row = if i == SUBJECT { 1 + 2 * self.copies.get() as usize + self.several() as usize } else { i }; BAND + 1. + row as f64 * HIGH }
    fn file_rects(&self, w: f64) -> Vec<Rect> {
        let (mut x, mut y) = (18., self.top(SUBJECT) + HIGH + 10.); self.files.borrow().iter().map(|f| { let wide = (medium(12., WHITE).width(name(f)) + 124.).min(240.); if x + wide > w - 18. && x > 18. { x = 18.; y += 38.; } let r = rect(x, y, wide, 30.); x += wide + 8.; r }).collect()
    }
    fn place(&self) {
        let v = self.shown.get(); let b = v.bounds(); for (i, f) in self.fields().iter().enumerate() { f.hide((i == CC || i == BCC) && !self.copies.get()); f.place(rect(84., self.top(i) + 10., b.w - 102. - if i == TO && !self.copies.get() { 70. } else { 0. }, 19.)); }
        let y = self.file_rects(b.w).last().map_or(self.top(SUBJECT) + HIGH, |r| r.bottom() + 10.); self.body().place(rect(3., y + 1., b.w - 6., (b.h - y - 4.).max(40.))); v.redraw();
    }
    fn colours(&self) { let d = self.shown.get().dark(); for f in self.fields() { f.colour(d); } self.body().colour(d); }
    fn pick_account(&self, r: Rect) {
        let menu = Menu::new(""); let now = self.account().map_or(0, |a| id(&a)); for a in mail().accounts().iter() { let i = id(a); menu.ticked(text(a, "address"), i == now, self.hit(move |c| { c.draft.borrow_mut()["account"] = i.into(); c.changed.set(true); c.shown.get().redraw(); })); } menu.under(&self.shown.get(), r);
    }
    fn attach(&self, all: Vec<String>) { for f in all { if std::path::Path::new(&f).is_file() && !self.files.borrow().contains(&f) { self.files.borrow_mut().push(f); } } self.changed.set(true); self.place(); }

    // --- addresses while typing

    fn complete(&self, i: usize) {
        let me = self.asking.get() + 1; self.asking.set(me); let s = self.fields()[i].text(); let part = &s[last_part(&s)..]; self.asked_for.set(i); if part.is_empty() { return self.people().shown.get().hide(true); }
        call("people", json!({"query": part, "limit": 6}), self.then(move |c, r: Result<Value, String>| { let Ok(Value::Array(a)) = r else { return }; if c.asking.get() != me { return; } let (p, n) = (c.people(), a.len()); p.all.replace(a); p.chosen.set(0); let v = p.shown.get(); v.set_frame(rect(78., c.top(i) + HIGH - 3., (c.shown.get().bounds().w - 96.).min(460.), n as f64 * 34. + 10.)); v.hide(n == 0); v.redraw(); }));
    }
    fn take(&self, i: usize) {
        let Some(p) = self.people().all.borrow().get(i).cloned() else { return }; let f = &self.fields()[self.asked_for.get()]; let s = f.text(); let all = format!("{}{}, ", &s[..last_part(&s)], addressed(text(&p, "name"), text(&p, "address")));
        self.asking.set(self.asking.get() + 1); self.people().shown.get().hide(true); let v = self.shown.get(); v.focus(v.object()); f.set(&all); v.focus(&f.0); f.to_end(); self.changed.set(true);
    }
    fn step(&self, from: usize, back: bool) {
        let v = self.shown.get(); let mut i = from as isize; loop { i += if back { -1 } else { 1 }; if !((i == CC as isize || i == BCC as isize) && !self.copies.get()) { break; } } if i > SUBJECT as isize { v.focus(&self.body().text); } else { v.focus(&self.fields()[i.max(0) as usize].0); }
    }

    // --- sending

    fn send(&self) {
        if self.sending.get() { return; } let v = self.shown.get(); v.focus(v.object());
        if self.fields()[SUBJECT].text().is_empty() { question(&v, l("Send without a subject?"), l("The message has no subject."), &[(l("Cancel"), Kind::Plain), (l("Send"), Kind::Go)], self.then(|c, i| if i == 1 { c.send_now(); })); } else { self.send_now(); }
    }
    fn send_now(&self) {
        self.sending.set(true); self.shown.get().redraw();
        call("send", json!({"draft": self.collected()}), self.then(|c, r: Result<Value, String>| match r {
            Err(e) => { c.sending.set(false); let v = c.shown.get(); v.redraw(); question(&v, l("The message was not sent"), &e, &[(l("OK"), Kind::Go)], |_| {}); }
            Ok(v) => { mail().sending(id(&v), now() + num(&v, "delay") as f64); c.done.set(true); c.window().close(); }
        }));
    }
}
fn name(f: &str) -> &str { f.rsplit('/').next().unwrap_or(f) }
impl Pane for Compose {
    fn focusable(&self) -> bool { true }
    fn resized(&self, _v: &PaneView) { if self.people.get().is_some() { self.place(); } }
    fn looks(&self, v: &PaneView) { if self.body.get().is_some() { self.colours(); } v.redraw(); }
    fn draw(&self, v: &PaneView, _d: Rect) {
        let b = v.bounds(); let label = plain(13., soft()); let f = self.fields(); let s = f[SUBJECT].text(); let send = l("Send"); let right = b.w - 14. - PaneView::button_width(send); fill(b, paper()); fill(rect(0., 0., b.w, BAND), either(0xf6f6f7, 0x2a2a2c));
        put(if s.is_empty() { l("New Message") } else { &s }, 90., 17., right - 150., bold(14., ink())); v.button(send, right, 12., true, (!self.sending.get()).then(|| self.hit(|c| c.send()))); let clip = rect(right - 42., 11., 34., 30.); if v.over(clip) { fill_rounded(clip, 7., shade(0.075)); } glyph("clip", clip.inset(8.5, 6.5), either(0x4a4a4c, 0xd0d0d3), 1.4); v.hit(clip, Some(l("Attach files")), self.hit(|c| c.attach(pick_files())));
        fill(rect(0., BAND, b.w, 1.), line()); let under = |y: f64| fill(rect(18., y + HIGH - 1., b.w - 36., 1.), line());
        for (i, n) in ["To", "Cc", "Bcc", "Subject"].into_iter().enumerate() { if (i == CC || i == BCC) && !self.copies.get() { continue; } let y = self.top(i); put_right(l(n), 76., y + 11., label); under(y); }
        if self.several() { let y = self.top(SUBJECT) - HIGH; let r = rect(84., y + 4., b.w - 102., HIGH - 9.); let from = self.account().map_or(String::new(), |a| text(&a, "address").into()); put_right(l("From"), 76., y + 11., label); let a = plain(13., ink()); put(&from, 86., y + 11., r.w - 30., a); glyph("down", rect(92. + a.width(&from), y + 13., 12., 12.), soft(), 1.8); under(y); v.hit(r, None, self.hit(move |c| c.pick_account(r))); }
        if !self.copies.get() { let y = self.top(TO); put_right(l("Cc Bcc"), b.w - 22., y + 11., plain(12.5, ACCENT)); v.hit(rect(b.w - 78., y + 6., 60., 26.), None, self.hit(|c| { c.copies.set(true); c.place(); c.shown.get().focus(&c.fields()[CC].0); })); }
        for (i, (r, f)) in self.file_rects(b.w).into_iter().zip(self.files.borrow().iter()).enumerate() {
            let x = rect(r.right() - 24., r.y + 7., 16., 16.); fill_rounded(r, 7., shade(0.06)); glyph("clip", rect(r.x + 8., r.y + 8., 14., 14.), soft(), 1.4); let size = std::fs::metadata(f).map_or_else(|_| l("missing").into(), |m| bytes(m.len() as i64)); let edge = put_right(&size, x.x - 6., r.y + 8., plain(11., soft()));
            put(name(f), r.x + 28., r.y + 7., edge - r.x - 34., medium(12., ink())); glyph("close", x, soft(), 1.6); v.hit(x.inset(-4., -4.), None, self.hit(move |c| { if i < c.files.borrow().len() { c.files.borrow_mut().remove(i); } c.changed.set(true); c.place(); }));
        }
        if self.over.get() { stroke_rounded(b.inset(3., 3.), 10., 3., ACCENT); }
    }
    fn down(&self, v: &PaneView, e: Event) {
        self.people().shown.get().hide(true); if v.click(e.at) { return; } if e.at.y < BAND { return v.drag_window(); }
        for (i, f) in self.fields().iter().enumerate() { if !f.hidden() && e.at.y >= self.top(i) && e.at.y < self.top(i) + HIGH { v.focus(&f.0); } }
    }
    fn can(&self, what: &str) -> bool { what == "send:" || what == "chooseFiles:" }
    fn act(&self, _v: &PaneView, what: &str) { if what == "send:" { self.send(); } else { self.attach(pick_files()); } }
    fn hover(&self, v: &PaneView, on: bool) { self.over.set(on); v.redraw(); }
    fn dropped(&self, _v: &PaneView, f: Vec<String>) { self.attach(f); }
    fn typed(&self, v: &PaneView, f: &AnyObject) { self.changed.set(true); match self.fields().iter().position(|k| k.is(f)) { Some(SUBJECT) => v.redraw_in(rect(0., 0., v.bounds().w, BAND)), Some(i) => self.complete(i), None => {} } }
    fn ended(&self, _v: &PaneView, _f: &AnyObject) {
        // a completion ends the editing and begins it again in the same field
        let f = self.then(|c, ()| { let v = c.shown.get(); if !c.fields()[c.asked_for.get()].editor().is_some_and(|e| v.focused(&e)) { c.asking.set(c.asking.get() + 1); c.people().shown.get().hide(true); } }); soon(move || f(()));
    }
    fn command(&self, _v: &PaneView, f: &AnyObject, what: &str) -> bool {
        let p = self.people(); let shown = !p.shown.get().hidden(); let n = p.all.borrow().len(); let at = self.fields().iter().position(|k| k.is(f)).unwrap_or(SUBJECT);
        match what {
            "moveDown:" | "moveUp:" if shown && n > 0 => { p.chosen.set((p.chosen.get() + if what == "moveDown:" { 1 } else { n - 1 }) % n); p.shown.get().redraw(); }
            // the editor is still inside this key, so it changes on the next pass
            "insertNewline:" | "insertTab:" if shown => { let f = self.then(|c, ()| c.take(c.people().chosen.get())); soon(move || f(())); } "cancelOperation:" => p.shown.get().hide(true),
            "insertNewline:" | "insertTab:" | "insertBacktab:" => { let back = what == "insertBacktab:"; let f = self.then(move |c, ()| c.step(at, back)); soon(move || f(())); } _ => return false,
        }
        true
    }
    fn may_close(&self, v: &PaneView) -> bool {
        v.focus(v.object()); if self.done.get() || !self.changed.get() || self.empty() { return true; }
        question(v, l("Save this message as a draft?"), l("You can go on writing it later. It is in Drafts."), &[(l("Cancel"), Kind::Plain), (l("Delete"), Kind::Danger), (l("Save"), Kind::Go)], self.then(|c, i| { if i == 0 { return; } if i == 2 { c.save(); } else { let d = num(&c.draft.borrow(), "draft"); if d != 0 { call("delete_draft", json!({"id": d}), |_| {}); } } c.done.set(true); c.window().close(); })); false
    }
    fn closed(&self, _v: &PaneView) {
        self.saver.replace(None); self.window().let_go(); let me = self.me();
        // the click that closed it is still being handled
        soon(move || if let Some(c) = me.upgrade() { OPEN.with_borrow_mut(|o| o.retain(|k| !Rc::ptr_eq(k, &c))); c.people().shown.get().let_go(); c.shown.get().let_go(); });
    }
}
impl Pane for People {
    fn draw(&self, v: &PaneView, _d: Rect) {
        let b = v.bounds(); fill_rounded(b, 9., either(0xd2d2d6, 0x4a4a4e)); fill_rounded(b.inset(1., 1.), 8., either(0xffffff, 0x2f2f32));
        for (i, p) in self.all.borrow().iter().enumerate() {
            let r = rect(5., 5. + i as f64 * 34., b.w - 10., 34.); let on = i == self.chosen.get(); let (name, address) = (text(p, "name"), text(p, "address")); if on { fill_rounded(r, 6., ACCENT); } face(if name.is_empty() { address } else { name }, address, rect(r.x + 8., r.y + 6., 22., 22.)); let a = medium(12.5, if on { WHITE } else { ink() });
            let w = if name.is_empty() { 0. } else { a.width(name).min(200.) + 8. }; put(name, r.x + 40., r.y + 9., 204., a); put(address, r.x + 40. + w, r.y + 9., r.w - 48. - w, plain(12.5, if on { WHITE } else { soft() })); let of = self.of.get().cloned().unwrap_or_default(); v.hit(r, None, move || if let Some(c) = of.upgrade() { c.take(i); });
        }
    }
}
