// The rules: what is done by itself with mail that arrives
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use crate::{accounts::{card, entry}, model::{id, mail, name_of}};
use argonix_apps::{client::call, kit::{Rect, Size, Timer, after, l, lf, menu::Menu, paint::*, rect, soon, view::*, window::Window}, words::{num, text}};
use objc2::runtime::AnyObject;
use serde_json::{Value, json};
use std::{cell::{Cell, OnceCell, RefCell}, rc::Rc};

const FIELDS: [(&str, &str); 3] = [("sender", "The sender"), ("subject", "The subject"), ("words", "Any part of it")];
const ACTS: [(&str, &str); 4] = [("delete", "Move to Trash"), ("archive", "Archive"), ("read", "Mark as Read"), ("move", "Move To")];
const HIGH: f64 = 60.;
#[derive(Default)] struct Rules {
    shown: Shown, window: OnceCell<Window>, value: OnceCell<Field>, all: RefCell<Vec<Value>>, scroll: Cell<f64>, error: RefCell<String>, asking: Cell<u64>, later: RefCell<Option<Timer>>,
    /// the one being made or changed, id is 0 for a new one
    now: RefCell<Option<Value>>, fits: Cell<Option<i64>>, too: Cell<bool>,
}
thread_local! { static ONE: OnceCell<Rc<Rules>> = const { OnceCell::new() }; }
fn one() -> Rc<Rules> {
    if let Some(a) = ONE.with(|o| o.get().cloned()) { return a; } let a = Rc::new(Rules::default()); let v = PaneView::new(rect(0., 0., 540., 480.), a.clone()); a.shown.set(&v); let f = Field::new("", &v, false); f.hide(true); let _ = a.value.set(f); let size = Size { w: 540., h: 480. }; let _ = a.window.set(Window::new(l("Rules"), size, size, 0., false, &v)); ONE.with(|o| { let _ = o.set(a.clone()); }); a
}
pub fn open() { let r = one(); r.window.get().expect("made with a window").front(); r.edit(None); r.load(); }
pub fn changed() { if let Some(r) = ONE.with(|o| o.get().cloned()) { r.load(); } }
pub fn from_message() { let all = mail().picked(); let [m] = &all[..] else { return }; let r = json!({"id": 0, "field": "sender", "value": text(m, "address"), "act": "delete"}); open(); one().edit(Some(r)); }
fn named(all: &[(&'static str, &'static str)], k: &str) -> &'static str { all.iter().find(|a| a.0 == k).map_or("", |a| l(a.1)) }
fn said(r: &Value) -> String { lf(match text(r, "field") { "sender" => "From %@", "subject" => "Subject has “%@”", _ => "Has “%@”" }, &[&text(r, "value")]) }
fn done(r: &Value) -> String {
    let mut s = if text(r, "act") == "move" { lf("Move to %@", &[&place(num(r, "mailbox")).unwrap_or_else(|| text(r, "mailbox_name").into())]) } else { named(&ACTS, text(r, "act")).to_string() }; let n = num(r, "hits"); if n > 0 { s += "  ·  "; s += &if n == 1 { l("1 message so far").to_string() } else { lf("%d messages so far", &[&n]) }; } s
}
fn place(b: i64) -> Option<String> { mail().boxes().iter().find(|k| id(k) == b).map(name_of) }
fn switch(on: bool, r: Rect) { fill_rounded(r, r.h / 2., if on { ACCENT } else { shade(0.2) }); let d = r.h - 4.; fill_rounded(rect(if on { r.right() - d - 2. } else { r.x + 2. }, r.y + 2., d, d), d / 2., WHITE); }

