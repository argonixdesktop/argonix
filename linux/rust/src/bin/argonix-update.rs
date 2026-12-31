// argonix-update - the newest packages of CachyOS, Arch and Argonix, for Software Update in Settings
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::update::{HERE, auto, Res, Value, browsers, look, packages, gone, put, read, run, step, time, write};
use argonix::{arguments, fail, is_root};
use serde_json::{Map, json};
use std::fs::TryLockError;

const USAGE: &str = "argonix-update - the newest packages of CachyOS, Arch and Argonix, for Software Update in Settings
usage: argonix-update check      looks what there is. Changes nothing of the system
       argonix-update start      install, on its own in the background
       argonix-update browser add|remove chrome|firefox   from who makes it. browser wanted: the one chosen while installing
       argonix-update install    loads all of it, looks whether the desktop still runs with it, then puts it on
       argonix-update auto on|off   whether what a look finds is installed by itself, when the computer is plugged in
What was found is in /var/lib/argonix/update/state, how far it is in /run/argonix-update, both JSON that everybody may read.
/etc/argonix/update says where the packages of Argonix come from:
    source=URL       a folder with the repository argon on the web, or a git repository: ssh://... Without it they come from
                     Argonix's own place on GitHub, and with source=none from nowhere
    branch=updates   for git
/etc/argonix/update-key is this computer's own key for git, one that may only read";

/// install, but as a service: it goes on when Settings is closed or the desktop ends, and a shutdown waits for it, see finish_first.
/// Nobody waits for one that came by itself, so it only gets what the programs of people leave.
fn start(by_itself: bool) -> i32 {
    let mut a = vec!["--quiet", "--collect", "--unit=argonix-update-install", "--description=Installs updates", "--property=KillMode=mixed", "--property=TimeoutStopSec=20min"];
    if by_itself { a.extend(["--slice=argonixupdate.slice", "--property=Nice=10", "--property=IOSchedulingClass=idle"]); }
    a.extend(["/usr/lib/argonix/bin/argonix-update", "install"]);
    match run("systemd-run", &a) {
        Ok(s) => { if !s.ok() { eprintln!("{}", s.error()); } s.code.unwrap_or(1) }
        Err(e) => { eprintln!("{e}"); 1 }
    }
}

fn automatic(on: bool) -> i32 {
    let done = if on { put(auto::AUTO, "", 0o644) } else { gone(auto::AUTO) };
    if let Err(e) = done { eprintln!("{e}"); return 1; }
    // what is there already does not wait for the next look
    if on { let _ = run("systemctl", &["--no-block", "start", "argonix-update.service"]); }
    0
}

/// The state after an install. An earlier update may still wait for more than this one needs.
fn after(had: &Value, boot: &str, new: bool, need: Option<&str>, soon: bool, sessions: impl FnOnce() -> Vec<String>) -> Value {
    let was = &had["after"]; let was = if was["boot"] == boot { was.clone() } else { Value::Null };
    // a restart that waits stays one, but whether it should be soon is as of now
    let mut after = match need { Some(n) if was["need"] != "restart" => json!({ "need": n, "boot": boot, "sessions": sessions(), "time": time(), "soon": soon }), _ => was };
    if soon && after["need"] == "restart" { after["soon"] = json!(true); }
    json!({ "checked": time(), "packages": [], "installed": if new { json!(time()) } else { had["installed"].clone() }, "after": after })
}
fn work(verb: &str, had: &Value) -> Res<Value> {
    let boot = read("/proc/sys/kernel/random/boot_id")?; let boot = boot.trim();
    if verb == "check" {
        let (found, _, without) = packages::check()?; let found: Vec<Value> = found.iter().map(|p| p.json()).collect();
        let mut s = json!({ "checked": time(), "packages": found, "without": u8::from(without), "installed": had["installed"], "after": had["after"] });
        if !found.is_empty() && auto::wanted() && let Some(why) = auto::held() { s["held"] = json!(why); }
        // that a restart may go wrong stays true until an install went well, or it was tried
        if had["trouble"] == "hook" && had["boot"] == boot { s["trouble"] = json!("hook"); s["boot"] = json!(boot); }
        return Ok(s);
    }
    let new = packages::install()?;
    Ok(after(had, boot, !new.is_empty(), if new.is_empty() { None } else { look::afterwards(&new) }, look::soon(), look::sessions))
}

fn main() {
    let args = arguments(USAGE); let args: Vec<&str> = args.iter().map(String::as_str).collect();
    let browser = match args[..] {
        ["check" | "install" | "start"] => None,
        ["auto", "on" | "off"] => None,
        ["browser", "wanted"] => Some(("wanted", "")),
        ["browser", what @ ("add" | "remove"), b] if browsers::known(b).is_some() => Some((what, b)),
        _ => fail(USAGE, 2),
    };
    if !is_root() { fail("Only an administrator can do that.", 1); }
    if args[0] == "start" { std::process::exit(start(false)); }
    if args[0] == "auto" { std::process::exit(automatic(args[1] == "on")); }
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
        if t.kind == "hook" { s["boot"] = json!(read("/proc/sys/kernel/random/boot_id").unwrap_or_default().trim()); s["packages"] = json!([]); }
        let _ = write(&state, &s); let _ = step("trouble", None, json!({ "kind": t.kind }));
        std::process::exit(1);
    }
    if args[0] == "check" && auto::wanted() {
        let s: Value = read(&state).ok().and_then(|t| serde_json::from_str(&t).ok()).unwrap_or(Value::Null);
        drop(lock); // the install takes it
        if s["held"].is_null() && s["packages"].as_array().is_some_and(|p| !p.is_empty()) { std::process::exit(start(true)); }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn what_waits() {
        let none = || vec!["2".to_string()]; let had = json!({ "installed": 5, "after": { "need": "restart", "boot": "a" } });
        assert_eq!(after(&had, "a", true, Some("logout"), false, none)["after"]["need"], "restart");
        assert_eq!(after(&had, "a", true, Some("restart"), true, none)["after"]["soon"], true);
        assert_eq!(after(&had, "b", true, Some("logout"), false, none)["after"]["need"], "logout");
        let out = json!({ "after": { "need": "logout", "boot": "a", "sessions": ["1"] } });
        assert_eq!(after(&out, "a", true, None, false, none)["after"], out["after"]);
        assert_eq!(after(&out, "a", true, Some("restart"), false, none)["after"]["need"], "restart");
        assert_eq!(after(&had, "b", true, None, false, none)["after"], Value::Null);
        assert_eq!(after(&had, "a", false, None, false, none)["installed"], 5);
        assert_eq!(after(&json!({}), "a", true, Some("restart"), false, none)["after"]["sessions"], json!(["2"]));
    }
}
