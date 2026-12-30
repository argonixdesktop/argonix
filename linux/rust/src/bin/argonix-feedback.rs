// argonix-feedback - problems and ideas that people write down in the Feedback window, on their way to the project's page on GitHub
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::{Run, arguments, fail, random, say, tail};
use serde_json::{Value, json};
use std::fs::{self, DirBuilder, OpenOptions};
use std::io::{Read, Write};
use std::os::unix::fs::{DirBuilderExt, OpenOptionsExt};
use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

const USAGE: &str = "argonix-feedback - problems and ideas on their way to the project's page on GitHub
usage: argonix-feedback send problem|idea   the words come on standard input. Says \"kept\", or the page to open where this computer cannot report by itself
       argonix-feedback about               what is sent along about this computer
       argonix-feedback list                what was sent from here and what became of it, as JSON
       argonix-feedback trouble SINCE       freezes, crashes and errors of the hardware in the system's log since that second, as JSON
       argonix-feedback post [--now]        puts on GitHub what was kept and, once a day or with --now, what trouble there was. The same
                                            trouble again is a comment to the first report
A computer with the file /etc/argonix/feedback-helper reports by itself: its person needs no account. The token in
/etc/argonix/feedback-token may write issues and nothing else. As long as it is missing, everything waits";
const REPOSITORY: &str = "argonixdesktop/argonix";
const LONGEST: usize = 6000;
// in a day. More than that is no person writing
const A_DAY: usize = 20;

type Answer<T> = Result<T, String>;

fn home() -> PathBuf { std::env::var_os("HOME").map(PathBuf::from).filter(|h| h.is_absolute()).unwrap_or_else(|| fail("There is no home folder.", 1)) }
fn folder(name: &str) -> Answer<PathBuf> {
    let d = home().join(".local/share/argonix").join(name);
    DirBuilder::new().recursive(true).mode(0o700).create(&d).map_err(|e| e.to_string())?; Ok(d)
}
/// All of it or nothing, also when the power goes
fn store(to: &Path, text: &str) -> Answer<()> {
    let part = to.with_extension("part");
    let write = || -> std::io::Result<()> {
        let mut f = OpenOptions::new().write(true).create(true).truncate(true).mode(0o600).open(&part)?;
        f.write_all(text.as_bytes())?; f.sync_all()?; fs::rename(&part, to)
    };
    write().map_err(|e| e.to_string())
}
fn now() -> u64 { SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_secs()) }
/// Names of files here, and words of a command on another computer
fn good_id(id: &str) -> bool { (8..=40).contains(&id.len()) && id.bytes().all(|c| c.is_ascii_hexdigit() || c == b'-') && !id.starts_with('-') }

/// What a person wrote, without what cannot be seen, and not longer than anybody writes
fn clean(text: &str) -> String {
    text.chars().filter(|c| *c == '\n' || !(c.is_control() || matches!(c, '\u{200b}'..='\u{200f}' | '\u{202a}'..='\u{202e}' | '\u{2060}'..='\u{2069}' | '\u{feff}'))).take(LONGEST).collect::<String>().trim().to_string()
}
fn title(text: &str) -> String {
    let line = text.lines().map(str::trim).find(|l| !l.is_empty()).unwrap_or("");
    if line.chars().count() <= 72 { return line.into(); }
    let cut: String = line.chars().take(70).collect();
    format!("{}…", cut.rsplit_once(' ').map_or(cut.as_str(), |(a, _)| a))
}
/// Words are words there too: they call nobody, close nothing, and load no pictures
fn plain(text: &str) -> String {
    text.chars().fold(String::new(), |mut s, c| { match c { '<' => s.push_str("&lt;"), '&' => s.push_str("&amp;"), '@' | '#' => { s.push(c); s.push('\u{200b}') } '[' | ']' | '`' | '!' => { s.push('\\'); s.push(c) } _ => s.push(c) } s })
}

