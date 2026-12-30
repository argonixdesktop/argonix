// The main window: the mailboxes, what is above the messages, and where everything else has its place
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use crate::{accounts, model::{Place, What, depth, id, mail, name_of}};
use argonix_apps::{kit::{Rect, Timer, after, l, lf, menu::Menu, paint::*, rect, soon, view::*}, tell, words::{num, text}};
use objc2::runtime::AnyObject;
use std::{cell::{Cell, OnceCell, RefCell}, rc::Rc};

const SIDE: f64 = 216.;
const SIDE_ROW: f64 = 30.;
#[derive(Default)] pub struct Desk { pub shown: Shown, search: OnceCell<Field>, scroll: Cell<f64>, height: Cell<f64>, typing: RefCell<Option<Timer>>, boxes: RefCell<Vec<(Rect, i64, String)>> }
fn list_width(b: Rect) -> f64 { (b.w * 0.29).floor().clamp(270., 360.) }
fn search_rect(b: Rect) -> Rect { let w = (b.w - SIDE - list_width(b) - 330.).min(230.).max(110.); rect(b.w - w - 14., 12., w, 28.) }

impl Desk {
    pub fn fill(&self, v: &View) {
        let m = mail(); self.shown.set(v); let r = rect(220., BAND, 320., 400.); let l1 = PaneView::new(r, m.list.clone()); m.list.shown.set(&l1); v.add(l1.object()); let l2 = PaneView::new(r, m.reader.clone()); m.reader.shown.set(&l2); v.add(l2.object());
        let h = PaneView::new(rect(0., 200., 100., 100.), m.html.clone()); m.html.shown.set(&h); h.hide(true); l2.add(h.object()); let _ = self.search.set(Field::new(l("Search"), v, false)); let o = PaneView::new(rect(0., 0., 560., 44.), m.bubble.clone()); m.bubble.shown.set(&o); o.hide(true); v.add(o.object()); self.place();
    }
    fn field(&self) -> &Field { self.search.get().expect("the window has a search field") }
    pub fn colours(&self) { self.field().colour(self.shown.get().dark()); }
    pub fn place(&self) {
        let (m, v) = (mail(), self.shown.get()); let (b, s) = (v.bounds(), search_rect(v.bounds())); let (x, w, h) = (SIDE + 1., list_width(b), b.h - BAND - 1.); let ready = !m.accounts().is_empty();
        m.list.shown.get().set_frame(rect(x, BAND + 1., w, h)); m.reader.shown.get().set_frame(rect(x + w + 1., BAND + 1., (b.w - x - w - 1.).max(100.), h)); self.field().place(rect(s.x + 28., s.y + 5., s.w - 50., 18.));
        for p in [&m.list.shown, &m.reader.shown] { p.get().hide(!ready); } self.field().hide(!ready); m.bubble.shown.get().set_frame(rect((b.mid_x() - 280.).floor(), b.h - 60., 560., 44.)); v.redraw();
    }
    pub fn find(&self) { self.shown.get().focus(&self.field().0); }
    pub fn clear_search(&self) { self.typing.replace(None); self.field().set(""); }
    pub fn search(&self, s: &str) { self.field().set(s); self.look(); }
    fn look(&self) { let s = self.field().text(); mail().find(s.trim()); }
    fn leave_search(&self) { self.clear_search(); self.look(); mail().list.focus(); }

