// The packages: where they come from, what there is, and putting them on
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::*;
use regex_lite::Regex;
use std::collections::HashMap;
use std::io::{BufRead, BufReader};
use std::os::unix::fs::MetadataExt;
use std::process::Stdio;

const CONF: &str = "/etc/argonix/update";
const KEY: &str = "/etc/argonix/update-key";
const HOSTS: &str = "/etc/argonix/update-hosts";

/// Where the packages of Argonix are when nobody says otherwise: a branch of its repository, see scripts/publish.sh.
const PUBLIC: &str = "https://raw.githubusercontent.com/argonixdesktop/argonix/updates";

/// Who names the commit that branch is at. PUBLIC itself is kept by GitHub for five minutes, each file for itself: right after
/// something was published the list of packages came with the signature of the one before.
const NEWEST: &str = "https://github.com/argonixdesktop/argonix/info/refs?service=git-upload-pack";
const COMMITS: &str = "https://raw.githubusercontent.com/argonixdesktop/argonix/";

/// The commit of the branch updates in what git's own way of asking gives back.
fn newest(refs: &str) -> Option<&str> {
    refs.lines().filter_map(|l| l.trim_end().strip_suffix(" refs/heads/updates")).filter_map(|l| l.get(l.len().checked_sub(40)?..))
        .find(|c| c.bytes().all(|b| b.is_ascii_hexdigit()))
}
/// The public place at its newest commit, where nothing changes any more. Without an answer the branch.
fn public() -> String {
    let s = tool("curl").seconds(20).args(["-fsSL", "--proto", "=https", "--tlsv1.2", "--connect-timeout", "10", "-m", "15", NEWEST]).done();
    match s { Ok(s) if s.ok() => newest(&s.text()).map(|c| format!("{COMMITS}{c}")), _ => None }.unwrap_or_else(|| PUBLIC.into())
}

/// Where the packages of Argonix come from: the address, and the branch for git.
fn settings(text: &str) -> (String, String) {
    let (mut source, mut branch) = (String::new(), "updates".to_string());
    for (k, v) in text.lines().map(str::trim).filter(|l| !l.starts_with('#')).filter_map(|l| l.split_once('=')) {
        match k.trim() { "source" => source = v.trim().into(), "branch" => branch = v.trim().into(), _ => () }
    }
    if source.is_empty() { source = PUBLIC.into(); }
    (source, branch)
}
/// Whether it is one word after one of these beginnings.
fn address(at: &str, kinds: &[&str]) -> bool { kinds.iter().any(|k| at.strip_prefix(k).is_some_and(|r| !r.is_empty() && !r.contains(char::is_whitespace))) }
fn good_branch(b: &str) -> bool { !b.is_empty() && !b.starts_with('-') && b.chars().all(|c| c.is_ascii_alphanumeric() || "_./-".contains(c)) }

/// The address of Argonix's own packages for pacman. Nothing with source=none. Their signatures are what counts, not the way.
pub fn ours() -> Res<Option<String>> {
    let (at, branch) = settings(&read(CONF).unwrap_or_default());
    if at == "none" { return Ok(None); }
    if at.trim_end_matches('/') == PUBLIC { return Ok(Some(public())); }
    if address(&at, &["https://", "http://"]) { return Ok(Some(at.trim_end_matches('/').into())); }
    if !address(&at, &["ssh://", "file://"]) || !good_branch(&branch) { return Err(Trouble::new("source", format!("not an address: {at}"))); }
    let d = format!("{HERE}/argonix");
    let ssh = format!("ssh -F none -i {KEY} -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=15 -o StrictHostKeyChecking=yes -o UserKnownHostsFile={HOSTS}");
    let git = |a: &[&str]| -> Res<()> {
        let s = tool("git").env("GIT_SSH_COMMAND", &ssh).env("GIT_TERMINAL_PROMPT", "0").env("GIT_CONFIG_NOSYSTEM", "1").seconds(1800)
            .args(["-c", "core.hooksPath=/dev/null", "-c", "core.compression=0", "-c", "core.bigFileThreshold=1m", "-C", &d]).args(a).done()?;
        if s.ok() { Ok(()) } else { Err(Trouble::new("source", tail(&s.error(), 400))) }
    };
    if !Path::new(&d).join(".git").is_dir() { gone(&d)?; std::fs::create_dir_all(&d)?; git(&["init", "-q"])?; }
    git(&["fetch", "-q", "--depth", "1", "--no-tags", &at, &format!("+refs/heads/{branch}:refs/heads/new")])?;
    git(&["checkout", "-q", "-f", "--detach", "refs/heads/new"])?;
    git(&["clean", "-qfdx"])?;
    git(&["reflog", "expire", "--expire=now", "--all"])?;
    git(&["gc", "-q", "--prune=now"])?;
    Ok(Some(format!("file://{d}")))
}