fn line_of(path: &str) -> String { fs::read_to_string(path).unwrap_or_default().trim().to_string() }
fn about() -> String {
    let version = fs::read_to_string("/usr/lib/argonix/System/Library/CoreServices/SystemVersion.plist").ok()
        .and_then(|t| Some(t.split_once("ProductUserVisibleVersion</key>")?.1.split_once("<string>")?.1.split_once('<')?.0.to_string())).unwrap_or_else(|| "?".into());
    let named = |v: String| if v.is_empty() || v.contains("O.E.M") || v.starts_with("Default") || v.starts_with("System") { String::new() } else { v };
    let dmi = |n: &str| named(line_of(&format!("/sys/class/dmi/id/{n}")));
    let model = [dmi("product_name"), dmi("board_name")].into_iter().find(|v| !v.is_empty()).unwrap_or_else(|| "?".into());
    let cpu = fs::read_to_string("/proc/cpuinfo").unwrap_or_default().lines().find(|l| l.starts_with("model name")).and_then(|l| l.split_once(": ")).map_or("?".into(), |(_, v)| v.to_string());
    let memory = fs::read_to_string("/proc/meminfo").unwrap_or_default().split_whitespace().nth(1).and_then(|k| k.parse::<f64>().ok()).map_or(0., |k| k / 1048576.);
    let mut cards: Vec<String> = Run::new("lspci").args(["-mm"]).seconds(5).done().map(|s| s.text()).unwrap_or_default().lines()
        .filter(|l| ["\"VGA", "\"3D", "\"Display"].iter().any(|k| l.contains(k))).filter_map(|l| { let p: Vec<&str> = l.split('"').collect(); Some(format!("{} {}", p.get(3)?, p.get(5)?)) }).collect();
    if cards.is_empty() { cards.push("?".into()); }
    format!("Argonix {version}\nComputer: {model}\nProcessor: {cpu}\nGraphics: {}\nMemory: {memory:.0} GB\nKernel: {}", cards.join(", "), line_of("/proc/sys/kernel/osrelease"))
}

fn encoded(t: &str) -> String { t.bytes().fold(String::new(), |mut s, b| { if b.is_ascii_alphanumeric() || b"-._~".contains(&b) { s.push(b as char) } else { s.push_str(&format!("%{b:02X}")) } s }) }
fn body(v: &Value) -> String {
    // the lines about the computer were made on another one: nothing in them is markup either
    let about: String = clean(v["about"].as_str().unwrap_or("")).replace('`', "'").chars().take(1200).collect();
    format!("{}\n\n```\n{about}\n```\n*Sent with Feedback in Argonix*", plain(&clean(v["text"].as_str().unwrap_or(""))))
}

