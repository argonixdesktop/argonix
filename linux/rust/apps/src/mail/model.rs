// What Mail knows, and what is done with messages. The window shows it at once, the service does the same a moment later
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use crate::{accounts, compose, desk::{Bubble, Desk}, html::Html, list::List, reader::Reader, rules};
use argonix_apps::{client::call, kit::{Timer, after, badge, l, lf, menu::{self, Menu}, now, play, window::{Kind, Window, activate, question}}, words::{list, num, text}};
use serde_json::{Value, json};
use std::{cell::{Cell, OnceCell, RefCell}, collections::{HashMap, HashSet}, rc::Rc};

#[derive(Clone, Copy, Debug, Default, PartialEq)] pub enum What { #[default] Role, Flagged, Drafts, Outbox, Mailbox }
/// What the list shows
#[derive(Clone, Debug, Default, PartialEq)] pub struct Place { pub title: String, pub what: What, pub role: String, pub mailbox: i64, pub glyph: String }
pub type Rows = Rc<Vec<Rc<Value>>>;
type All = RefCell<Rc<Vec<Value>>>;
/// Off the list already, and the service hears of it when it can no longer be undone
struct Held { method: &'static str, params: Value, ids: Vec<i64>, place: Rc<Place>, rows: Option<Rows>, scroll: f64, text: Option<String> }
/// How long that is
const UNDO: f64 = 6.;

#[derive(Default)] pub struct Mail {
    pub window: OnceCell<Window>, pub desk: Rc<Desk>, pub list: Rc<List>, pub reader: Rc<Reader>, pub html: Rc<Html>, pub bubble: Rc<Bubble>,
    accounts: All, boxes: All, drafts: All, outbox: All, pub asked: Cell<bool>, pub connected: Cell<bool>, pub unread_only: Cell<bool>, pub junk_days: Cell<i64>,
    place: RefCell<Rc<Place>>, pub searched: RefCell<Option<String>>, rows: RefCell<Option<Rows>>, pub chosen: RefCell<Vec<i64>>, pub anchor: Cell<i64>,
    /// what is to be selected as soon as it is there
    wanted: RefCell<Vec<i64>>, limit: Cell<usize>, serial: Cell<usize>, asking: Cell<u64>,
    away: RefCell<HashSet<i64>>, less: RefCell<HashMap<i64, i64>>, held: RefCell<Option<Held>>,
    /// a message that can still be taken back, and until when
    pub sent: Cell<(i64, f64)>, news: RefCell<Option<String>>, refresher: RefCell<Option<Timer>>, settler: RefCell<Option<Timer>>, quieter: RefCell<Option<Timer>>, clock: RefCell<Option<Timer>>,
}
thread_local! { static MAIL: OnceCell<Rc<Mail>> = const { OnceCell::new() }; }
pub fn mail() -> Rc<Mail> { MAIL.with(|m| m.get().expect("Mail has started").clone()) }
pub fn id(m: &Value) -> i64 { num(m, "id") }
fn array(v: Value) -> Rc<Vec<Value>> { Rc::new(match v { Value::Array(a) => a, _ => vec![] }) }

impl Mail {
    pub fn make() -> Rc<Mail> { let m = Rc::new(Mail::default()); m.limit.set(200); m.place.replace(Rc::new(inbox())); MAIL.with(|k| { let _ = k.set(m.clone()); }); m }
    pub fn window(&self) -> &Window { self.window.get().expect("Mail has a window") }
    pub fn accounts(&self) -> Rc<Vec<Value>> { self.accounts.borrow().clone() }
    pub fn boxes(&self) -> Rc<Vec<Value>> { self.boxes.borrow().clone() }
    pub fn drafts(&self) -> usize { self.drafts.borrow().len() }
    pub fn waiting(&self) -> usize { self.outbox.borrow().len() }
    pub fn place(&self) -> Rc<Place> { self.place.borrow().clone() }
    /// None before anything was heard
    pub fn listed(&self) -> Option<Rows> { self.rows.borrow().clone() }
    pub fn rows(&self) -> Rows { self.listed().unwrap_or_default() }
    pub fn searching(&self) -> bool { self.searched.borrow().is_some() }
    pub fn is_chosen(&self, i: i64) -> bool { self.chosen.borrow().contains(&i) }
    /// everything that changes what is seen can change what the menus offer
    fn redraw(&self) { self.desk.shown.get().redraw(); menu::refresh(); }
    fn redraw_list(&self) { self.list.shown.get().redraw(); self.redraw(); }

