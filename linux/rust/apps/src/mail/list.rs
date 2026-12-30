// The messages of a mailbox
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use crate::model::{What, id, mail};
use argonix_apps::{kit::{Rect, l, lf, menu::Menu, paint::*, rect, view::*}, words::{list, num, person, short_date, text}};
use serde_json::Value;
use std::cell::Cell;

const ROW: f64 = 80.;
/// left of this is the circle that adds a message to the selection
const CIRCLE: f64 = 40.;
/// where the words begin, clear of the circle
const WORDS: f64 = 40.;
#[derive(Default)] pub struct List { pub shown: Shown, pub scroll: Cell<f64>, grabbed: Cell<bool>, sweeping: Cell<bool>, pointed: Cell<Option<usize>> }
impl List {
    fn height(&self) -> f64 { mail().rows().len() as f64 * ROW }
    pub fn focus(&self) { let v = self.shown.get(); v.focus(v.object()); }
    pub fn scroll_to(&self, to: f64) {
        let view = self.shown.get().bounds().h; let to = to.min(self.height() - view).max(0.); if to != self.scroll.replace(to) { self.shown.get().redraw(); } if self.height() > 0. && to + view * 2. > self.height() { mail().more(); }
    }
    fn index(&self, i: i64) -> Option<usize> { mail().rows().iter().position(|m| id(m) == i) }
    pub fn current(&self) -> Option<usize> { let m = mail(); self.index(m.anchor.get()).or_else(|| { let c = m.chosen.borrow().first().copied(); self.index(c?) }) }
    pub fn reveal(&self, i: usize) { let (top, view) = (i as f64 * ROW, self.shown.get().bounds().h); if top < self.scroll.get() { self.scroll_to(top); } else if top + ROW > self.scroll.get() + view { self.scroll_to(top + ROW - view); } }
    pub fn choose(&self, i: usize, extend: bool, toggle: bool) {
        let m = mail(); let rows = m.rows(); let Some(key) = rows.get(i).map(|r| id(r)) else { return };
        if extend && let Some(from) = self.index(m.anchor.get()) { *m.chosen.borrow_mut() = rows[i.min(from)..=i.max(from)].iter().map(|r| id(r)).collect(); }
        else { let mut c = m.chosen.borrow_mut(); if toggle && c.contains(&key) { c.retain(|k| *k != key); } else { if !toggle { c.clear(); } c.push(key); } drop(c); m.anchor.set(key); }
        self.shown.get().redraw(); m.chose();
    }
    fn at(&self, y: f64) -> Option<usize> { let i = ((y + self.scroll.get()) / ROW).floor(); (i >= 0. && (i as usize) < mail().rows().len()).then_some(i as usize) }
    fn point(&self, i: Option<usize>) { let was = self.pointed.replace(i); if was != i { for k in [was, i].into_iter().flatten() { self.shown.get().redraw_in(rect(0., k as f64 * ROW - self.scroll.get(), CIRCLE, ROW)); } } }
    fn draw_row(&self, v: &PaneView, i: usize, m: &Value, r: Rect, active: bool) {
        let all = mail(); let place = all.place(); let on = all.is_chosen(id(m)); let active = on && active; let local = all.local(); let none = Value::Null; let draft = if local { &m["draft"] } else { &none }; let (main, less) = if active { (WHITE, WHITE.alpha(0.82)) } else { (ink(), soft()) };
        let (x, right, y) = (r.x + WORDS, r.right() - 16., r.y + 10.); let error = text(m, "error"); let unread = !local && num(m, "seen") == 0;
        let (who, subject, preview, when) = if local { (if text(draft, "to").is_empty() { l("No recipient").into() } else { text(draft, "to").to_string() }, text(draft, "subject"), if error.is_empty() { text(draft, "text") } else { error }, num(m, if place.what == What::Drafts { "changed" } else { "due" })) }
            else { (if text(m, "role") == "sent" || place.role == "sent" { lf("To: %@", &[&text(m, "recipients")]) } else { person(m).into() }, text(m, "subject"), text(m, "preview"), num(m, "date")) };
        if on { fill_rounded(r.inset(8., 2.), 9., if active { ACCENT } else { shade(0.09) }); } else { fill(rect(x, r.bottom() - 1., r.w - WORDS, 1.), line()); }
        if self.pointed.get() == Some(i) || all.chosen.borrow().len() > 1 {
            let c = rect(r.x + 16., r.mid_y() - 7., 14., 14.); fill_rounded(c, 7., if active { WHITE } else if on { ACCENT } else { shade(0.3) }); if on { glyph("check", c.inset(3., 3.), if active { ACCENT } else { WHITE }, 1.8); } else { fill_rounded(c.inset(1.3, 1.3), 5.7, paper()); }
        }
        if unread { fill_rounded(rect(r.x + 19., y + 5., 8., 8.), 4., if active { WHITE } else { ACCENT }); }
        let mut edge = put_right(&short_date(when), right, y + 2., plain(11.5, less)); if num(m, "files") > 0 || !list(draft, "files").is_empty() { edge -= 19.; glyph("clip", rect(edge, y + 2., 13., 13.), less, 1.4); } if num(m, "answered") != 0 { edge -= 19.; glyph("reply", rect(edge, y + 2., 13., 13.), less, 1.4); }
        put(&who, x, y, edge - x - 8., if unread || local { bold(13., main) } else { medium(13., main) }); let mut end = right; if num(m, "flagged") != 0 { end -= 14.; glyph("flag", rect(end, y + 21., 13., 13.), if active { WHITE } else { fixed(0xf08a24) }, 1.7); }
        put(if subject.is_empty() { l("No Subject") } else { subject }, x, y + 20., end - x - 6., plain(12.5, main)); put(preview, x, y + 39., right - x, plain(12., if !error.is_empty() && !active { RED } else { less })); let _ = v;
    }
}
impl Pane for List {
    fn focusable(&self) -> bool { true }
    fn resized(&self, _v: &PaneView) { self.scroll_to(self.scroll.get()); }
    fn draw(&self, v: &PaneView, dirty: Rect) {
        let b = v.bounds(); let m = mail(); fill(b, paper()); let active = v.is_key() && v.focused(v.object()); let rows = m.rows();
        for (i, row) in rows.iter().enumerate().skip((self.scroll.get() / ROW).max(0.) as usize) { let r = rect(0., i as f64 * ROW - self.scroll.get(), b.w, ROW); if r.y > b.h { break; } if r.meets(dirty) { self.draw_row(v, i, row, r, active); } }
        if m.listed().is_some_and(|r| r.is_empty()) { put_middle(l(if m.searching() { "Nothing found" } else if m.unread_only.get() { "No Unread Messages" } else { "No Messages" }), b.mid_x(), (b.h * 0.4).floor(), plain(15., soft())); } knob(b, self.scroll.get(), self.height());
    }
    fn moved(&self, v: &PaneView, e: Event) { self.point(if v.bounds().has(e.at) { self.at(e.at.y) } else { None }); }
    fn left(&self, _v: &PaneView) { self.point(None); }
    fn up(&self, _v: &PaneView, _e: Event) { self.grabbed.set(false); self.sweeping.set(false); }
    fn down(&self, v: &PaneView, e: Event) {
        self.focus(); let b = v.bounds(); self.sweeping.set(false); self.grabbed.set(e.at.x > b.w - 12. && self.height() > b.h); if self.grabbed.get() { return self.dragged(v, e); } let Some(i) = self.at(e.at.y) else { return };
        // the circle adds one message and takes nothing away
        let circle = e.at.x < CIRCLE; if e.clicks == 2 && !circle && !e.with(SHIFT | COMMAND | CONTROL) { return mail().open(i); }
        self.choose(i, e.with(SHIFT), circle || e.with(COMMAND | CONTROL)); self.sweeping.set(!circle && !e.with(SHIFT | COMMAND | CONTROL));
    }
    fn dragged(&self, v: &PaneView, e: Event) {
        let view = v.bounds().h; if self.grabbed.get() { let h = (view * view / self.height().max(1.)).max(28.); return self.scroll_to((e.at.y - h / 2.) / (view - h) * (self.height() - view)); }
        let m = mail(); let n = m.rows().len(); if !self.sweeping.get() || n == 0 { return; }
        // from where the button went down to where the mouse is
        let i = (((e.at.y + self.scroll.get()) / ROW).floor().max(0.) as usize).min(n - 1); let Some(from) = self.index(m.anchor.get()) else { return };
        if i.abs_diff(from) + 1 != m.chosen.borrow().len() || !m.is_chosen(id(&m.rows()[i])) { self.choose(i, true, false); } if e.at.y < 0. || e.at.y > view { self.reveal(i); }
    }
    fn menu(&self, _v: &PaneView, e: Event) -> Option<Menu> { let i = self.at(e.at.y)?; self.focus(); let m = mail(); if !m.is_chosen(id(&m.rows()[i])) { self.choose(i, false, false); } Some(m.menu()) }
    fn wheel(&self, _v: &PaneView, e: Event) -> bool { self.scroll_to(self.scroll.get() - e.by.y); self.point(self.at(e.at.y)); true }
    fn key(&self, v: &PaneView, e: Event) -> bool {
        let m = mail(); let n = m.rows().len(); let shift = e.with(SHIFT); let mut i = self.current();
        // with shift the far end of the selection moves
        if shift && m.chosen.borrow().len() > 1 { let far = { let c = m.chosen.borrow(); if c[0] == m.anchor.get() { c[c.len() - 1] } else { c[0] } }; i = self.index(far); }
        match e.key {
            UP | DOWN | HOME | END if n > 0 => { let to = match (e.key, i) { (END, _) => n - 1, (HOME, _) | (_, None) => 0, (UP, Some(i)) => i.saturating_sub(1), (_, Some(i)) => (i + 1).min(n - 1), }; self.choose(to, shift, false); self.reveal(to); }
            PAGE_UP | PAGE_DOWN => self.scroll_to(self.scroll.get() + if e.key == PAGE_UP { -1. } else { 1. } * (v.bounds().h - ROW)), DELETE | '\u{7f}' | '\u{8}' => m.act("trash"), '\r' | '\u{3}' => if let Some(i) = i { m.open(i); },
            '\u{1b}' if m.chosen.borrow().len() > 1 => { let i = self.current(); if let Some(i) = i { self.choose(i, false, false); } } ' ' => m.html.page(!shift), _ => return false,
        }
        true
    }
    fn can(&self, what: &str) -> bool { what == "selectAll:" }
    fn act(&self, v: &PaneView, _what: &str) { let m = mail(); let all: Vec<i64> = m.rows().iter().map(|r| id(r)).collect(); if m.anchor.get() == 0 { m.anchor.set(all.first().copied().unwrap_or(0)); } m.chosen.replace(all); v.redraw(); m.chose(); }
}