fn send(kind: &str) -> Answer<()> {
    if !["problem", "idea"].contains(&kind) { return Err(USAGE.into()); }
    let mut text = String::new(); std::io::stdin().take(1 << 20).read_to_string(&mut text).map_err(|e| e.to_string())?;
    let text = clean(&text);
    if text.is_empty() { return Err("There is nothing written.".into()); }
    let v = json!({ "kind": kind, "text": text, "when": now(), "about": about() });
    if !Path::new("/etc/argonix/feedback-helper").exists() {
        // an address that is too long is not opened
        let mut short = v.clone(); short["text"] = text.chars().take(1500).collect::<String>().into();
        say(&format!("https://github.com/{REPOSITORY}/issues/new?title={}&body={}", encoded(&title(&text)), encoded(&body(&short)))); return Ok(());
    }
    let id = format!("{:x}-{}", now(), random::<4>().map_err(|e| e.to_string())?.iter().map(|b| format!("{b:02x}")).collect::<String>());
    store(&folder("feedback")?.join(format!("{id}.json")), &v.to_string())?; say("kept");
    // at once when it can. Otherwise the clock tries again
    let _ = Run::session("systemctl").args(["--user", "start", "--no-block", "argonix-feedback.service"]).seconds(5).done(); Ok(())
}
/// Those written here, the newest first
fn all() -> Answer<Vec<Value>> {
    let mut l: Vec<Value> = fs::read_dir(folder("feedback")?).map_err(|e| e.to_string())?.flatten().filter_map(|e| {
        let p = e.path(); let id = p.file_name()?.to_str()?.strip_suffix(".json")?.to_string();
        if !good_id(&id) { return None; }
        let mut v: Value = serde_json::from_str(&fs::read_to_string(&p).ok()?).ok()?;
        v["id"] = id.into(); v["number"] = line_of(p.with_extension("done").to_str()?).parse::<u64>().unwrap_or(0).into(); Some(v)
    }).collect();
    l.sort_by_key(|v| std::cmp::Reverse(v["when"].as_u64())); Ok(l)
}
/// What a line of the kernel is about, None when it is nothing to tell anybody
fn trouble_of(line: &str) -> Option<&'static str> {
    let l = line.to_ascii_lowercase(); let has = |w: &[&str]| w.iter().any(|w| l.contains(w));
    if has(&["gpu lockup", "gpu hang", "gpu reset", "nvrm: xid", "failed testing ib"]) || (l.contains("ring") && has(&["stalled for more", "timeout, signaled"])) { return Some("The graphics chip hung"); }
    if has(&["out of memory: killed process", "oom-kill:"]) { return Some("The memory ran out"); }
    if has(&["kernel panic", "soft lockup", "hard lockup", "bug: ", "oops: ", "blocked for more than", "general protection fault"]) { return Some("The system's core had an error"); }
    if has(&["i/o error, dev ", "failed command: ", "btrfs error", "ext4-fs error", "critical medium error"]) { return Some("The disk had an error"); }
    if has(&["critical temperature", "temperature above threshold"]) { return Some("The computer got too hot"); }
    None
}
fn journal(args: &[&str]) -> Answer<Vec<Value>> {
    let s = Run::new("journalctl").args(["-q", "--no-pager", "-o", "json"]).args(args).seconds(30).done().map_err(|e| e.to_string())?;
    // one line for each entry. An empty answer is no failure, though it ends like one
    Ok(s.text().lines().filter_map(|l| serde_json::from_str(l).ok()).collect())
}
fn short(line: &str) -> String { clean(line).chars().take(240).collect() }
/// The same thing again is counted and not told anew
fn add(found: &mut Vec<Value>, when: u64, what: &str, line: &str) {
    match found.iter_mut().find(|f| f["what"] == what) {
        Some(f) => { f["times"] = (f["times"].as_u64().unwrap_or(1) + 1).into(); if let Some(l) = f["lines"].as_array_mut().filter(|l| l.len() < 25) { l.push(line.into()); } }
        None => found.push(json!({ "when": when, "what": what, "times": 1, "lines": [line] })),
    }
}
/// Of the log since then: only the kernel's own words and the names of functions, nothing a program or a person wrote
fn trouble(since: u64) -> Answer<Value> {
    // the kernel always says something at the start: nothing at all means that this person may not read the log
    if journal(&["-n", "1", "--output-fields=MESSAGE", "_TRANSPORT=kernel"])?.is_empty() { return Err("The system's log cannot be read here.".into()); }
    let until = now(); let mut found: Vec<Value> = vec![];
    let crash = "MESSAGE_ID=fc2e22bc6ee647b6b90729ab34a250b1";
    for e in journal(&["--since", &format!("@{since}"), "--until", &format!("@{until}"), "--output-fields=MESSAGE,COREDUMP_EXE,COREDUMP_SIGNAL_NAME,COREDUMP_COMM", "_TRANSPORT=kernel", "+", crash])? {
        let when = e["__REALTIME_TIMESTAMP"].as_str().and_then(|t| t.parse::<u64>().ok()).unwrap_or(0) / 1_000_000;
        // the second that ends one look is where the next one starts
        if when < since || when >= until { continue; }
        let text = e["MESSAGE"].as_str().unwrap_or("");
        if let Some(name) = e["COREDUMP_EXE"].as_str().or(e["COREDUMP_COMM"].as_str()) {
            let name: String = clean(name.rsplit('/').next().unwrap_or(name)).chars().take(60).collect();
            let at = text.lines().map(str::trim).filter(|l| l.starts_with('#')).take(12).collect::<Vec<_>>().join("\n");
            add(&mut found, when, &format!("{name} crashed"), &format!("{}\n{}", clean(e["COREDUMP_SIGNAL_NAME"].as_str().unwrap_or("")), clean(&at)));
        } else if let Some(what) = trouble_of(text) { add(&mut found, when, what, &short(text)); }
    }
    // a start since then: did the one before end as it should? The log says so when it is closed
    let started = fs::read_to_string("/proc/stat").unwrap_or_default().lines().find_map(|l| l.strip_prefix("btime ")?.parse::<u64>().ok()).unwrap_or(0);
    if started + 120 >= since {
        let s = Run::new("journalctl").args(["-q", "--no-pager", "--list-boots", "-o", "json"]).seconds(30).done().map_err(|e| e.to_string())?;
        let boots: Vec<Value> = serde_json::from_slice(&s.out).unwrap_or_default();
        for pair in boots.windows(2) {
            let begun = pair[1]["first_entry"].as_u64().unwrap_or(0) / 1_000_000;
            let (Some(id), true) = (pair[0]["boot_id"].as_str(), begun >= since && begun < until) else { continue };
            if journal(&["-b", id, "-n", "1", "MESSAGE_ID=d93fb3c9c24d451a97cea615ce59c00b"])?.is_empty() {
                let last = pair[0]["last_entry"].as_u64().unwrap_or(0) / 1_000_000;
                let mut lines = vec![format!("started again {} minutes later. The last the kernel said:", begun.saturating_sub(last) / 60)];
                lines.extend(journal(&["-b", id, "-n", "8", "--output-fields=MESSAGE", "_TRANSPORT=kernel"])?.iter().map(|e| short(e["MESSAGE"].as_str().unwrap_or(""))));
                add(&mut found, last, "It froze, lost power or was switched off by its button", &lines.join("\n"));
            }
        }
    }
    Ok(json!({ "until": until, "about": about(), "found": found }))
}