    // --- what the service says

    pub fn refresh(&self) {
        call("accounts", json!({}), |r| if let Ok(v) = r { let m = mail(); let first = !m.asked.replace(true); m.accounts.replace(array(v)); m.desk.place(); accounts::changed(); if first && !m.accounts().is_empty() { m.list.focus(); } });
        call("drafts", json!({}), |r| if let Ok(v) = r { let m = mail(); m.drafts.replace(array(v)); m.redraw(); }); call("outbox", json!({}), |r| if let Ok(v) = r { let m = mail(); m.outbox.replace(array(v)); m.redraw(); });
        call("mail_settings", json!({}), |r| if let Ok(v) = r { mail().junk_days.set(num(&v, "junk_days")); menu::refresh(); }); self.refresh_messages();
    }
    /// only what other messages, or other marks on them, can change
    fn refresh_messages(&self) { call("mailboxes", json!({}), |r| if let Ok(v) = r { let m = mail(); m.boxes.replace(array(v)); m.counted(); }); self.fetch(); }
    fn counted(&self) { let n = self.unread_of("inbox"); badge((n > 0).then(|| n.to_string()).as_deref()); self.redraw(); }
    fn refresh_soon(&self, all: bool) {
        // one that asks for everything is not replaced by one that asks for less
        thread_local! { static ALL: Cell<bool> = const { Cell::new(false) }; } ALL.set(ALL.get() || all);
        self.refresher.replace(Some(after(0.1, || { let m = mail(); if ALL.replace(false) { m.refresh() } else { m.refresh_messages() } })));
    }
    pub fn event(&self, e: &Value) {
        match text(e, "event") {
            "connected" => { self.connected.set(true); self.refresh(); } "lost" => { self.connected.set(false); self.redraw(); } "sent" => { play("Mail Sent"); self.refresh(); }
            "show" => { activate(); self.window().front(); self.perform(&list(e, "args").iter().filter_map(|a| a.as_str().map(String::from)).collect::<Vec<_>>()); }
            "changed" => self.refresh_soon(false), "rules" => rules::changed(), _ => self.refresh_soon(true),
        }
    }
    /// --message ID, --mailto URL or --search WORDS
    pub fn perform(&self, a: &[String]) {
        for p in a.windows(2) {
            match p[0].as_str() {
                "--mailto" => compose::open(argonix_apps::words::mailto(&p[1])), "--search" => self.desk.search(&p[1]),
                "--message" => { let Ok(i) = p[1].parse() else { continue }; self.go(Rc::new(inbox())); self.wanted.replace(vec![i]); self.reader.show(i); } _ => {}
            }
        }
    }

    // --- the list