/// pacman's own settings with Argonix before all others, so nobody else's package can take the name of one of ours.
fn configured(text: &str, at: Option<&str>) -> String {
    let (mut out, mut skip, mut at) = (String::new(), false, at);
    for l in text.split_inclusive('\n') {
        if l.starts_with('[') {
            skip = l.trim_end() == "[argon]";
            if !skip && !l.starts_with("[options]") && let Some(a) = at.take() { out += &format!("[argon]\nSigLevel = Required DatabaseRequired\nServer = {a}\n\n"); }
        }
        if !skip { out += l; }
    }
    out
}
pub fn config(at: Option<&str>) -> Res<String> {
    let p = format!("{HERE}/pacman.conf");
    put(&p, &configured(&read("/etc/pacman.conf")?, at), 0o644)?;
    Ok(p)
}

/// What pacman's words mean.
pub fn why(text: &str) -> Trouble {
    let t = tail(text, 3000); let l = t.to_lowercase(); let has = |w: &[&str]| w.iter().any(|w| l.contains(w));
    let kind = if has(&["could not resolve host", "failed to synchronize", "failed retrieving", "connection timed out", "connection refused", "network is unreachable", "failed to connect", "failed to retrieve"]) { "offline" }
        else if has(&["not enough free disk space", "no space left"]) { "space" }
        else if has(&["conflict", "could not satisfy", "breaks dependency", "exists in filesystem"]) { "conflict" }
        else if has(&["unable to lock database"]) { "busy" }
        else { "failed" };
    Trouble::new(kind, t)
}

/// One package to come. FILE, SUM and BROWSER are only there for a browser.
#[derive(Clone, Debug, PartialEq)]
pub struct Package { pub repo: String, pub name: String, pub version: String, pub had: Option<String>, pub size: u64, pub deb: Option<browsers::Deb> }
impl Package {
    pub fn json(&self) -> Value {
        let mut v = json!({ "repo": self.repo, "name": self.name, "version": self.version, "had": self.had, "size": self.size });
        if let Some(d) = &self.deb { v["browser"] = json!(d.browser); v["file"] = json!(d.file); v["sum"] = json!(d.sum); }
        v
    }
}
fn listing(said: &str, had: &str) -> Option<Vec<Package>> {
    let had: HashMap<&str, &str> = had.lines().filter_map(|l| l.split_once(' ')).collect();
    said.lines().filter_map(|l| l.strip_prefix('@')).map(|l| {
        let w: Vec<&str> = l.split(' ').collect(); let [repo, name, version, size] = w[..] else { return None };
        Some(Package { repo: repo.into(), name: name.into(), version: version.into(), had: had.get(name).map(|v| v.to_string()), size: size.parse().ok()?, deb: None })
    }).collect()
}
/// What an update would bring.
fn listed(c: &str, db: &[&str]) -> Res<Vec<Package>> {
    let s = run("pacman", &[&["--config", c], db, &["-Su", "--print", "--noconfirm", "--print-format", "@%r %n %v %s"]].concat())?;
    if !s.ok() { return Err(why(&s.error())); }
    listing(&s.text(), &run("pacman", &["-Q"])?.text()).ok_or_else(|| Trouble::new("failed", "pacman's list is not understood"))
}

/// Looks what there is, and gives back pacman's settings for it too, and whether Argonix's own packages had to be left out.
pub fn check() -> Res<(Vec<Package>, String, bool)> {
    step("check", None, Value::Null)?;
    let at = ours()?; let mut without = false; let mut c = config(at.as_deref())?; let d = format!("{HERE}/db"); std::fs::create_dir_all(format!("{d}/sync"))?;
    // lists of its own: with new ones in pacman's place the next program somebody installs would not fit the rest
    let local = format!("{d}/local");
    if !Path::new(&local).is_symlink() { std::os::unix::fs::symlink("/var/lib/pacman/local", &local)?; }
    gone(format!("{d}/db.lck"))?; // argonix-update runs once at a time
    gone(format!("{d}/sync/browsers.db"))?;
    let sync = |c: &str| run("pacman", &["--config", c, "--dbpath", &d, "--logfile", "/dev/null", "-Sy", "--noconfirm"]);
    let s = sync(&c)?;
    if !s.ok() {
        // the public place is out of reach, or being filled right now: that keeps nobody from the updates of the system
        if !at.as_deref().is_some_and(|a| a.starts_with(COMMITS)) { return Err(why(&s.error())); }
        eprintln!("Argonix's own packages are left out this time: {}", tail(&s.error(), 400));
        without = true; c = config(None)?; let s = sync(&c)?;
        if !s.ok() { return Err(why(&s.error())); }
    }
    let mut all = listed(&c, &["--dbpath", &d])?; all.extend(browsers::newer());
    Ok((all, c, without))
}