/// Asks GitHub to make something, and says the number in its answer
fn github(token: &str, what: &str, content: &Value, number: &str) -> Answer<u64> {
    let file = folder("feedback-sent")?.join("issue.part"); store(&file, &content.to_string())?;
    // the token goes by standard input: the arguments of a program can be read by others
    let conf = format!("header = \"Authorization: Bearer {token}\"\n");
    // a stand-in for GitHub, only ever on this computer
    let test = std::env::var("ARGONIX_FEEDBACK_TEST").ok().filter(|u| u.starts_with("http://127.0.0.1:"));
    let s = Run::new("curl").args(["-q", "-sS", "--proto", if test.is_some() { "=http" } else { "=https" }, "--max-time", "30", "-K", "-", "-H", "Accept: application/vnd.github+json", "-H", "X-GitHub-Api-Version: 2022-11-28", "-A", "argonix-feedback", "--data-binary"])
        .args([format!("@{}", file.display()), format!("{}/repos/{REPOSITORY}/{what}", test.as_deref().unwrap_or("https://api.github.com").trim_end_matches('/'))]).input(conf.as_bytes()).seconds(40).done().map_err(|e| e.to_string())?;
    let _ = fs::remove_file(&file);
    if !s.ok() { return Err(tail(&s.error(), 200).to_string()); }
    let said: Value = serde_json::from_slice(&s.out).map_err(|_| "GitHub said something unexpected.".to_string())?;
    said[number].as_u64().ok_or_else(|| format!("GitHub refused it: {}", said["message"].as_str().unwrap_or("?")))
}
fn publish(token: &str, v: &Value) -> Answer<u64> {
    let text = clean(v["text"].as_str().unwrap_or("")); let problem = v["kind"] == "problem";
    let issue = json!({ "title": plain(&title(&text)).replace(['\\', '\u{200b}'], "").replace("&lt;", "<").replace("&amp;", "&"), "body": body(v), "labels": [if problem { "bug" } else { "enhancement" }] });
    github(token, "issues", &issue, "number")
}
/// Everybody can read it there: no addresses of networks and devices, whatever the kernel wrote
fn hidden(line: &str) -> String {
    // a home folder has the person's name in it
    let mut parts = line.split("/home/"); let mut line = parts.next().unwrap_or("").to_string();
    for p in parts { line += "/home/(name)"; line += p.find(|c: char| c == '/' || c.is_whitespace() || c == ')').map_or("", |i| &p[i..]); }
    line.split_inclusive([' ', ',', '(', ')', '=']).map(|w| {
        let t = w.trim_end_matches([' ', ',', '(', ')', '=', '.', ':']);
        let mac = t.len() == 17 && t.split(':').count() == 6 && t.bytes().all(|c| c.is_ascii_hexdigit() || c == b':');
        if mac || t.split('/').next().is_some_and(|a| a.parse::<std::net::Ipv4Addr>().is_ok() || a.len() > 6 && a.parse::<std::net::Ipv6Addr>().is_ok()) { w.replacen(t, "(address)", 1) } else { w.to_string() }
    }).collect()
}
/// What a report of trouble says. Nobody wrote it, and nothing in it is markup
fn report(f: &Value, about: &str) -> String {
    let when = Run::new("date").args(["-u".to_string(), format!("-d@{}", f["when"].as_u64().unwrap_or(0)), "+%F %H:%M UTC".into()]).seconds(5).done().map(|s| s.text().trim().to_string()).unwrap_or_default();
    let lines: String = f["lines"].as_array().into_iter().flatten().filter_map(Value::as_str).flat_map(str::lines).map(|l| hidden(l).replace('`', "'") + "\n").collect::<String>().chars().take(8000).collect();
    format!("{when}, {} in the log.\n\n```\n{}\n```\n\n```\n{}\n```\n*Reported by the computer itself*", match f["times"].as_u64() { Some(n) if n > 1 => format!("{n} messages"), _ => "once".into() }, lines.trim_end(), about.replace('`', "'"))
}
fn post(at_once: bool) -> Answer<()> {
    let token = line_of("/etc/argonix/feedback-token");
    if token.is_empty() { return Err("There is no token in /etc/argonix/feedback-token.".into()); }
    if !token.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'_') { return Err("What is in /etc/argonix/feedback-token is no token.".into()); }
    // one at a time: the window and the clock may both ask for it
    let sent = folder("feedback-sent")?; let lock = OpenOptions::new().write(true).create(true).truncate(false).mode(0o600).open(sent.join("lock")).map_err(|e| e.to_string())?;
    lock.lock().map_err(|e| e.to_string())?;
    let today = fs::read_dir(folder("feedback")?).map_err(|e| e.to_string())?.flatten().filter(|e| e.path().extension().is_some_and(|x| x == "done") && e.metadata().and_then(|m| m.modified()).is_ok_and(|t| t.elapsed().is_ok_and(|a| a.as_secs() < 86400))).count();
    for v in all()?.iter().rev().filter(|v| v["number"] == 0).take(A_DAY.saturating_sub(today)) {
        let number = publish(&token, v)?;
        store(&folder("feedback")?.join(format!("{}.done", v["id"].as_str().unwrap_or(""))), &number.to_string())?; say(&number.to_string());
    }
    let mark = sent.join("trouble-until"); let known_in = sent.join("trouble-known");
    // the first time the day before counts
    let since = line_of(mark.to_str().unwrap_or("")).parse::<u64>().unwrap_or_else(|_| now() - 86400);
    if !at_once && now().saturating_sub(since) < 23 * 3600 { return Ok(()); }
    let t = trouble(since)?; let mut known: Value = fs::read_to_string(&known_in).ok().and_then(|k| serde_json::from_str(&k).ok()).filter(Value::is_object).unwrap_or(json!({}));
    for f in t["found"].as_array().into_iter().flatten().take(8) {
        let what = f["what"].as_str().unwrap_or("?"); let text = report(f, t["about"].as_str().unwrap_or(""));
        // noted one by one: when the network goes in the middle, what is there already is not told twice
        if known[what]["until"].as_u64().is_some_and(|u| f["when"].as_u64().unwrap_or(0) < u) { continue; }
        let number = match known[what]["number"].as_u64() {
            Some(n) => { github(&token, &format!("issues/{n}/comments"), &json!({ "body": format!("Again: {text}") }), "id")?; n }
            None => github(&token, "issues", &json!({ "title": what, "body": text, "labels": ["bug"] }), "number")?,
        };
        known[what] = json!({ "number": number, "until": t["until"] }); store(&known_in, &known.to_string())?; say(&format!("{number} {what}"));
    }
    store(&mark, &t["until"].to_string())
}