    fn here(&self, rows: Vec<Rc<Value>>) -> Vec<Rc<Value>> { let a = self.away.borrow(); if a.is_empty() || self.local() { rows } else { rows.into_iter().filter(|m| !a.contains(&id(m))).collect() } }
    fn take(&self, rows: Vec<Rc<Value>>) {
        let rows = Rc::new(self.here(rows)); let was = self.rows.replace(Some(rows.clone())); let wanted = self.wanted.take();
        if !wanted.is_empty() {
            self.anchor.set(wanted[0]); if let Some(i) = rows.iter().position(|m| id(m) == wanted[0]) { self.list.reveal(i); }
            let many = wanted.len() > 1; self.chosen.replace(wanted); if many { self.chose(); } return self.redraw_list();
        }
        if was.is_some_and(|w| w == rows) { return; }
        let had = self.chosen.borrow().len(); let there: HashSet<i64> = rows.iter().map(|m| id(m)).collect(); self.chosen.borrow_mut().retain(|i| there.contains(i)); let left = self.chosen.borrow().len();
        // what was selected left the list: the message that moved into its place is next
        if had > 0 && left == 0 && !rows.is_empty() { self.list.choose(self.serial.get().min(rows.len() - 1), false, false); } else if left != had || (left == 0 && self.reader.message().is_none()) { self.chose(); }
        self.list.scroll_to(self.list.scroll.get()); self.redraw_list();
    }
    pub fn fetch(&self) {
        let me = self.asking.get() + 1; self.asking.set(me); let p = self.place(); let mut q = json!({"limit": self.limit.get()});
        // the place of the selection, for when it is gone from the new list
        if let Some(i) = self.list.current() { self.serial.set(i); }
        let method = if let Some(s) = &*self.searched.borrow() { q["query"] = s.as_str().into(); if p.mailbox != 0 { q["mailbox"] = p.mailbox.into(); } "search" }
            else { match p.what { What::Drafts => "drafts", What::Outbox => "outbox", w => { if w == What::Mailbox { q["mailbox"] = p.mailbox.into(); } else if w == What::Flagged { q["flagged"] = true.into(); } else { q["role"] = p.role.as_str().into(); } if self.unread_only.get() { q["unread"] = true.into(); } "list" } } };
        call(method, q, move |r| { let m = mail(); if m.asking.get() == me && let Ok(Value::Array(a)) = r { m.take(a.into_iter().map(Rc::new).collect()); } });
    }
    pub fn more(&self) { if self.rows().len() >= self.limit.get() && self.limit.get() < 5000 { self.limit.set(self.limit.get() + 400); self.fetch(); } }
    fn anew(&self) { self.chosen.borrow_mut().clear(); self.anchor.set(0); self.list.scroll.set(0.); self.limit.set(200); self.serial.set(0); }
    pub fn go(&self, to: Rc<Place>) { self.place.replace(to); self.searched.replace(None); self.desk.clear_search(); self.anew(); self.rows.replace(None); self.reader.notice(""); self.fetch(); self.redraw_list(); }
    pub fn find(&self, s: &str) { self.anew(); self.searched.replace((!s.is_empty()).then(|| s.into())); self.fetch(); self.redraw(); }
    pub fn toggle_unread(&self) { self.unread_only.set(!self.unread_only.get()); self.go(self.place()); }
    /// other messages are selected
    pub fn chose(&self) {
        let c = self.chosen.borrow().clone(); let what = if self.searching() { What::Role } else { self.place().what };
        match (c.len(), what) {
            (1, What::Outbox) => self.reader.notice(l("This message is waiting to be sent. Double-click it to change it.")), (1, What::Drafts) => self.reader.notice(l("This is a draft. Double-click it to go on writing.")),
            (1, _) => self.reader.show(c[0]), (0, _) => self.reader.notice(l("No Message Selected")), (n, _) => self.reader.notice(&lf("%d messages selected", &[&n])),
        }
        self.redraw();
    }
    pub fn open(&self, i: usize) {
        if self.searching() { return; } let rows = self.rows(); let Some(m) = rows.get(i) else { return }; match self.place().what { What::Drafts => { let mut d = m["draft"].clone(); d["draft"] = m["id"].clone(); compose::open(d) } What::Outbox => self.take_back(id(m)), _ => {} }
    }
    /// drafts and what waits to be sent, which no server knows
    pub fn local(&self) -> bool { !self.searching() && matches!(self.place().what, What::Drafts | What::Outbox) }
    pub fn picked(&self) -> Vec<Rc<Value>> {
        let c: HashSet<i64> = self.chosen.borrow().iter().copied().collect(); let all: Vec<_> = if c.is_empty() { vec![] } else { self.rows().iter().filter(|m| c.contains(&id(m))).cloned().collect() }; if !all.is_empty() { return all; }
        self.reader.message().filter(|m| !self.away.borrow().contains(&id(m))).into_iter().collect()
    }
    pub fn role_of(&self, m: &Value) -> String { self.boxes.borrow().iter().find(|b| id(b) == num(m, "mailbox")).map_or(String::new(), |b| text(b, "role").into()) }
    pub fn unread(&self, b: &Value) -> i64 { (num(b, "unread") - self.less.borrow().get(&id(b)).copied().unwrap_or(0)).max(0) }
    pub fn unread_of(&self, role: &str) -> i64 { self.boxes.borrow().iter().filter(|b| text(b, "role") == role).map(|b| self.unread(b)).sum() }
    pub fn total(&self, role: &str) -> i64 { self.boxes.borrow().iter().filter(|b| text(b, "role") == role).map(|b| num(b, "total")).sum() }

    // --- what can be done with messages

