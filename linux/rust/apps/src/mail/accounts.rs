// Setting up accounts and changing them
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use crate::model::mail;
use argonix_apps::{client::call, kit::{Rect, Size, l, lf, open_url, paint::*, rect, soon, view::*, window::{Kind, Window, question}}, words::text};
use objc2::runtime::AnyObject;
use serde_json::{Value, json};
use std::{cell::{Cell, OnceCell, RefCell}, rc::Rc};

#[derive(Clone, Copy, Default, PartialEq)] enum Page { #[default] List, Choose, Form, Edit, Password }
const NAME: usize = 0; const ADDRESS: usize = 1; const SECRET: usize = 2; const LOGIN: usize = 3; const IMAP: usize = 4; const IMAP_PORT: usize = 5; const SMTP: usize = 6; const SMTP_PORT: usize = 7;
#[derive(Default)] struct Accounts { shown: Shown, window: OnceCell<Window>, fields: OnceCell<[Field; 8]>, sign: OnceCell<Area>, page: Cell<Page>, provider: RefCell<String>, error: RefCell<String>, account: RefCell<Value>, manual: Cell<bool>, busy: Cell<bool> }
thread_local! { static ONE: OnceCell<Rc<Accounts>> = const { OnceCell::new() }; }
fn made() -> Option<Rc<Accounts>> { ONE.with(|o| o.get().cloned()) }
fn one() -> Rc<Accounts> {
    if let Some(a) = made() { return a; } let a = Rc::new(Accounts::default()); let v = PaneView::new(rect(0., 0., 540., 540.), a.clone()); a.shown.set(&v);
    let hints = [l("Your name, as others see it"), l("name@example.com"), "", l("Usually the email address"), "imap.example.com", "993", "smtp.example.com", "465"]; let _ = a.fields.set(std::array::from_fn(|i| { let f = Field::new(hints[i], &v, i == SECRET); f.hide(true); f })); let s = Area::new(&v, 13., Size { w: 0., h: 0. }); s.hide(true); let _ = a.sign.set(s);
    let size = Size { w: 540., h: 540. }; let _ = a.window.set(Window::new(l("Accounts"), size, size, 0., false, &v)); ONE.with(|o| { let _ = o.set(a.clone()); }); a
}
pub fn open() { show(if mail().accounts().is_empty() { Page::Choose } else { Page::List }, None); }
pub fn add() { show(Page::Choose, None); }
pub fn fix(a: &Value) { show(Page::Password, Some(a)); }
pub fn changed() { if let Some(a) = made() { a.shown.get().redraw(); } }
fn show(p: Page, account: Option<&Value>) { let a = one(); if let Some(k) = account { a.provider.replace(provider_of(k).into()); a.account.replace(k.clone()); } a.window().front(); a.go(p); }
fn provider_of(a: &Value) -> &'static str { match text(a, "provider") { "Gmail" => "gmail", "iCloud" => "icloud", _ => "other" } }
fn full_name() -> String { unsafe { let p = libc::getpwuid(libc::getuid()); if p.is_null() || (*p).pw_gecos.is_null() { return String::new(); } std::ffi::CStr::from_ptr((*p).pw_gecos).to_string_lossy().split(',').next().unwrap_or("").trim().into() } }
type Answer = Result<Value, String>;