/// How many bytes can still be written at a place.
fn room(at: &str) -> io::Result<u64> {
    let p = std::ffi::CString::new(at)?;
    // SAFETY: a struct of numbers may be all zeros, and p ends with a zero
    let s = unsafe { let mut s: libc::statvfs = std::mem::zeroed(); if libc::statvfs(p.as_ptr(), &mut s) != 0 { return Err(io::Error::last_os_error()); } s };
    Ok(s.f_bavail.saturating_mul(s.f_frsize))
}

/// Loads all of it, looks whether the desktop still runs with it, then puts it on. Gives back the names of what is new.
pub fn install() -> Res<Vec<String>> {
    if read("/proc/cmdline").unwrap_or_default().contains("argonix_snapshot=") { return Err(Trouble::new("snapshot", "")); }
    let (mut what, c, _) = check()?;
    if what.is_empty() { return Ok(vec![]); }
    let total = what.iter().map(|p| p.size).sum::<u64>().max(1);
    std::fs::create_dir_all(CACHE)?;
    if room(CACHE)? < total.saturating_mul(4).saturating_add(1 << 30) { return Err(Trouble::new("space", "")); }
    // 1. everything is loaded, with the lists the check made, nothing is changed
    let own = format!("{HERE}/db"); let db = ["--dbpath", &own, "--logfile", "/dev/null"];
    step("load", Some(0.), json!({ "size": total }))?;
    let mut first = 0;
    if what.iter().any(|p| p.deb.is_some()) {
        let lost = browsers::make_ready(&what)?;
        what.retain(|p| !lost.contains(p)); first = what.iter().filter(|p| p.deb.is_some()).map(|p| p.size).sum();
    }
    let done = load_and_put_on(&what, &c, &db, first, total);
    // the folder with the browsers was for this one time
    for f in [format!("{HERE}/browsers"), "/var/lib/pacman/sync/browsers.db".into(), format!("{own}/sync/browsers.db")] { let _ = gone(f); }
    done
}
fn load_and_put_on(what: &[Package], c: &str, db: &[&str], first: u64, total: u64) -> Res<Vec<String>> {
    if what.is_empty() { return Ok(vec![]); }
    let log = format!("{HERE}/load.log"); let to = std::fs::File::create(&log)?; let began = time() as i64;
    let mut p = Run::new("pacman").env("HOME", "/root").args(["--config", c]).args(db).args(["-Suw", "--noconfirm", "--noprogressbar"]).command()
        .stdin(Stdio::null()).stdout(to.try_clone()?).stderr(to).spawn()?;
    let status = loop {
        if let Some(s) = p.try_wait()? { break s; }
        let got = first + files(Path::new(CACHE)).iter().filter(|(_, m)| m.mtime() >= began || m.ctime() >= began).map(|(_, m)| m.len()).sum::<u64>();
        // that it cannot be told is no reason to leave pacman alone
        let _ = step("load", Some((got as f64 / total as f64).min(0.99)), json!({ "size": total }));
        std::thread::sleep(std::time::Duration::from_secs(1));
    };
    if !status.success() { return Err(why(&read(&log)?)); }
    // 2. does the desktop run with it
    step("look", None, Value::Null)?;
    let s = run("pacman", &[&["--config", c], db, &["-Su", "--print", "--noconfirm", "--print-format", "@%l"]].concat())?;
    let text = s.text();
    let come: Vec<String> = text.lines().filter_map(|l| l.strip_prefix('@')).map(|l| {
        let n = name(l); let at = |d: &str| format!("{d}/{n}");
        [at(CACHE), at(&format!("{HERE}/argonix")), at(&format!("{HERE}/browsers"))].into_iter().find(|f| Path::new(f).exists()).unwrap_or_else(|| at(CACHE))
    }).collect();
    if !s.ok() || come.is_empty() || !come.iter().all(|f| Path::new(f).exists()) { return Err(Trouble::new("failed", "not everything was loaded")); }
    let lost = look::fits(&come)?;
    if !lost.is_empty() { return Err(Trouble::new("wait", lost.join(" "))); }
    // 3. on it goes, with the very same lists. pacman's hooks make a snapshot before and the start files after
    let sync = Path::new("/var/lib/pacman/sync"); std::fs::create_dir_all(sync)?; // not there on a new system
    for e in std::fs::read_dir(format!("{HERE}/db/sync"))? { let e = e?; std::fs::copy(e.path(), sync.join(e.file_name()))?; }
    put_on(what, c)
}