    fn ask(&self, method: &str, params: Value) { call(method, params, |r| if let Err(e) = r { mail().say(&e); }); }
    pub fn may(&self, what: &str) -> bool {
        let n = self.picked().len(); if self.local() { return what == "trash" && n > 0; } self.desk.shown.get().is_key() && if ["reply", "replyall", "forward"].contains(&what) { n == 1 } else { n > 0 }
    }
    pub fn mark(&self, ids: &[i64], key: &str, on: bool) {
        let mut less: HashMap<i64, i64> = HashMap::new(); let ids: HashSet<i64> = ids.iter().copied().collect();
        if let Some(rows) = self.listed() {
            let rows = rows.iter().map(|m| if ids.contains(&id(m)) && (num(m, key) != 0) != on { let mut o = (**m).clone(); o[key] = json!(on as i64); if key == "seen" { *less.entry(num(m, "mailbox")).or_default() += if on { 1 } else { -1 }; } Rc::new(o) } else { m.clone() }).collect();
            // an answer still on its way was given before this
            self.asking.set(self.asking.get() + 1); self.rows.replace(Some(Rc::new(rows)));
        }
        self.fewer(&less); self.counted(); self.redraw_list();
    }
    fn fewer(&self, less: &HashMap<i64, i64>) { let b = self.boxes().iter().map(|b| { let mut b = b.clone(); if let Some(n) = less.get(&id(&b)) { b["unread"] = json!((num(&b, "unread") - n).max(0)); } b }).collect(); self.boxes.replace(Rc::new(b)); }
    /// Now the service does what could be undone until here
    pub fn settle(&self) {
        let Some(h) = self.held.take() else { return }; self.settler.replace(None); self.show_bubble(); let less = self.less.take();
        // until the service counted them out itself
        self.fewer(&less);
        call(h.method, h.params, move |r| { let m = mail(); for i in &h.ids { m.away.borrow_mut().remove(i); } m.asking.set(m.asking.get() + 1); if let Err(e) = r { m.say(&e); } m.refresh_soon(false); });
    }
    pub fn undoable(&self) -> bool { self.held.borrow().is_some() }
    pub fn undo(&self) {
        let Some(h) = self.held.take() else { return }; self.settler.replace(None); self.show_bubble(); self.less.take(); for i in &h.ids { self.away.borrow_mut().remove(i); }
        // back where it was, unless something else is shown by now
        if h.place == self.place() && !self.searching() && h.rows.is_some() { self.rows.replace(h.rows); self.anchor.set(h.ids[0]); self.chosen.replace(h.ids); self.list.scroll.set(h.scroll); self.asking.set(self.asking.get() + 1); self.chose(); }
        self.counted(); self.redraw_list(); self.refresh_soon(false);
    }
    /// Off the list now, and the message that moves into the place of the first is next. What cannot be undone has no text
    fn remove(&self, ids: Vec<i64>, method: &'static str, params: Value, text: Option<String>) {
        self.settle(); let set: HashSet<i64> = ids.iter().copied().collect(); let rows = self.listed(); let all = rows.clone().unwrap_or_default(); let first = all.iter().position(|m| set.contains(&id(m))); let waits = text.is_some();
        for m in all.iter().filter(|m| set.contains(&id(m)) && num(m, "seen") == 0) { *self.less.borrow_mut().entry(num(m, "mailbox")).or_default() += 1; } self.away.borrow_mut().extend(&ids); self.held.replace(Some(Held { method, params, ids, place: self.place(), rows, scroll: self.list.scroll.get(), text }));
        self.asking.set(self.asking.get() + 1); let left = self.here(all.to_vec()); let n = left.len(); self.rows.replace(Some(Rc::new(left))); self.chosen.borrow_mut().clear(); self.anchor.set(0);
        match first { Some(i) if n > 0 => { let i = i.min(n - 1); self.list.choose(i, false, false); self.list.reveal(i); } _ => { self.reader.notice(""); self.chose(); } }
        self.list.scroll_to(self.list.scroll.get()); self.counted(); self.redraw_list();
        if waits { self.news.replace(None); self.settler.replace(Some(after(UNDO, || mail().settle()))); self.show_bubble(); } else { self.settle(); }
    }
    /// to a mailbox, or to the one with a role when mailbox is 0
    pub fn move_to(&self, all: &[Rc<Value>], mailbox: i64, role: &str) {
        let boxes = self.boxes(); let leaves = ["trash", "junk"].contains(&role) || (!self.searching() && self.place().what != What::Flagged); let (mut ids, mut known, mut name) = (vec![], true, String::new());
        for m in all {
            let same = |b: &&Value| num(b, "account") == num(m, "account");
            // Gmail has no archive, there it is All Mail
            let to = boxes.iter().filter(same).find(|b| if mailbox != 0 { id(b) == mailbox } else { text(b, "role") == role }).or_else(|| boxes.iter().filter(same).find(|b| role == "archive" && text(b, "role") == "all"));
            known &= to.is_some(); if to.is_none_or(|b| id(b) != num(m, "mailbox")) { ids.push(id(m)); } if let Some(b) = to { name = name_of(b); }
        }
        if ids.is_empty() { return; } let p = if mailbox != 0 { json!({"ids": ids, "mailbox": mailbox}) } else { json!({"ids": ids, "role": role}) }; if !known || !leaves { return self.ask("move", p); }
        let t = if ids.len() > 1 { lf("%d messages moved to %@", &[&ids.len(), &name]) } else { lf("Moved to %@", &[&name]) }; self.remove(ids, "move", p, Some(t));
    }
    pub fn act(&self, what: &str) {
        let all = self.picked(); let ids: Vec<i64> = all.iter().map(|m| id(m)).collect(); if all.is_empty() { return; }
        if self.local() {
            if what != "trash" { return; }
            for i in ids { if self.place().what == What::Drafts { self.ask("delete_draft", json!({"id": i})); } else { call("unsend", json!({"id": i}), |r| { let m = mail(); if let Ok(d) = r && !d.is_null() { m.ask("save_draft", json!({"draft": d})); } m.refresh_soon(true); }); } } return;
        }
        let role = self.role_of(&all[0]);
        match what {
            "seen" | "flagged" => { let on = all.iter().any(|m| num(m, what) == 0); self.mark(&ids, what, on); self.reader.marked(&ids, what, on); self.ask("flag", json!({"ids": ids, "flag": what, "on": on})); }
            "reply" | "replyall" | "forward" => {
                if ids.len() != 1 { return; }
                // a message picked from its conversation is the one answered
                let which = if self.reader.message().is_some() { self.reader.wanted.get() } else { ids[0] };
                call("reply", json!({"id": which, "all": what == "replyall", "forward": what == "forward"}), |r| match r { Ok(d) => compose::open(d), Err(e) => mail().say(&e) });
            }
            "trash" if role == "trash" || role == "junk" => question(&self.desk.shown.get(), &if ids.len() > 1 { lf("Delete %d messages for good?", &[&ids.len()]) } else { l("Delete this message for good?").into() }, l("They are deleted from the mail server too. This cannot be undone."),
                &[(l("Cancel"), Kind::Plain), (l("Delete"), Kind::Danger)], move |i| if i == 1 { mail().remove(ids.clone(), "delete", json!({"ids": ids}), None); }),
            // moving it out of the junk is the same button
            _ => self.move_to(&all, 0, if what == "junk" && role == "junk" { "inbox" } else { what }),
        }
    }
    pub fn check(&self) { self.ask("check", json!({})); self.say(l("Checking for new mail")); }