impl Accounts {
    fn window(&self) -> &Window { self.window.get().expect("made with a window") }
    fn f(&self, i: usize) -> &Field { &self.fields.get().expect("made with fields")[i] }
    fn sign(&self) -> &Area { self.sign.get().expect("made with a signature") }
    fn is(&self, p: &str) -> bool { *self.provider.borrow() == p }
    fn fail(&self, s: &str) { self.busy.set(false); self.error.replace(s.into()); self.shown.get().redraw(); }
    fn wait(&self) { self.busy.set(true); self.error.take(); self.shown.get().redraw(); }
    fn rows(&self) -> &'static [usize] { match self.page.get() { Page::Form if self.manual.get() => &[NAME, ADDRESS, SECRET, LOGIN, IMAP, IMAP_PORT, SMTP, SMTP_PORT], Page::Form => &[NAME, ADDRESS, SECRET], Page::Edit => &[NAME], Page::Password => &[SECRET], _ => &[] } }
    fn rect_of(&self, k: usize) -> Rect {
        // a port stands beside its server
        const AT: [usize; 8] = [0, 1, 2, 3, 4, 4, 5, 5]; let w = self.shown.get().bounds().w; let top = if self.page.get() == Page::Form && self.is("other") { 110. } else if self.page.get() == Page::Edit { 112. } else { 214. }; let y = top + AT[k] as f64 * 42.;
        match k { IMAP | SMTP => rect(150., y, w - 266., 32.), IMAP_PORT | SMTP_PORT => rect(w - 108., y, 68., 32.), _ => rect(150., y, w - 190., 32.) }
    }
    fn place(&self) {
        let v = self.shown.get(); let rows = self.rows(); for i in 0..8 { let f = self.f(i); let k = rows.iter().position(|r| *r == i); f.hide(k.is_none()); f.colour(v.dark()); if let Some(k) = k { f.place(self.rect_of(k).inset(10., 6.)); } } self.sign().colour(v.dark()); self.sign().hide(self.page.get() != Page::Edit); self.sign().place(rect(156., 160., v.bounds().w - 202., 100.)); v.redraw();
    }
    fn go(&self, p: Page) {
        self.page.set(p); self.error.take(); self.busy.set(false); if p == Page::Form || p == Page::Password { self.manual.set(false); for i in 0..8 { self.f(i).set(&if i == NAME && p == Page::Form { full_name() } else { String::new() }); } }
        if p == Page::Edit { let a = self.account.borrow().clone(); self.f(NAME).set(text(&a, "name")); self.sign().set(text(&a, "signature")); } self.place(); let v = self.shown.get();
        match p { Page::Form => v.focus(&self.f(if self.f(NAME).text().is_empty() { NAME } else { ADDRESS }).0), Page::Password => v.focus(&self.f(SECRET).0), Page::Edit => v.focus(&self.f(NAME).0), _ => v.focus(v.object()) }
    }
    fn finished(&self) { self.f(SECRET).set(""); self.window().close(); mail().window().front(); }
    fn ended(r: Answer) { let a = one(); match r { Ok(_) => a.finished(), Err(e) => a.fail(&e) } }
    fn sign_in(&self) {
        let t = |i: usize| self.f(i).text(); let port = |i: usize, usual: i64| t(i).trim().parse::<i64>().ok().filter(|p| *p > 0).unwrap_or(usual); if self.busy.get() { return; } let v = self.shown.get(); v.focus(v.object()); let (address, secret) = (t(ADDRESS).trim().to_string(), t(SECRET)); let domain = address.rsplit('@').next().unwrap_or("").to_lowercase();
        if !address.contains('@') || secret.is_empty() { return self.fail(l("Fill in the email address and the password.")); } let mut p = json!({"address": address, "password": secret, "name": t(NAME)});
        if self.manual.get() {
            if t(IMAP).is_empty() || t(SMTP).is_empty() { return self.fail(l("Fill in both servers. Your provider's help pages name them.")); } p["imap_host"] = t(IMAP).into(); p["imap_port"] = port(IMAP_PORT, 993).into(); p["smtp_host"] = t(SMTP).into(); p["smtp_port"] = port(SMTP_PORT, 465).into(); if !t(LOGIN).is_empty() { p["login"] = t(LOGIN).into(); }
        } else if self.is("gmail") && domain != "gmail.com" && domain != "googlemail.com" {
            // an address of a company or school that is kept at Google
            for (k, x) in [("imap_host", json!("imap.gmail.com")), ("imap_port", json!(993)), ("smtp_host", json!("smtp.gmail.com")), ("smtp_port", json!(465)), ("provider", json!("Gmail")), ("password", json!(secret.replace(' ', "")))] { p[k] = x; }
        }
        self.wait(); if !p["imap_host"].is_null() { return call("add_account", p, Self::ended); }
        call("discover", json!({"address": address}), move |r| match r { Err(e) => one().fail(&e), Ok(Value::Null) => { let a = one(); a.manual.set(true); a.place(); a.fail(l("The servers of this address could not be found. Fill them in here.")); } Ok(_) => call("add_account", p, Self::ended) });
    }
    fn save_password(&self) { let s = self.f(SECRET).text(); if self.busy.get() || s.is_empty() { return; } self.wait(); call("set_password", json!({"account": self.account.borrow()["id"], "password": s}), Self::ended); }
    fn listed(r: Answer) { let a = one(); match r { Ok(_) => a.go(Page::List), Err(e) => a.fail(&e) } }
    fn save_edit(&self) { let v = self.shown.get(); v.focus(v.object()); call("edit_account", json!({"account": self.account.borrow()["id"], "name": self.f(NAME).text(), "signature": self.sign().text()}), Self::listed); }
    fn remove(&self) { let i = self.account.borrow()["id"].clone(); question(&self.shown.get(), l("Remove this account?"), l("Its mail is taken off this computer. Everything stays on the server of the provider."), &[(l("Cancel"), Kind::Plain), (l("Remove"), Kind::Danger)], move |k| if k == 1 { call("remove_account", json!({"account": i}), Self::listed); }); }
    fn enter(&self) { match self.page.get() { Page::Form => self.sign_in(), Page::Password => self.save_password(), Page::Edit => self.save_edit(), _ => {} } }

