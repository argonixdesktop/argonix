// argonix-update - the newest packages of CachyOS, Arch and Argonix, for Software Update in Settings
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::update::{HERE, Res, Value, browsers, look, packages, read, run, step, time, write};
use argonix::{arguments, fail, is_root};
use serde_json::{Map, json};
use std::fs::TryLockError;

const USAGE: &str = "argonix-update - the newest packages of CachyOS, Arch and Argonix, for Software Update in Settings
usage: argonix-update check      looks what there is. Changes nothing of the system
       argonix-update start      install, on its own in the background
       argonix-update browser add|remove chrome|firefox   from who makes it. browser wanted: the one chosen while installing
       argonix-update install    loads all of it, looks whether the desktop still runs with it, then puts it on
What was found is in /var/lib/argonix/update/state, how far it is in /run/argonix-update, both JSON that everybody may read.
/etc/argonix/update says where the packages of Argonix come from:
    source=URL       a folder with the repository argon on the web, or a git repository: ssh://... Without it they come from
                     Argonix's own place on GitHub, and with source=none from nowhere
    branch=updates   for git
/etc/argonix/update-key is this computer's own key for git, one that may only read";

/// install, but as a service: it goes on when Settings is closed or the desktop ends.
fn start() -> i32 {
    match run("systemd-run", &["--quiet", "--collect", "--unit=argonix-update-install", "--description=Installs updates", "/usr/lib/argonix/bin/argonix-update", "install"]) {
        Ok(s) => { if !s.ok() { eprintln!("{}", s.error()); } s.code.unwrap_or(1) }
        Err(e) => { eprintln!("{e}"); 1 }
    }
}

/// The state after an install. An earlier update may still wait for more than this one needs.
fn after(had: &Value, boot: &str, new: bool, need: Option<&str>, sessions: impl FnOnce() -> Vec<String>) -> Value {
    let was = &had["after"]; let was = if was["boot"] == boot { was.clone() } else { Value::Null };
    let after = match need { Some(n) if was["need"] != "restart" => json!({ "need": n, "boot": boot, "sessions": sessions(), "time": time() }), _ => was };
    json!({ "checked": time(), "packages": [], "installed": if new { json!(time()) } else { had["installed"].clone() }, "after": after })
}
fn work(verb: &str, had: &Value) -> Res<Value> {
    if verb == "check" {
        let (found, _, without) = packages::check()?; let found: Vec<Value> = found.iter().map(|p| p.json()).collect();
        return Ok(json!({ "checked": time(), "packages": found, "without": u8::from(without), "installed": had["installed"], "after": had["after"] }));
    }
    let new = packages::install()?; let boot = read("/proc/sys/kernel/random/boot_id")?;
    Ok(after(had, boot.trim(), !new.is_empty(), if new.is_empty() { None } else { look::afterwards(&new) }, look::sessions))
}

fn main() {
    let args = arguments(USAGE); let args: Vec<&str> = args.iter().map(String::as_str).collect();
    let browser = match args[..] {
        ["check" | "install" | "start"] => None,
        ["browser", "wanted"] => Some(("wanted", "")),
        ["browser", what @ ("add" | "remove"), b] if browsers::known(b).is_some() => Some((what, b)),
        _ => fail(USAGE, 2),
    };
    if !is_root() { fail("Only an administrator can do that.", 1); }
    if args[0] == "start" { std::process::exit(start()); }
    // SAFETY: only sets a number, and there is one thread yet
    unsafe { libc::umask(0o022) };
    let lock = std::fs::create_dir_all(HERE).and_then(|()| std::fs::File::create("/run/argonix-update.lock")).unwrap_or_else(|e| fail(&format!("failed {e}"), 1));
    match lock.try_lock() {
        Ok(()) => (),
        Err(TryLockError::WouldBlock) if browser.is_none() => fail("busy", 3),
        Err(_) => if let Err(e) = lock.lock() { fail(&format!("failed {e}"), 1) },
    }
    if let Some((what, b)) = browser { std::process::exit(browsers::browser(what, b)); }
    let state = format!("{HERE}/state");
    let had: Value = read(&state).ok().and_then(|t| serde_json::from_str(&t).ok()).filter(Value::is_object).unwrap_or(Value::Object(Map::new()));
    let done = work(args[0], &had).and_then(|s| { write(&state, &s)?; step("done", None, Value::Null)?; Ok(()) });
    if let Err(t) = done {
        eprintln!("{t}");
        let mut s = had; s["trouble"] = json!(t.kind); s["tried"] = json!(time());
        let _ = write(&state, &s); let _ = step("trouble", None, json!({ "kind": t.kind }));
        std::process::exit(1);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn what_waits() {
        let none = || vec!["2".to_string()]; let had = json!({ "installed": 5, "after": { "need": "restart", "boot": "a" } });
        assert_eq!(after(&had, "a", true, Some("logout"), none)["after"]["need"], "restart");
        assert_eq!(after(&had, "b", true, Some("logout"), none)["after"]["need"], "logout");
        assert_eq!(after(&had, "b", true, None, none)["after"], Value::Null);
        assert_eq!(after(&had, "a", false, None, none)["installed"], 5);
        assert_eq!(after(&json!({}), "a", true, Some("restart"), none)["after"]["sessions"], json!(["2"]));
    }
}