    // --- what goes by itself

    pub fn empty(&self, role: &'static str, account: Option<i64>) {
        let n: i64 = self.boxes.borrow().iter().filter(|b| text(b, "role") == role && account.is_none_or(|a| num(b, "account") == a)).map(|b| num(b, "total")).sum(); if n == 0 { return; } let junk = role == "junk";
        let body = if n == 1 { l("One message is deleted for good, from the mail server too. This cannot be undone.").into() } else { lf("%d messages are deleted for good, from the mail server too. This cannot be undone.", &[&n]) };
        question(&self.desk.shown.get(), l(if junk { "Empty Junk?" } else { "Empty Trash?" }), &body, &[(l("Cancel"), Kind::Plain), (l(if junk { "Empty Junk" } else { "Empty Trash" }), Kind::Danger)], move |i| if i == 1 {
            // what still waits to go there goes first
            let m = mail(); m.settle(); let mut p = json!({"role": role}); if let Some(a) = account { p["account"] = a.into(); } m.ask("empty", p);
        });
    }
    pub fn junk_menu(&self) -> Menu {
        let menu = Menu::new(""); for (t, days) in [("Never", 0), ("After 7 Days", 7), ("After 30 Days", 30)] { menu.full(l(t), "", 0, move || (!mail().accounts().is_empty(), mail().junk_days.get() == days), move || mail().keep_junk(days)); } menu
    }
    fn keep_junk(&self, days: i64) {
        let set = move || call("mail_settings", json!({"junk_days": days}), move |r| match r { Ok(v) => { mail().junk_days.set(num(&v, "junk_days")); menu::refresh(); } Err(e) => mail().say(&e) });
        if days == 0 || days == self.junk_days.get() { return set(); }
        question(&self.desk.shown.get(), &lf("Delete junk after %d days?", &[&days]), &lf("From now on, everything that has been in Junk for more than %d days is deleted for good, from the mail server too.", &[&days]), &[(l("Cancel"), Kind::Plain), (l("Delete Old Junk"), Kind::Danger)], move |i| if i == 1 { set(); });
    }
    pub fn always_delete(&self) {
        let all = self.picked(); let [m] = &all[..] else { return }; let from = text(m, "address").to_string(); if from.is_empty() { return; } let mut p = json!({"field": "sender", "value": from, "act": "delete"});
        call("try_rule", p.clone(), move |r| {
            let n = match r { Ok(v) => num(&v, "count"), Err(e) => return mail().say(&e) }; let title = l("Always delete mail from this sender?"); let new = lf("New mail from %@ goes to Trash as soon as it arrives, without a notification.", &[&from]);
            let make = move |now: bool| { p["now"] = now.into(); call("add_rule", p, move |r| { let m = mail(); match r { Ok(_) => m.say(l("The rule is made. It is under Rules in the Mail menu.")), Err(e) => m.say(&e) } }) }; let on = mail().desk.shown.get();
            if n == 0 { question(&on, title, &new, &[(l("Cancel"), Kind::Plain), (l("Always Delete"), Kind::Danger)], move |i| if i == 1 { make(false); }); }
            else { question(&on, title, &format!("{new} {}", if n == 1 { l("One message in the inbox is from there now.").to_string() } else { lf("%d messages in the inbox are from there now.", &[&n]) }), &[(l("Cancel"), Kind::Plain), (l("Only New Mail"), Kind::Plain), (l(if n == 1 { "Delete It Too" } else { "Delete These Too" }), Kind::Danger)], move |i| if i > 0 { make(i == 2); }); }
        });
    }

