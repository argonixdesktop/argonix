// The notifications, through a helper that stays to hear the answers
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{HERE, RUN, hold, log};
use std::io::{BufRead, BufReader, Write};
use std::process::{Child, Command, Stdio};
use std::sync::{Arc, Mutex};

type Heard = Arc<dyn Fn(&str, &str, &str) + Send + Sync>;
pub struct Herald { child: Mutex<Option<Child>>, heard: Heard }
impl Herald {
    /// `heard` gets the key of a notification, what was done with it, and what was written into it.
    pub fn new(heard: Heard) -> Herald { Herald { child: Mutex::new(None), heard } }
    pub fn say(&self, key: &str, title: &str, body: &str, actions: &str) {
        let line = [key, actions, title, body].map(|t| t.chars().map(|c| if c.is_control() { ' ' } else { c }).collect::<String>()).join("\t") + "\n";
        let mut c = hold(&self.child);
        for _ in 0..2 {
            if !c.as_mut().is_some_and(|c| matches!(c.try_wait(), Ok(None))) {
                let app = |n: &str| HERE.join(format!("../Applications/{n}.app"));
                match Command::new(HERE.join("argonix-mail-notify")).arg(app("Mail")).arg(app("Calendar")).stdin(Stdio::piped()).stdout(Stdio::piped()).spawn() {
                    Ok(mut p) => {
                        let (out, heard) = (p.stdout.take(), self.heard.clone());
                        std::thread::spawn(move || for l in out.into_iter().flat_map(|o| BufReader::new(o).split(b'\n')).map_while(Result::ok) {
                            let l = String::from_utf8_lossy(&l).into_owned(); let mut f = l.splitn(3, '\t');
                            heard(f.next().unwrap_or(""), f.next().unwrap_or(""), &f.next().unwrap_or("").replace("\\n", "\n"));
                        });
                        *c = Some(p);
                    }
                    Err(e) => { log(&format!("no notifications: {e}")); *c = None; continue; }
                }
            }
            if let Some(i) = c.as_mut().and_then(|c| c.stdin.as_mut()) && i.write_all(line.as_bytes()).and_then(|()| i.flush()).is_ok() { return; }
            if let Some(mut p) = c.take() { let _ = p.kill(); let _ = p.wait(); }
        }
    }
}

/// Opens Mail or Calendar on the display of now: the compositor may have started again since this program did.
pub fn open_app(name: &str, arguments: &[String]) {
    let mut c = Command::new(HERE.join(format!("../Applications/{name}.app/Contents/MacOS/{name}")));
    for l in std::fs::read_to_string(RUN.join("argon/display")).unwrap_or_default().lines() { if let Some((k, v)) = l.trim().split_once('=').filter(|(k, v)| !k.is_empty() && !v.is_empty()) { c.env(k, v.trim_matches(['\'', '"'])); } }
    match crate::assistant::apart(c.args(arguments).stdin(Stdio::null()).stdout(Stdio::null())).spawn() { Ok(mut p) => { std::thread::spawn(move || p.wait()); } Err(e) => log(&format!("{name} does not open: {e}")) }
}
