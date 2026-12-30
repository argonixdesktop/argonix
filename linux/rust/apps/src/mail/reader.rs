// The message, above it who wrote it, and what is attached
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use crate::model::{id, mail};
use argonix_apps::{client::call, kit::{Rect, Timer, after, l, lf, menu::Menu, now, open_file, paint::*, rect, view::*}, words::{list, long_date, num, person, short_date, text}};
use serde_json::{Value, json};
use std::{cell::{Cell, RefCell}, rc::Rc};

#[derive(Default)] pub struct Reader { pub shown: Shown, message: RefCell<Option<Rc<Value>>>, thread: RefCell<Rc<Vec<Value>>>, notice: RefCell<String>, pub wanted: Cell<i64>, images: Cell<bool>, last: Cell<f64>, later: RefCell<Option<Timer>> }
impl Reader {
    pub fn message(&self) -> Option<Rc<Value>> { self.message.borrow().clone() }
    pub fn notice(&self, s: &str) { self.message.replace(None); self.thread.take(); self.notice.replace(s.into()); self.wanted.set(0); self.later.replace(None); let h = mail().html.clone(); h.shown.get().hide(true); h.rest(); self.shown.get().redraw(); }
    pub fn marked(&self, ids: &[i64], key: &str, on: bool) { let m = self.message(); if let Some(m) = m && ids.contains(&id(&m)) { let mut o = (*m).clone(); o[key] = json!(on as i64); self.message.replace(Some(Rc::new(o))); } }
    pub fn show(&self, which: i64) {
        if which == self.wanted.get() && self.message.borrow().is_some() { return; } self.notice.take(); self.thread.take(); self.wanted.set(which); self.images.set(false);
        // somebody who holds the arrow key down wants the message where it stops
        let t = now(); if t - self.last.replace(t) < 0.12 { self.later.replace(Some(after(0.09, || mail().reader.load()))); } else { self.later.replace(None); self.load(); }
    }
    fn load(&self) {
        let which = self.wanted.get(); if which == 0 { return; } let dark = self.shown.get().dark();
        call("get", json!({"id": which, "images": self.images.get(), "dark": dark}), move |r| {
            let m = mail(); let me = &m.reader; if me.wanted.get() != which { return; } let v = match r { Ok(v) => v, Err(e) => return me.notice(&e) };
            m.html.show(text(&v, "html"), text(&v, "text"), num(&v, "images") != 0, dark && num(&v, "plain") != 0); let unread = num(&v, "seen") == 0; me.message.replace(Some(Rc::new(v))); m.html.shown.get().hide(false); me.layout();
            if unread { m.mark(&[which], "seen", true); me.marked(&[which], "seen", true); call("flag", json!({"ids": [which], "flag": "seen", "on": true}), |_| {}); } m.desk.shown.get().redraw();
            call("thread", json!({"id": which}), move |r| { let m = mail(); if m.reader.wanted.get() == which && let Ok(Value::Array(a)) = r { m.reader.thread.replace(Rc::new(a)); m.reader.layout(); } });
        });
    }
    /// answers how high it is
    fn header(&self, v: &PaneView, m: &Rc<Value>, draw: bool) -> f64 {
        let w = v.bounds().w; let (x, right) = (24., w - 24.); let mut y = 18.; let s = text(m, "subject"); y += put_lines(if s.is_empty() { l("No Subject") } else { s }, rect(x, y, right - x, 56.), bold(19., ink()), draw) + 12.;
        if draw {
            let (who, address, a) = (person(m), text(m, "address"), medium(13.5, ink())); face(who, address, rect(x, y, 38., 38.)); let edge = put_right(&long_date(num(m, "date")), right, y + 2., plain(11.5, soft())); let wide = a.width(who).min(edge - x - 62.); put(who, x + 50., y, edge - x - 62., a); if who != address { put(address, x + 50. + wide + 8., y + 2., edge - x - 70. - wide, plain(12., soft())); }
            let names: Vec<&str> = ["to", "cc"].iter().flat_map(|k| list(m, k)).map(person).collect(); let n = self.thread.borrow().len(); put(&lf("To: %@", &[&if names.is_empty() { l("nobody named").into() } else { names.join(", ") }]), x + 50., y + 20., right - x - 50. - if n > 1 { 170. } else { 0. }, plain(12., soft()));
            if n > 1 { let (t, s) = (medium(11.5, ACCENT), lf("%d in conversation", &[&n])); let wide = t.width(&s).ceil() + 16.; let r = rect(right - wide, y + 20., wide, 18.); t.draw(&s, r.x, r.y); glyph("down", rect(right - 12., y + 22., 12., 12.), ACCENT, 1.8); v.hit(r, None, move || mail().reader.show_thread(r)); }
        }
        y += 50.; let files = list(m, "attachments");
        if !files.is_empty() {
            let mut fx = x;
            for (i, f) in files.iter().enumerate() {
                let wide = (medium(12., WHITE).width(text(f, "name")).max(60.) + 46.).min(230.); if fx + wide > right && fx > x { fx = x; y += 48.; } let r = rect(fx, y, wide, 40.);
                if draw { fill_rounded(r, 8., shade(if v.over(r) { 0.1 } else { 0.055 })); glyph("clip", rect(r.x + 9., y + 12., 16., 16.), soft(), 1.3); put(text(f, "name"), r.x + 34., y + 5., wide - 42., medium(12., ink())); put(&bytes(num(f, "size")), r.x + 34., y + 21., wide - 42., plain(11., soft())); let m = m.clone(); v.hit(r, None, move || mail().reader.show_file(&m, i, r)); } fx += wide + 8.;
            }
            y += 50.;
        }
        // nothing is fetched from the sender's servers before the person says so
        if num(m, "remote") != 0 && num(m, "images") == 0 {
            let r = rect(x, y, right - x, 40.); let (load, always) = (l("Load Pictures"), l("Always for This Sender")); let mut bx = r.right() - 6. - PaneView::button_width(load);
            if draw {
                fill_rounded(r, 9., either(0xfdf3dc, 0x3a3222)); v.button(load, bx, y + 6., false, Some(|| { let m = mail(); m.reader.images.set(true); m.reader.load(); }));
                if r.w > PaneView::button_width(load) + PaneView::button_width(always) + 240. { bx -= PaneView::button_width(always) + 6.; let a = text(m, "address").to_string(); v.button(always, bx, y + 6., false, Some(move || call("trust_pictures", json!({"address": a}), |_| mail().reader.load()))); } put(l("Pictures are not loaded. Loading them can tell the sender that you read this."), x + 14., y + 13., bx - x - 24., plain(12., ink()));
            }
            y += 50.;
        }
        y
    }
    fn layout(&self) { let v = self.shown.get(); let b = v.bounds(); let y = self.message().map_or(0., |m| self.header(&v, &m, false).min(b.h * 0.6)); mail().html.shown.get().set_frame(rect(0., y + 1., b.w, (b.h - y - 1.).max(20.))); v.redraw(); }
    fn show_thread(&self, r: Rect) { let menu = Menu::new(""); for m in self.thread.borrow().iter() { let i = id(m); menu.ticked(&plain(13., WHITE).fitted(&format!("{}  {}", person(m), short_date(num(m, "date"))), 340.), i == self.wanted.get(), move || mail().reader.show(i)); } menu.under(&self.shown.get(), r); }
    fn show_file(&self, m: &Rc<Value>, i: usize, r: Rect) {
        let menu = Menu::new(""); let (a, b, c) = (m.clone(), m.clone(), m.clone()); menu.item(l("Open"), move || save(&a, i, opened)); menu.item(l("Save to Downloads"), move || save(&b, i, |p| mail().say(&lf("%@ is in Downloads.", &[&p.rsplit('/').next().unwrap_or("")]))));
        let n = list(m, "attachments").len(); if n > 1 { menu.item(l("Save All to Downloads"), move || for i in 0..n { save(&c, i, move |_| mail().say(&lf("%d attachments are in Downloads.", &[&n]))); }); } menu.under(&self.shown.get(), r);
    }
    /// what can be done with several messages at once
    fn choices(&self, v: &PaneView) {
        let m = mail(); let all = m.picked(); let unread = all.iter().any(|m| num(m, "seen") == 0); let b = v.bounds(); let mut each = vec![("Delete", "trash")]; if !m.local() { each.extend([("Archive", "archive"), ("Move To", "move"), (if unread { "Mark as Read" } else { "Mark as Unread" }, "seen")]); }
        let wide: f64 = each.iter().map(|e| PaneView::button_width(l(e.0)) + 8.).sum::<f64>() - 8.; let left = (b.mid_x() - wide / 2.).floor().max(8.); let (mut x, mut y) = (left, (b.h * 0.4).floor() + 36.);
        for (t, what) in each {
            // a narrow window has them in two lines
            let w = PaneView::button_width(l(t)); if x + w > b.w - 8. && x > left { x = left; y += 36.; } let r = rect(x, y, w, 28.);
            v.button(l(t), x, y, what == "trash", Some(move || { let m = mail(); if what == "move" { m.menu_to_move().under(&m.reader.shown.get(), r); } else { m.act(what); } })); x += w + 8.;
        }
    }
}
fn save(m: &Value, i: usize, then: impl FnOnce(&str) + 'static) { call("save_attachment", json!({"id": id(m), "index": list(m, "attachments")[i]["index"]}), move |r| match r { Ok(v) => then(text(&v, "path")), Err(e) => mail().say(&e) }); }
fn opened(p: &str) {
    // what would run as a program is only saved. A stranger sent it
    const PROGRAMS: [&str; 19] = ["desktop", "sh", "run", "appimage", "exe", "msi", "bat", "cmd", "com", "scr", "js", "vbs", "jar", "py", "pl", "bin", "app", "pkg", "command"];
    let kind = p.rsplit('/').next().and_then(|n| n.rsplit_once('.')).map_or(String::new(), |k| k.1.to_lowercase()); if PROGRAMS.contains(&kind.as_str()) { mail().say(l("This attachment is a program. It was saved to Downloads and not opened.")); } else if !open_file(p) { mail().say(l("No application can open it. It is in Downloads.")); }
}
impl Pane for Reader {
    fn resized(&self, _v: &PaneView) { self.layout(); }
    fn looks(&self, v: &PaneView) { if self.message.borrow().is_some() { self.load(); } v.redraw(); }
    fn draw(&self, v: &PaneView, _d: Rect) {
        let b = v.bounds(); fill(b, paper()); if let Some(m) = self.message() { self.header(v, &m, true); return fill(rect(0., mail().html.shown.get().frame().y - 1., b.w, 1.), line()); }
        let s = self.notice.borrow().clone(); if s.is_empty() { return; } let a = plain(15., soft()); let (w, y) = ((b.w - 40.).min(420.), (b.h * 0.4).floor()); if a.width(&s) < w { put_middle(&s, b.mid_x(), y, a); } else { put_lines(&s, rect(b.mid_x() - w / 2., y, w, 200.), a, true); }
        if mail().chosen.borrow().len() > 1 { self.choices(v); }
    }
}