    // --- menus

    fn move_menu(&self, all: &[Rc<Value>]) -> Menu {
        let menu = Menu::new(l("Move To")); let Some(m) = all.first() else { return menu };
        for b in self.boxes().iter().filter(|b| num(b, "account") == num(m, "account") && id(b) != num(m, "mailbox") && !["all", "flagged", "drafts"].contains(&text(b, "role"))) { let to = id(b); menu.item(&name_of(b), move || { let m = mail(); m.move_to(&m.picked(), to, ""); }); } menu
    }
    pub fn menu_to_move(&self) -> Menu { self.move_menu(&self.picked()) }
    pub fn menu(&self) -> Menu {
        let menu = Menu::new(""); let all = self.picked(); let act = |t: &'static str, what: &'static str| menu.item(l(t), move || mail().act(what));
        if self.local() { menu.item(l("Edit"), || { let m = mail(); if let Some(i) = m.list.current() { m.open(i); } }); act(if self.place().what == What::Drafts { "Delete Draft" } else { "Do Not Send" }, "trash"); return menu; }
        let unread = all.iter().any(|m| num(m, "seen") == 0); let bare = all.iter().any(|m| num(m, "flagged") == 0); let junk = all.first().is_some_and(|m| self.role_of(m) == "junk");
        if all.len() == 1 { act("Reply", "reply"); act("Reply All", "replyall"); act("Forward", "forward"); menu.line(); }
        act(if unread { "Mark as Read" } else { "Mark as Unread" }, "seen"); act(if bare { "Flag" } else { "Unflag" }, "flagged"); menu.line(); act("Archive", "archive"); act(if junk { "Not Junk" } else { "Move to Junk" }, "junk"); act("Move to Trash", "trash"); menu.sub(l("Move To"), &self.move_menu(&all));
        if all.len() == 1 { menu.line(); menu.item(l("Always Delete From This Sender…"), || mail().always_delete()); menu.item(l("New Rule From This Message…"), rules::from_message); } menu
    }