impl Rules {
    fn value(&self) -> &Field { self.value.get().expect("made with a field") }
    fn redraw(&self) { self.shown.get().redraw(); }
    fn load(&self) { call("rules", json!({}), |r| if let Ok(Value::Array(a)) = r { let o = one(); o.all.replace(a); o.redraw(); }); }
    fn edit(&self, r: Option<Value>) {
        self.error.take(); self.fits.set(None); self.too.set(false); self.later.replace(None); let on = r.is_some(); if let Some(r) = &r { self.value().set(text(r, "value")); } self.now.replace(r); let v = self.shown.get(); self.value().hide(!on); self.value().colour(v.dark()); self.value().place(self.at(1).inset(10., 6.)); v.focus(if on { &self.value().0 } else { v.object() }); if on { self.count(); } v.redraw();
    }
    fn at(&self, i: usize) -> Rect { rect(150., 90. + i as f64 * 46., self.shown.get().bounds().w - 190., 32.) }
    /// what the service is asked with
    fn wish(&self) -> Option<Value> { let mut r = self.now.borrow().clone()?; r["value"] = self.value().text().trim().into(); Some(r) }
    /// how many in the inbox it would take now, while it is being written
    fn count(&self) {
        let me = self.asking.get() + 1; self.asking.set(me); let Some(w) = self.wish() else { return }; if text(&w, "value").chars().count() < 3 || (text(&w, "act") == "move" && num(&w, "mailbox") == 0) { self.fits.set(None); return self.redraw(); }
        call("try_rule", w, move |r| { let o = one(); if o.asking.get() == me { o.fits.set(r.ok().map(|v| num(&v, "count"))); o.redraw(); } });
    }
    fn set(&self, k: &str, x: Value) { if let Some(r) = &mut *self.now.borrow_mut() { r[k] = x; } self.error.take(); self.count(); self.redraw(); }
    fn save(&self) {
        let Some(mut w) = self.wish() else { return }; let old = num(&w, "id"); if text(&w, "act") == "move" && num(&w, "mailbox") == 0 { self.error.replace(l("Choose the mailbox it goes to.").into()); return self.redraw(); } let now = self.too.get() && self.fits.get().unwrap_or(0) > 0; w["now"] = now.into();
        let end = |r: Result<Value, String>| { let o = one(); match r { Ok(_) => { o.edit(None); o.load(); } Err(e) => { o.error.replace(e); o.redraw(); } } };
        // the service makes no second one of a rule that is there, so what is there already can be done after a change too
        if old == 0 { call("add_rule", w, end); } else { call("edit_rule", w.clone(), move |r| if r.is_ok() && now { call("add_rule", w, end); } else { end(r); }); }
    }
    fn choose(&self, i: usize) {
        let menu = Menu::new(""); let now = self.now.borrow().clone().unwrap_or_default();
        if i == 0 { for (k, t) in FIELDS { menu.ticked(l(t), text(&now, "field") == k, move || one().set("field", k.into())); } }
        else {
            for (k, t) in &ACTS[..3] { menu.ticked(l(t), text(&now, "act") == *k, move || one().set("act", (*k).into())); } let to = Menu::new(l("Move To")); let m = mail(); let several = m.accounts().len() > 1;
            for a in m.accounts().iter() { if several { to.dead(text(a, "address")); } for b in m.boxes().iter().filter(|b| num(b, "account") == id(a) && !["inbox", "all", "flagged", "drafts"].contains(&text(b, "role"))) { let b_id = id(b); to.ticked(&name_of(b), text(&now, "act") == "move" && num(&now, "mailbox") == b_id, move || { let o = one(); o.set("mailbox", b_id.into()); o.set("act", "move".into()); }); } } menu.sub(l("Move To"), &to);
        }
        menu.under(&self.shown.get(), self.at(if i == 0 { 0 } else { 2 }));
    }
    fn draw_list(&self, v: &PaneView, b: Rect) {
        let all = self.all.borrow(); if all.is_empty() { put_middle(l("No Rules"), b.mid_x(), 170., plain(15., soft())); let r = rect(80., 200., b.w - 160., 60.); put_lines(l("A rule deletes, archives or moves mail as soon as it arrives. What it deletes goes to Trash."), r, plain(12.5, soft()), true); }
        clipped(rect(0., BAND, b.w, b.h - BAND - 60.), || for (i, r) in all.iter().enumerate() {
            let y = 62. + i as f64 * (HIGH + 10.) - self.scroll.get(); if y > b.h || y < -HIGH { continue; } let c = rect(28., y, b.w - 56., HIGH); let (on, broken) = (num(r, "active") != 0, num(r, "broken") != 0); card(v, c); put(&said(r), 46., y + 12., b.w - 150., medium(13.5, if on { ink() } else { soft() })); put(&if broken { l("Its mailbox is gone").into() } else { done(r) }, 46., y + 32., b.w - 150., plain(12., if broken { RED } else { soft() }));
            let s = rect(c.right() - 54., c.mid_y() - 11., 38., 22.); switch(on, s); let e = r.clone(); v.hit(c, None, move || one().edit(Some(e.clone()))); let n = id(r); v.hit(s.inset(-6., -10.), None, move || call("edit_rule", json!({"id": n, "active": !on}), |_| one().load()));
        });
        v.button(l("Add a Rule"), 28., b.h - 46., true, Some(|| one().edit(Some(json!({"id": 0, "field": "sender", "value": "", "act": "delete"})))));
    }
    fn draw_form(&self, v: &PaneView, b: Rect, r: &Value) {
        let label = plain(13., soft()); let field = text(r, "field"); let moves = text(r, "act") == "move";
        for (i, n) in ["If", "Has", "Then"].into_iter().enumerate() { let a = self.at(i); entry(a); put_right(l(n), 140., a.y + 8., label); }
        for (i, t) in [(0, named(&FIELDS, field).to_string()), (2, if moves { lf("Move to %@", &[&place(num(r, "mailbox")).unwrap_or_else(|| "…".into())]) } else { named(&ACTS, text(r, "act")).into() })] { let a = self.at(i); put(&t, a.x + 12., a.y + 8., a.w - 40., plain(13., ink())); glyph("down", rect(a.right() - 24., a.y + 10., 12., 12.), soft(), 1.8); v.hit(a, None, move || one().choose(i)); }
        let y = self.at(2).bottom() + 16.; let error = self.error.borrow().clone();
        put_lines(l(match field { "sender" => "An address, a name, or everybody at a place such as @example.com", "subject" => "Words in the subject. Capital letters make no difference", _ => "Words in the subject or in the message. Capital letters make no difference" }), rect(150., y, b.w - 190., 36.), plain(12., soft()), true);
        if let Some(n) = self.fits.get().filter(|n| *n > 0) { let c = rect(150., y + 48., 18., 18.); let on = self.too.get(); fill_rounded(c, 5., if on { ACCENT } else { shade(0.25) }); if on { glyph("check", c.inset(3.5, 3.5), WHITE, 2.); } else { fill_rounded(c.inset(1.2, 1.2), 4., either(0xffffff, 0x2c2c2e)); } put(&if n == 1 { l("Also the one message in the inbox now").to_string() } else { lf("Also the %d messages in the inbox now", &[&n]) }, 178., y + 48., b.w - 218., plain(13., ink())); v.hit(rect(146., y + 42., b.w - 186., 30.), None, || { let o = one(); o.too.set(!o.too.get()); o.redraw(); }); }
        else if self.fits.get() == Some(0) { put(l("Nothing in the inbox fits now"), 150., y + 48., b.w - 190., plain(12.5, soft())); }
        if !error.is_empty() { put_lines(&error, rect(150., y + 84., b.w - 190., 54.), plain(12.5, RED), true); }
        let back = v.button(l("Back"), 28., b.h - 46., false, Some(|| one().edit(None))); let n = id(r); if n != 0 { v.button(l("Remove Rule"), 36. + back, b.h - 46., false, Some(move || call("remove_rule", json!({"id": n}), |_| { let o = one(); o.edit(None); o.load(); }))); } let s = l("Save"); v.button(s, b.w - 28. - PaneView::button_width(s), b.h - 46., true, Some(|| one().save()));
    }
}
impl Pane for Rules {
    fn focusable(&self) -> bool { true }
    fn looks(&self, v: &PaneView) { if let Some(f) = self.value.get() { f.colour(v.dark()); } v.redraw(); }
    fn draw(&self, v: &PaneView, _d: Rect) { let b = v.bounds(); fill(b, either(0xf5f5f7, 0x1f1f21)); let r = self.now.borrow().clone(); put_middle(l(match &r { None => "Rules", Some(r) if id(r) == 0 => "New Rule", _ => "Change the Rule" }), b.w / 2., 17., bold(14., ink())); match r { Some(r) => self.draw_form(v, b, &r), None => self.draw_list(v, b) } }
    fn down(&self, v: &PaneView, e: Event) { if v.click(e.at) { return; } if e.at.y < BAND { v.drag_window(); } else if self.now.borrow().is_some() && self.at(1).has(e.at) { v.focus(&self.value().0); } }
    fn wheel(&self, v: &PaneView, e: Event) -> bool { if self.now.borrow().is_none() { let most = self.all.borrow().len() as f64 * (HIGH + 10.) + 72. - (v.bounds().h - 60.); self.scroll.set((self.scroll.get() - e.by.y).min(most).max(0.)); v.redraw(); } true }
    fn typed(&self, _v: &PaneView, _f: &AnyObject) { self.error.take(); self.later.replace(Some(after(0.2, || one().count()))); }
    fn command(&self, _v: &PaneView, _f: &AnyObject, what: &str) -> bool { match what { "insertNewline:" => soon(|| one().save()), "cancelOperation:" => soon(|| one().edit(None)), _ => return false } true }
}