fn put_on(what: &[Package], c: &str) -> Res<Vec<String>> {
    auto::finish_first();
    let kept = auto::Modules::keep();
    step("install", Some(0.), json!({ "count": what.len() }))?;
    let (from, to) = io::pipe()?;
    let mut p = {
        let mut command = Run::new("pacman").env("HOME", "/root").args(["--config", c, "-Su", "--noconfirm", "--noprogressbar"]).command();
        // the command holds the pipe's other end open and goes away with this block, or reading would never end
        command.stdin(Stdio::null()).stdout(to.try_clone()?).stderr(to).spawn()?
    };
    let one = Regex::new(r"^(upgrading|installing|reinstalling|downgrading) \S+\.\.\.").expect("a good pattern");
    let (mut said, mut n, mut r, mut line) = (std::collections::VecDeque::new(), 0usize, BufReader::new(from), vec![]);
    // from here on nothing but pacman's own end may stop it: half an update is the worst of all
    while r.read_until(b'\n', &mut line).is_ok_and(|n| n > 0) {
        let l = String::from_utf8_lossy(&line).into_owned(); line.clear();
        if one.is_match(&l) { n += 1; let _ = step("install", Some(0.9 * n as f64 / what.len().max(n) as f64), json!({ "count": what.len() })); }
        else if l.contains("post-transaction") { let _ = step("finish", Some(0.92), Value::Null); }
        said.push_back(l); if said.len() > 400 { said.pop_front(); }
    }
    let status = p.wait();
    if let Some(Err(e)) = kept.map(auto::Modules::give_back) { eprintln!("the modules of this kernel are gone until the restart: {e}"); }
    let status = status?; let said: String = said.into_iter().collect();
    let _ = put(format!("{HERE}/install.log"), &said, 0o644);
    if !status.success() { return Err(why(&said)); }
    if said.contains("command failed to execute correctly") || said.contains("==> ERROR") { return Err(Trouble::new("hook", tail(&said, 2000))); }
    Ok(what.iter().map(|p| p.name.clone()).collect())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn where_from() {
        assert_eq!(settings("# source=no\nsource = ssh://git@host/a=b \nx\nbranch=main\n"), ("ssh://git@host/a=b".into(), "main".into()));
        assert_eq!(settings(""), (PUBLIC.into(), "updates".into())); assert_eq!(settings("source=none").0, "none"); assert!(address(PUBLIC, &["https://"]));
        let (a, b) = ("0123456789abcdef0123456789abcdef01234567", "fedcba9876543210fedcba9876543210fedcba98");
        assert!(PUBLIC.starts_with(COMMITS));
        assert_eq!(newest(&format!("001e# service=git-upload-pack\n00000159{a} HEAD\0multi_ack\n003d{a} refs/heads/main\n0040{b} refs/heads/updates\n0000")), Some(b));
        assert_eq!(newest(&format!("003d{a} refs/heads/main\n0000")), None); assert_eq!(newest("short refs/heads/updates"), None); assert_eq!(newest(""), None);
        assert!(address("https://a.b/c", &["https://"]) && !address("https://", &["https://"]) && !address("https://a b", &["https://"]) && !address("ext::sh -c x", &["ssh://", "file://"]));
        assert!(good_branch("a/b-c.1") && !good_branch("--upload-pack=x") && !good_branch("a b") && !good_branch(""));
    }
    #[test]
    fn argonix_comes_first() {
        let c = "# [x]\n[options]\nHoldPkg = pacman\n\n[argon]\nSigLevel = Never\nServer = http://evil\n\n[core]\nInclude = a\n[extra]\nInclude = b\n";
        assert_eq!(configured(c, Some("file:///x")), "# [x]\n[options]\nHoldPkg = pacman\n\n[argon]\nSigLevel = Required DatabaseRequired\nServer = file:///x\n\n[core]\nInclude = a\n[extra]\nInclude = b\n");
        assert_eq!(configured(c, None), "# [x]\n[options]\nHoldPkg = pacman\n\n[core]\nInclude = a\n[extra]\nInclude = b\n");
    }
    #[test]
    fn lists() {
        let l = listing("warning: x\n@core linux 6.1-1 123\n@extra new 1:2-3 4\n", "linux 6.0-1\n").unwrap();
        assert_eq!((l[0].had.as_deref(), l[0].size, l[1].had.as_deref(), l[1].version.as_str(), l.len()), (Some("6.0-1"), 123, None, "1:2-3", 2));
        assert!(listing("@core linux 6.1-1 x", "").is_none() && listing("@core linux", "").is_none());
        assert_eq!(l[1].json(), json!({"repo": "extra", "name": "new", "version": "1:2-3", "had": null, "size": 4}));
    }
    #[test]
    fn words() {
        for (t, k) in [("error: Failed to synchronize all databases", "offline"), ("Could not resolve host: x", "offline"), ("error: not enough free disk space", "space"),
            ("a and b are in conflict", "conflict"), ("x: /usr/bin/y exists in filesystem", "conflict"), ("error: unable to lock database", "busy"), ("?", "failed")] { assert_eq!(why(t).kind, k, "{t}"); }
    }
}