    // --- short news at the bottom

    pub fn show_bubble(&self) { let v = self.bubble.shown.get(); v.hide(self.news.borrow().is_none() && self.sent.get().0 == 0 && self.held.borrow().is_none()); v.redraw(); menu::refresh(); }
    /// The text, and what the button beside it does
    pub fn bubble_text(&self) -> (String, Option<(&'static str, fn())>) {
        if let Some(t) = &*self.news.borrow() { return (t.clone(), None); } let (i, until) = self.sent.get(); let left = (until - now()).ceil();
        // a message on its way can only be stopped here, so it comes first
        if i == 0 && let Some(h) = &*self.held.borrow() { return (h.text.clone().unwrap_or_default(), Some((l("Undo"), || mail().undo()))); }
        if left > 0. { (lf("Sending in %d seconds", &[&(left as i64)]), Some((l("Cancel"), || { let m = mail(); m.take_back(m.sent.get().0); }))) } else { (l("Sending").into(), None) }
    }
    pub fn say(&self, s: &str) { self.news.replace(Some(s.into())); self.quieter.replace(Some(after(5., || { let m = mail(); m.news.replace(None); m.show_bubble(); }))); self.show_bubble(); }
    pub fn sending(&self, i: i64, until: f64) { self.sent.set((i, until)); self.tick(); }
    fn tick(&self) { let (i, until) = self.sent.get(); if i == 0 || now() >= until { self.sent.set((0, 0.)); self.clock.replace(None); } else { self.clock.replace(Some(after(0.25, || mail().tick()))); } self.show_bubble(); }
    pub fn take_back(&self, i: i64) { if i == self.sent.get().0 { self.sent.set((0, 0.)); } self.show_bubble(); call("unsend", json!({"id": i}), |r| { let m = mail(); match r { Ok(d) => compose::open(d), Err(e) => m.say(&e) } m.refresh_soon(true); }); }

    pub fn smart_places(&self) -> Vec<Place> {
        let p = |t: &'static str, what, role: &str, glyph: &str| Place { title: l(t).into(), what, role: role.into(), mailbox: 0, glyph: glyph.into() };
        let mut all = vec![p(if self.accounts().len() > 1 { "All Inboxes" } else { "Inbox" }, What::Role, "inbox", "inbox"), p("Flagged", What::Flagged, "", "flag"), p("Drafts", What::Drafts, "", "drafts"), p("Sent", What::Role, "sent", "sent")]; if self.waiting() > 0 { all.push(p("Outbox", What::Outbox, "", "outbox")); } all
    }
}
fn inbox() -> Place { Place { title: l("Inbox").into(), role: "inbox".into(), glyph: "inbox".into(), ..Place::default() } }
pub fn name_of(b: &Value) -> String {
    match text(b, "role") { "inbox" => l("Inbox"), "sent" => l("Sent"), "drafts" => l("Drafts"), "archive" => l("Archive"), "junk" => l("Junk"), "trash" => l("Trash"), "all" => l("All Mail"), "flagged" => l("Flagged"), _ => text(b, "name").rsplit('/').next().unwrap_or("") }.into()
}
/// How many folders shown above hold this one, and what is left of its name below the last of them
pub fn depth(b: &Value, all: &[Value]) -> (usize, String) {
    let parts: Vec<&str> = text(b, "name").split('/').collect(); let (mut depth, mut from) = (0, 0);
    for i in 1..parts.len() { let path = parts[..i].join("/"); if all.iter().any(|m| num(m, "account") == num(b, "account") && text(m, "role").is_empty() && text(m, "name") == path) { depth += 1; from = i; } } (depth, parts[from..].join("/"))
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test] fn folders() { let b = |n: &str| json!({"account": 1, "name": n, "role": ""}); let all = [b("Work"), b("Work/A/B"), b("Lone/C")]; assert_eq!(depth(&all[0], &all), (0, "Work".into())); assert_eq!(depth(&all[1], &all), (1, "A/B".into())); assert_eq!(depth(&all[2], &all), (0, "Lone/C".into())); }
}