    fn draw_place(&self, v: &PaneView, p: Place, y: f64, count: i64, indent: f64) {
        let m = mail(); let r = rect(10., y, SIDE - 20., SIDE_ROW - 2.); let now = m.place(); let on = !m.searching() && (now.what, &now.role, now.mailbox) == (p.what, &p.role, p.mailbox); if on { fill_rounded(r, 7., shade(0.11)); } else if v.over(r) { fill_rounded(r, 7., shade(0.045)); }
        glyph(&p.glyph, rect(20. + indent, y + 6., 16., 16.), ACCENT, 1.35); let mut edge = r.right() - 10.; if count > 0 { edge = put_right(&count.to_string(), edge, y + 7., medium(11.5, soft())) - 6.; } put(&p.title, 45. + indent, y + 6., edge - 45. - indent, if on { medium(13., ink()) } else { plain(13., ink()) });
        let p = Rc::new(p); v.hit(r, None, move || { let m = mail(); m.go(p.clone()); m.list.focus(); });
    }
    fn draw_side(&self, v: &PaneView, b: Rect) {
        let m = mail(); let (top, bottom) = (BAND + 4., b.h - 38.); let mut y = top - self.scroll.get(); side_bar(rect(0., 0., SIDE, b.h)); let mut seen = vec![];
        clipped(rect(0., top, SIDE, (bottom - top).max(0.)), || {
            for p in m.smart_places() { let n = match p.what { What::Drafts => m.drafts() as i64, What::Outbox => m.waiting() as i64, _ if p.role == "inbox" => m.unread_of("inbox"), _ => 0 }; self.draw_place(v, p, y, n, 0.); y += SIDE_ROW; }
            let boxes = m.boxes();
            for a in m.accounts().iter() {
                let locked = text(a, "state") == "password"; y += 14.; put(text(a, "address"), 20., y, SIDE - if locked { 50. } else { 36. }, medium(11., soft()));
                if locked { put_middle("!", SIDE - 23., y - 1., bold(13., RED)); let a = a.clone(); v.hit(rect(10., y - 4., SIDE - 20., 22.), Some(l("The password is not accepted any more. Click to enter it again.")), move || accounts::fix(&a)); }
                y += 20.;
                for k in boxes.iter().filter(|k| num(k, "account") == id(a) && text(k, "role") != "flagged") {
                    let role = text(k, "role"); let (deep, title) = if role.is_empty() { depth(k, &boxes) } else { (0, name_of(k)) };
                    if y > top - SIDE_ROW && y < bottom { seen.push((rect(10., y, SIDE - 20., SIDE_ROW), id(a), role.to_string())); self.draw_place(v, Place { title, what: What::Mailbox, role: role.into(), mailbox: id(k), glyph: if role.is_empty() || role == "all" { "folder" } else { role }.into() }, y, if ["sent", "drafts", "trash", "all"].contains(&role) { 0 } else { m.unread(k) }, deep.min(3) as f64 * 12.); }
                    y += SIDE_ROW;
                }
            }
        });
        self.boxes.replace(seen); self.height.set(y + self.scroll.get() - top + 8.); knob(rect(0., top, SIDE - 1., bottom - top), self.scroll.get(), self.height.get());
        // how things stand, and the accounts
        let mut state = if m.connected.get() { "" } else { l("Starting the mail service") }; for a in m.accounts().iter() { match text(a, "state") { "offline" => state = l("No connection"), "password" => state = l("A password is needed"), "connecting" if state.is_empty() => state = l("Connecting"), "checking" if state.is_empty() => state = l("Loading messages"), _ => {} } }
        fill(rect(0., bottom, SIDE, 1.), shade(0.08)); put(if state.is_empty() { l("Up to date") } else { state }, 20., bottom + 12., SIDE - 60., plain(11., soft())); let r = rect(SIDE - 36., bottom + 6., 26., 26.); if v.over(r) { fill_rounded(r, 6., shade(0.08)); } glyph("person", r.inset(5., 5.), soft(), 1.4); v.hit(r, Some(l("Accounts")), accounts::open);
    }
    fn tool(&self, v: &PaneView, name: &str, tip: &'static str, x: f64, on: bool, colour: Option<Colour>, act: impl Fn() + 'static) {
        let r = rect(x, 11., 34., 30.); if on && v.over(r) { fill_rounded(r, 7., shade(0.075)); } glyph(name, r.inset(8.5, 6.5), if on { colour.unwrap_or(either(0x4a4a4c, 0xd0d0d3)) } else { either(0xc6c6c8, 0x55555a) }, 1.35); if on { v.hit(r, Some(l(tip)), act); }
    }
    fn draw_bar(&self, v: &PaneView, b: Rect) {
        let m = mail(); let (x, w) = (SIDE + 1., list_width(b)); let all = m.picked(); let n = all.len(); let can = n > 0 && !m.local(); let place = m.place(); fill(rect(x, 0., b.w - x, BAND), paper()); fill(rect(x, BAND, b.w - x, 1.), line()); fill(rect(x + w, 0., 1., b.h), line());
        let unread = if place.mailbox != 0 { m.boxes().iter().find(|k| id(k) == place.mailbox).map_or(0, |k| m.unread(k)) } else if place.role.is_empty() { 0 } else { m.unread_of(&place.role) }; let found = m.rows().len();
        let below = if m.searching() { lf(if found == 1 { "%d message found" } else { "%d messages found" }, &[&found]) } else if unread > 0 && place.role != "sent" { lf("%lld unread", &[&unread]) } else if m.unread_only.get() { l("Unread only").into() } else { String::new() };
        put(if m.searching() { l("Search") } else { &place.title }, x + 18., if below.is_empty() { 17. } else { 8. }, w - 110., bold(15., ink())); put(&below, x + 18., 28., w - 110., plain(11., soft())); let only = m.unread_only.get();
        self.tool(v, "mail", if only { "Show all messages" } else { "Show only unread messages" }, x + w - 80., true, only.then_some(ACCENT), || mail().toggle_unread()); self.tool(v, "compose", "New message", x + w - 44., true, None, || crate::compose::open(serde_json::json!({})));
        let flagged = n > 0 && all.iter().all(|m| num(m, "flagged") != 0); let junk = n > 0 && m.role_of(&all[0]) == "junk"; let one = n == 1 && can; let s = search_rect(b); let mut t = x + w + 12.;
        for e in [Some(("reply", "Reply", "reply", one)), Some(("replyall", "Reply to everyone", "replyall", one)), Some(("forward", "Forward", "forward", one)), None, Some(("archive", "Archive", "archive", can)), Some(("trash", "Delete", "trash", n > 0)), Some((if junk { "inbox" } else { "junk" }, if junk { "Not junk" } else { "Move to Junk" }, "junk", can)), None, Some(("flag", if flagged { "Remove the flag" } else { "Flag" }, "flagged", can))] {
            let Some((name, tip, what, on)) = e else { t += 8.; continue }; if t + 34. > s.x - 8. { break; } self.tool(v, name, tip, t, on, (flagged && what == "flagged").then_some(fixed(0xf08a24)), move || mail().act(what)); t += 36.;
        }
        fill_rounded(s, 8., shade(0.07)); glyph("search", rect(s.x + 9., s.y + 7., 14., 14.), soft(), 1.6); if !self.field().text().is_empty() { let r = rect(s.right() - 22., s.y + 6., 16., 16.); glyph("close", r, soft(), 1.6); v.hit(r.inset(-4., -4.), None, || mail().desk.leave_search()); }
    }
    fn welcome(&self, v: &PaneView, b: Rect) {
        let (x, y) = (b.mid_x(), (b.mid_y() - 130.).floor()); fill(b, paper()); if !mail().asked.get() { put_middle(l("Starting the mail service"), x, b.mid_y(), plain(14., soft())); return; }
        put_picture("AppIcon", rect(x - 52., y, 104., 104.)); put_middle(l("Welcome to Mail"), x, y + 118., bold(24., ink())); put_middle(l("Gmail, iCloud and every other provider with IMAP."), x, y + 156., plain(14., soft())); let go = l("Add an Account"); v.button(go, (x - PaneView::button_width(go) / 2.).floor(), y + 198., true, Some(accounts::add));
    }
}
impl Pane for Desk {
    fn draw(&self, v: &PaneView, _d: Rect) { let b = v.bounds(); if mail().accounts().is_empty() { return self.welcome(v, b); } self.draw_side(v, b); self.draw_bar(v, b); }
    fn resized(&self, _v: &PaneView) { if self.search.get().is_some() { self.place(); } }
    fn looks(&self, v: &PaneView) { if self.search.get().is_some() { self.colours(); } v.redraw(); }
    fn wheel(&self, v: &PaneView, e: Event) -> bool { if e.at.x < SIDE { let view = v.bounds().h - BAND - 42.; self.scroll.set((self.scroll.get() - e.by.y).min(self.height.get() - view).max(0.)); v.redraw(); } true }
    fn down(&self, v: &PaneView, e: Event) {
        if v.click(e.at) { return; } if !mail().accounts().is_empty() && search_rect(v.bounds()).has(e.at) { self.find(); } else if e.at.y < BAND && e.clicks == 2 { if let Some(w) = v.window() { tell![&w, performZoom: None::<&AnyObject>]; } } else if e.at.y < BAND { v.drag_window(); }
    }
    /// what belongs to Junk and Trash is found where they are
    fn menu(&self, _v: &PaneView, e: Event) -> Option<Menu> {
        let (_, account, role) = self.boxes.borrow().iter().find(|b| b.0.has(e.at)).cloned()?; let role = match role.as_str() { "junk" => "junk", "trash" => "trash", _ => return None }; let menu = Menu::new("");
        menu.full(l(if role == "junk" { "Empty Junk…" } else { "Empty Trash…" }), "", 0, move || (mail().boxes().iter().any(|b| num(b, "account") == account && text(b, "role") == role && num(b, "total") > 0), false), move || mail().empty(role, Some(account))); if role == "junk" { menu.line(); menu.sub(l("Delete Old Junk"), &mail().junk_menu()); } Some(menu)
    }
    fn can(&self, what: &str) -> bool { what == "undo:" && mail().undoable() }
    fn act(&self, _v: &PaneView, _what: &str) { mail().undo(); }
    fn typed(&self, v: &PaneView, _f: &AnyObject) { self.typing.replace(Some(after(0.18, || mail().desk.look()))); v.redraw(); }
    fn command(&self, _v: &PaneView, _f: &AnyObject, what: &str) -> bool {
        // the editor is still inside this key, so it changes on the next pass
        match what { "cancelOperation:" => soon(|| mail().desk.leave_search()), "insertNewline:" | "moveDown:" | "insertTab:" => soon(|| { let m = mail(); m.list.focus(); if m.list.current().is_none() { m.list.choose(0, false, false); } }), _ => return false } true
    }
    fn closed(&self, _v: &PaneView) { crate::window_closed(); }
}

/// Above everything: a message on its way, what was just moved, or a short answer
#[derive(Default)] pub struct Bubble { pub shown: Shown }
impl Pane for Bubble {
    fn draw(&self, v: &PaneView, _d: Rect) {
        let b = v.bounds(); let (t, button) = mail().bubble_text(); let a = medium(13., WHITE); let more = if button.is_some() { 70. } else { 0. }; let w = (a.width(&t) + 40. + more).min(b.w - 8.); let r = rect((b.mid_x() - w / 2.).floor(), 4., w, 36.); fill_rounded(r, 18., Colour::Rgb(0x242424, 0.94)); put(&t, r.x + 20., 14., w - 38. - more, a);
        if let Some((s, act)) = button { let u = rect(r.right() - 72., 9., 62., 26.); fill_rounded(u, 13., WHITE.alpha(if v.over(u) { 0.3 } else { 0.2 })); put_middle(s, u.mid_x(), 14., a); v.hit(u, None, act); }
    }
}