    fn form(&self, _v: &PaneView) {
        let names = ["Name", "Email", "Password", "User name", "Incoming mail", "", "Outgoing mail", ""];
        for (k, f) in self.rows().iter().enumerate() { let r = self.rect_of(k); entry(r); let n = if *f == SECRET && !self.is("other") { "App password" } else { names[*f] }; if !n.is_empty() { put_right(l(n), 140., r.y + 8., plain(13., soft())); } }
    }
}
/// The box around a field
pub fn entry(r: Rect) { fill_rounded(r.inset(-1., -1.), 8., shade(0.12)); fill_rounded(r, 7., either(0xffffff, 0x2c2c2e)); }
pub fn card(v: &PaneView, r: Rect) { fill_rounded(r.inset(-1., -1.), 12., shade(0.07)); fill_rounded(r, 11., either(0xffffff, 0x2c2c2e)); if v.over(r) { fill_rounded(r, 11., shade(0.035)); } }
fn tile(name: &str, c: u32, r: Rect) { fill_rounded(r, r.w * 0.26, fixed(c)); glyph(name, r.inset(r.w * 0.22, r.w * 0.22), WHITE, 1.5); }
fn mark(p: &str) -> (&'static str, u32) { match p { "gmail" => ("mail", 0xd9544a), "icloud" => ("cloud", 0x3d8be0), _ => ("at", 0x6b7280) } }
impl Pane for Accounts {
    fn focusable(&self) -> bool { true }
    fn resized(&self, _v: &PaneView) { if self.sign.get().is_some() { self.place(); } }
    fn looks(&self, _v: &PaneView) { if self.sign.get().is_some() { self.place(); } }
    fn draw(&self, v: &PaneView, _d: Rect) {
        let b = v.bounds(); let (w, h) = (b.w, b.h); let page = self.page.get(); let account = self.account.borrow().clone(); let error = self.error.borrow().clone(); fill(b, either(0xf5f5f7, 0x1f1f21)); let go = |p: Page| move || one().go(p);
        put_middle(match page { Page::List => l("Accounts"), Page::Choose | Page::Form => l("Add an Account"), Page::Edit => text(&account, "address"), Page::Password => l("Enter the Password") }, w / 2., 17., bold(14., ink()));
        match page {
            Page::List => {
                let mut y = 66.;
                for a in mail().accounts().iter() {
                    let r = rect(28., y, w - 56., 60.); let (state, p) = (text(a, "state"), text(a, "provider")); let locked = state == "password"; card(v, r); let (g, c) = mark(provider_of(a)); tile(g, c, rect(42., y + 12., 36., 36.)); put(text(a, "address"), 92., y + 12., w - 180., medium(13.5, ink()));
                    put(if locked { l("The password is not accepted any more") } else if state == "offline" { l("No connection") } else if !p.is_empty() { p } else { text(a, "imap_host") }, 92., y + 32., w - 180., plain(12., if locked { RED } else { soft() })); glyph("next", rect(w - 58., y + 22., 16., 16.), soft(), 1.5);
                    let a = a.clone(); v.hit(r, None, move || { let o = one(); o.account.replace(a.clone()); o.go(Page::Edit); }); y += 70.;
                }
                v.button(l("Add an Account"), 28., y + 6., true, Some(go(Page::Choose)));
            }
            Page::Choose => for (i, (key, name, about)) in [("gmail", "Gmail", l("With an app password from your Google account")), ("icloud", "iCloud", l("With an app-specific password from your Apple account")), ("other", l("Another Provider"), l("Mail finds the servers, or you fill them in"))].into_iter().enumerate() {
                let y = 74. + i as f64 * 84.; let r = rect(28., y, w - 56., 72.); card(v, r); let (g, c) = mark(key); tile(g, c, rect(44., y + 15., 42., 42.)); put(name, 102., y + 17., w - 180., medium(15., ink())); put(about, 102., y + 39., w - 180., plain(12.5, soft())); glyph("next", rect(w - 58., y + 28., 16., 16.), soft(), 1.5); v.hit(r, None, move || { let o = one(); o.provider.replace(key.into()); o.go(Page::Form); });
            },
            Page::Form | Page::Password => {
                let (google, apple) = (self.is("gmail"), self.is("icloud"));
                if google || apple {
                    fill_rounded(rect(28., 62., w - 56., 134.), 11., shade(0.05));
                    put_lines(l(if google { "Google wants a password that is only for this app, not the one you sign in with.\n1.  Two-step verification has to be on in your Google account.\n2.  Create an app password there, name it Mail, and paste its 16 letters below." } else { "Apple wants a password that is only for this app, not the one you sign in with.\n1.  Two-factor authentication has to be on in your Apple account.\n2.  Under Sign-In and Security create an app-specific password and paste it below." }), rect(44., 74., w - 88., 76.), plain(12.5, ink()), true);
                    v.button(l(if google { "Open Google App Passwords" } else { "Open Your Apple Account" }), 44., 156., false, Some(move || { open_url(if google { "https://myaccount.google.com/apppasswords" } else { "https://account.apple.com/account/manage" }); }));
                } else if page == Page::Password { put_lines(&lf("The password of %@ is not accepted any more. Enter the new one.", &[&text(&account, "address")]), rect(28., 100., w - 56., 80.), plain(13., ink()), true); }
                else { put_lines(l("The connection to your provider is always encrypted, and the password is kept encrypted on this computer."), rect(40., 62., w - 80., 40.), plain(12.5, soft()), true); }
                self.form(v); let y = self.rect_of(self.rows().len() - 1).bottom() + 14.;
                if !error.is_empty() { put_lines(&error, rect(150., y, w - 190., 54.), plain(12.5, RED), true); } else if page == Page::Form && !self.manual.get() && self.is("other") { put(l("Enter the servers by hand"), 150., y, w - 190., plain(12.5, ACCENT)); v.hit(rect(150., y - 3., 200., 22.), None, || { let o = one(); o.manual.set(true); o.place(); }); }
                let t = l(if self.busy.get() { "Signing In" } else if page == Page::Form { "Sign In" } else { "Save" }); v.button(t, w - 28. - PaneView::button_width(t), h - 46., true, (!self.busy.get()).then_some(|| one().enter())); if page == Page::Form { v.button(l("Back"), 28., h - 46., false, Some(go(Page::Choose))); }
            }
            Page::Edit => {
                self.form(v); put_right(l("Signature"), 140., 166., plain(13., soft())); entry(rect(150., 154., w - 190., 112.)); let x = 150. + v.button(l("Change Password"), 150., 286., false, Some(|| { let o = one(); let p = provider_of(&o.account.borrow()); o.provider.replace(p.into()); o.go(Page::Password); })) + 8.; v.button(l("Remove Account"), x, 286., false, Some(|| one().remove()));
                if !error.is_empty() { put_lines(&error, rect(150., 328., w - 190., 54.), plain(12.5, RED), true); } v.button(l("Save"), w - 28. - PaneView::button_width(l("Save")), h - 46., true, Some(|| one().enter())); v.button(l("Back"), 28., h - 46., false, Some(go(Page::List)));
            }
        }
    }
    fn down(&self, v: &PaneView, e: Event) { if v.click(e.at) { return; } if e.at.y < BAND { return v.drag_window(); } for (k, f) in self.rows().iter().enumerate() { if self.rect_of(k).has(e.at) { v.focus(&self.f(*f).0); } } }
    fn command(&self, _v: &PaneView, f: &AnyObject, what: &str) -> bool {
        let at = self.rows().iter().position(|k| self.f(*k).is(f)).unwrap_or(0);
        match what { "insertNewline:" => soon(|| one().enter()), "insertTab:" | "insertBacktab:" => { let back = what == "insertBacktab:"; soon(move || { let o = one(); let (v, r) = (o.shown.get(), o.rows()); if o.page.get() == Page::Edit { v.focus(&o.sign().text); } else if !r.is_empty() { v.focus(&o.f(r[(at + if back { r.len() - 1 } else { 1 }) % r.len()]).0); } }); } _ => return false } true
    }
}
