// The mail of one person: fetched, kept searchable, sent, and announced
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// It runs in the session whether Mail is open or not. Mail, Lookout and other programs of the same person talk to it
// through $XDG_RUNTIME_DIR/argonix-mail.sock: a line of JSON {"id": 1, "method": "search", "params": {"query": "x"}}
// is answered with {"id": 1, "result": ...} or {"id": 1, "error": "..."}. After "subscribe" lines {"event": ...} come too
use crate::assistant::HOME;
use std::path::PathBuf;
use std::sync::{Condvar, LazyLock, Mutex};
use std::time::Duration;

pub mod accounts;
pub mod compose;
pub mod herald;
pub mod html;
pub mod imap;
pub mod message;
pub mod post;
pub mod rules;
pub mod service;
pub mod smtp;
pub mod store;
pub mod worker;

pub use crate::assistant::{HERE, RUN, hold, log, now};
fn place(variable: &str, usual: &str) -> PathBuf { std::env::var_os(variable).filter(|v| !v.is_empty()).map_or_else(|| HOME.join(usual), PathBuf::from).join("argonix/mail") }
pub static DATA: LazyLock<PathBuf> = LazyLock::new(|| place("XDG_DATA_HOME", ".local/share"));
pub static KEYS: LazyLock<PathBuf> = LazyLock::new(|| place("XDG_CONFIG_HOME", ".config"));
pub fn socket_path() -> PathBuf { RUN.join("argonix-mail.sock") }

/// Why something was not done.
#[derive(Debug, Clone, PartialEq)]
pub enum No {
    /// Told to the person who asked, in words they can use
    Refused(String),
    /// The server does not take the name or the password
    Password,
    /// It could not prove that it is the right server
    Stranger,
    /// The server is there and says no to this one thing
    Server(String),
    /// The line broke, or there is none
    Line(String),
    /// Something of our own is wrong
    Broken(String),
}
pub type Res<T> = Result<T, No>;
pub fn refused<T>(t: impl Into<String>) -> Res<T> { Err(No::Refused(t.into())) }
impl std::fmt::Display for No {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        match self { No::Refused(t) | No::Server(t) | No::Line(t) | No::Broken(t) => f.write_str(t), No::Password => f.write_str("the password is not accepted"), No::Stranger => f.write_str("the server could not prove who it is") }
    }
}
impl From<std::io::Error> for No { fn from(e: std::io::Error) -> Self { No::Line(e.to_string()) } }
impl From<rusqlite::Error> for No { fn from(e: rusqlite::Error) -> Self { No::Broken(format!("the store: {e}")) } }

/// Wakes somebody who waits. Rung before they wait, they do not wait at all.
#[derive(Default)]
pub struct Bell { rung: Mutex<bool>, up: Condvar }
impl Bell {
    pub fn ring(&self) { *hold(&self.rung) = true; self.up.notify_all(); }
    pub fn clear(&self) { *hold(&self.rung) = false; }
    pub fn wait(&self, d: Duration) -> bool {
        let g = hold(&self.rung); if *g { return true; }
        *self.up.wait_timeout_while(g, d, |r| !*r).unwrap_or_else(std::sync::PoisonError::into_inner).0
    }
}
