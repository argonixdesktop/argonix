// Mail
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
mod accounts;
mod compose;
mod desk;
mod html;
mod list;
mod model;
mod reader;
mod rules;
use argonix_apps::{client, kit::{Size, l, menu::Menu, rect, soon, view::{COMMAND, PaneView, SHIFT}, window::{self, Program, Window, edit_menu, menu_bar}}, words::text};
use model::{Mail, mail};
use objc2::sel;
use serde_json::json;
use std::{cell::Cell, rc::Rc};

struct Main;
impl Program for Main {
    fn started(&self) {
        let m = Mail::make(); let v = PaneView::new(rect(0., 0., 1180., 740.), m.desk.clone()); m.desk.fill(&v); let w = Window::new(l("Mail"), Size { w: 1180., h: 740. }, Size { w: 860., h: 460. }, 0., true, &v); let _ = m.window.set(w); menus(); m.desk.colours(); m.window().front();
        let first = Cell::new(true);
        client::start("mail", move |e| {
            mail().event(&e);
            // what it was opened for, once the accounts are known
            if text(&e, "event") == "connected" && first.replace(false) { client::call("mailboxes", json!({}), |_| { let a: Vec<String> = std::env::args().skip(1).collect(); if !a.is_empty() { mail().perform(&a); } }); }
        });
    }
    fn reopened(&self) { mail().window().front(); }
    fn ending(&self) { mail().settle(); }
}
fn menus() {
    let (none, cmd_shift) = (0, COMMAND | SHIFT); let some = || (!mail().accounts().is_empty(), false);
    menu_bar(l("Mail"), |own| { own.full(l("Accounts…"), ",", none, || (true, false), accounts::open); own.full(l("Rules…"), "", none, some, rules::open); }, |bar| {
        let f = Menu::new(l("File")); f.full(l("New Message"), "n", none, some, || compose::open(json!({}))); f.full(l("Check for New Mail"), "n", cmd_shift, some, || mail().check()); f.line();
        f.send(l("Attach Files…"), sel!(chooseFiles:), "a", cmd_shift); f.send(l("Send"), sel!(send:), "d", cmd_shift); f.line(); f.send(l("Close"), sel!(performClose:), "w", none); bar.sub(l("File"), &f);
        let e = edit_menu(); e.line(); e.full(l("Search Mail"), "f", none, some, || mail().desk.find()); bar.sub(l("Edit"), &e);
        let v = Menu::new(l("View")); v.full(l("Unread Only"), "u", none, || (true, mail().unread_only.get()), || mail().toggle_unread()); v.line();
        for (t, k, by) in [("Zoom In", "+", 1.15), ("Zoom Out", "-", 1. / 1.15), ("Actual Size", "0", 0.)] { v.full(l(t), k, none, || (true, false), move || mail().html.zoom(by)); } v.line();
        for (i, t) in ["Go to Inbox", "Go to Flagged", "Go to Drafts", "Go to Sent"].into_iter().enumerate() { v.full(l(t), &(i + 1).to_string(), none, some, move || { let m = mail(); let p = m.smart_places().into_iter().nth(i); if let Some(p) = p { m.go(Rc::new(p)); } }); } bar.sub(l("View"), &v);
        let b = Menu::new(l("Mailbox")); for (t, role) in [("Empty Junk…", "junk"), ("Empty Trash…", "trash")] { b.full(l(t), "", none, move || (mail().total(role) > 0, false), move || mail().empty(role, None)); } b.line(); b.sub(l("Delete Old Junk"), &mail().junk_menu()); bar.sub(l("Mailbox"), &b);
        let m = Menu::new(l("Message"));
        for e in [Some(("Reply", "reply", "r", none)), Some(("Reply All", "replyall", "r", cmd_shift)), Some(("Forward", "forward", "f", cmd_shift)), None, Some(("Mark as Read or Unread", "seen", "u", cmd_shift)), Some(("Flag or Unflag", "flagged", "l", cmd_shift)), None,
            Some(("Archive", "archive", "e", none)), Some(("Junk or Not Junk", "junk", "j", cmd_shift)), Some(("Delete", "trash", "\u{7f}", none))] {
            match e { Some((t, what, k, mods)) => m.full(l(t), k, mods, move || (mail().may(what), false), move || mail().act(what)), None => m.line() }
        }
        m.line(); m.full(l("Always Delete From This Sender…"), "", none, || (mail().may("reply"), false), || mail().always_delete()); m.full(l("New Rule From This Message…"), "", none, || (mail().may("reply"), false), rules::from_message); bar.sub(l("Message"), &m);
    });
}
/// The main window is closed. A message being written stays open, everything else ends with the window
fn window_closed() { mail().settle(); if !compose::any() { soon(window::quit); } }
fn main() { window::run(Rc::new(Main)); }