fn main() {
    let a = arguments(USAGE);
    let r = match a.iter().map(String::as_str).collect::<Vec<_>>()[..] {
        ["send", kind] => send(kind),
        ["about"] => { say(&about()); Ok(()) }
        ["list"] => all().map(|l| say(&Value::from(l).to_string())),
        ["trouble", since] => since.parse().map_err(|_| USAGE.to_string()).and_then(trouble).map(|v| say(&v.to_string())),
        ["post"] => post(false),
        ["post", "--now"] => post(true),
        _ => fail(USAGE, 2),
    };
    if let Err(e) = r { fail(&e, 1) }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn words_stay_words() {
        assert_eq!(plain("@you #12 <img> ![a](b)"), "@\u{200b}you #\u{200b}12 &lt;img> \\!\\[a\\](b)");
        assert_eq!(clean(" a\u{202e}b\r\n\u{7}c "), "ab\nc");
        assert_eq!(clean(&"x".repeat(9000)).len(), LONGEST);
        assert!(!body(&json!({ "text": "x", "about": "a\n```\n@you" })).contains("\n```\n@you"));
    }
    #[test]
    fn trouble_is_told_from_news() {
        assert_eq!(trouble_of("radeon 0000:01:00.0: ring 0 stalled for more than 10083msec"), Some("The graphics chip hung"));
        assert_eq!(trouble_of("I/O error, dev sda, sector 5 op 0x0"), Some("The disk had an error"));
        assert_eq!(trouble_of("Out of memory: Killed process 5 (chrome)"), Some("The memory ran out"));
        for l in ["[drm] ring test on 0 succeeded in 3 usecs", "[drm] radeon kernel modesetting enabled.", "wlp3s0: associated", "ACPI: bus type drm_connector registered", "Bluetooth: Core ver 2.22"] { assert_eq!(trouble_of(l), None); }
        let mut f = vec![]; for _ in 0..40 { add(&mut f, 1, "x", "y"); }
        assert!(f.len() == 1 && f[0]["times"] == 40 && f[0]["lines"].as_array().unwrap().len() == 25);
    }
    #[test]
    fn titles_end_at_a_word() {
        assert_eq!(title("\n  The Dock is gone \nsince today"), "The Dock is gone");
        let t = title(&"word ".repeat(40)); assert!(t.ends_with("word…") && t.chars().count() <= 72);
    }
    #[test]
    fn names_are_checked() {
        assert!(good_id("695400aa-01020304") && !good_id("../../etc/x") && !good_id("a; reboot") && !good_id("-aaaaaaaaa"));
        assert_eq!(hidden("a 10.0.0.7: b f0:7b:65:00:58:77 (try 1/3) ring 0 at 0000:01:00.0"), "a (address): b (address) (try 1/3) ring 0 at 0000:01:00.0");
        assert_eq!(hidden("#2 0x0 n/a (/home/sam/bin/x + 0x1) /home/sam"), "#2 0x0 n/a (/home/(name)/bin/x + 0x1) /home/(name)");
        assert_eq!(encoded("a b&ü"), "a%20b%26%C3%BC");
    }
}
