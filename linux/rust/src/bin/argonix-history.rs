// argonix-history - earlier versions of the files in /home, from snapshots btrfs makes
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::{Run, arguments, fail, is_root, say, tail};
use jiff::{Timestamp, tz::TimeZone};
use serde_json::{Value, json};
use std::collections::{BTreeMap, BTreeSet, HashSet};
use std::ffi::{OsStr, OsString};
use std::fs;
use std::os::unix::fs::{MetadataExt};
use std::path::{Component, Path, PathBuf};

const USAGE: &str = "argonix-history - earlier versions of the files in /home
usage: argonix-history state                      whether it is on, and how far back it goes, as JSON
       argonix-history versions PATH              the earlier versions of a file or folder, newest first, as JSON
       argonix-history deleted FOLDER             what was in a folder and is no longer there, as JSON
       argonix-history restore SNAPSHOT PATH      brings that version back. The one of now goes to the Trash
       argonix-history copy SNAPSHOT PATH         puts that version beside the one of now and says its name
   as root:
       argonix-history tick                       what the timer does: keeps one when it is time and thins out what is old
       argonix-history keep|clear                 keeps one now, removes all of them
       argonix-history on|off|remove              turns it on or off. remove turns it off and leaves nothing behind
       argonix-history set NAME NUMBER...         every: minutes between two of them (15 to 1440)
                                                  all: days for which every one stays (1 to 7)
                                                  daily, weekly: days up to which one a day and one a week stays, 0 for none
                                                  free: percent of the disk that always stay free (5 to 50)
       argonix-history without|with PATH          leaves a file or folder out, also of those there are, or keeps it again";
/// Where everybody finds the snapshots, read only. The files in them keep their owners and permissions
const SEEN: &str = "/run/argonix-history";
/// The whole disk, seen by this program only
const TOP: &str = "/run/argonix-history-disk";
const OFF: &str = "/etc/argonix/history-off";
const RULES: &str = "/etc/argonix/history";
const TIMER: &str = "argonix-history.timer";
const DAY: i64 = 24 * 3600;

type Answer<T> = Result<T, String>;

/// The disk /home is on, and the subvolume it is
struct Home { device: String, root: String }

/// None where /home is no btrfs subvolume of its own: then there is nothing to make snapshots of
fn home_in(mountinfo: &str) -> Option<Home> {
    mountinfo.lines().rev().find_map(|l| {
        let (a, b) = l.split_once(" - ")?;
        let a: Vec<&str> = a.split(' ').collect(); let b: Vec<&str> = b.split(' ').collect();
        (*a.get(4)? == "/home").then(|| Home { device: b.get(1).copied().unwrap_or("").into(), root: format!("{}{}", a[3], if b[0] == "btrfs" { "" } else { "\0" }) })
    }).filter(|h| h.root.len() > 1 && !h.root.contains(['\0', '\\']) && h.device.starts_with('/'))
}
fn home() -> Option<Home> { home_in(&fs::read_to_string("/proc/self/mountinfo").ok()?) }

/// What the person chose: how often, how long, how much room, and what is left out. Paths are below /home
#[derive(Clone, Debug, PartialEq)]
struct Rules { every: i64, all: i64, daily: i64, weekly: i64, free: i64, without: Vec<PathBuf> }
impl Rules {
    fn usual() -> Rules { Rules { every: 60, all: 1, daily: 30, weekly: 365, free: 10, without: vec![] } }
    fn set(&mut self, name: &str, value: &str) -> Answer<()> {
        let (place, may) = match name {
            "every" => (&mut self.every, 15..=1440), "all" => (&mut self.all, 1..=7), "free" => (&mut self.free, 5..=50),
            "daily" => (&mut self.daily, 0..=36500), "weekly" => (&mut self.weekly, 0..=36500),
            _ => return Err(format!("There is no setting {name}.")),
        };
        *place = value.parse().ok().filter(|n| may.contains(n)).ok_or(format!("{name} is a number from {} to {}.", may.start(), may.end()))?;
        Ok(())
    }
    /// A line that makes no sense counts as not there
    fn read(text: &str) -> Rules {
        let mut r = Rules::usual();
        for (name, value) in text.lines().filter_map(|l| l.split_once('=')) {
            if name == "without" { if let Ok(p) = plain_below_home(Path::new(value)) { r.without.push(p); } } else { let _ = r.set(name, value); }
        }
        r
    }
    fn text(&self) -> String {
        let mut t = format!("every={}\nall={}\ndaily={}\nweekly={}\nfree={}\n", self.every, self.all, self.daily, self.weekly, self.free);
        for p in &self.without { t += &format!("without=/home/{}\n", p.display()); }
        t
    }
    fn now() -> Rules { Rules::read(&fs::read_to_string(RULES).unwrap_or_default()) }
    fn write(&self) -> Answer<()> {
        let new = format!("{RULES}.new");
        fs::create_dir_all("/etc/argonix").and_then(|()| fs::write(&new, self.text())).and_then(|()| fs::rename(&new, RULES)).map_err(|e| format!("{RULES}: {e}"))
    }
    /// Whether it is time for the next one. A clock that was wrong for a while must not stop it until that time comes again
    fn due(&self, now: i64, last: Option<i64>) -> bool { let s = self.every * 60; last.is_none_or(|t| (now - t).abs() >= s - (s / 5).min(300)) }
}

/// The times of the snapshots in a folder, oldest first
fn times(at: &str) -> Vec<i64> {
    let mut t: Vec<i64> = fs::read_dir(at).into_iter().flatten().flatten().filter_map(|e| e.file_name().to_str()?.parse().ok()).filter(|t| *t > 0).collect();
    t.sort_unstable(); t
}

/// Which snapshots go: each one stays for some days, then the last one of each day, then the last one of each week
fn outdated(now: i64, times: &[i64], rules: &Rules, zone: &TimeZone) -> Vec<i64> {
    let (mut days, mut weeks) = (HashSet::new(), HashSet::new());
    let mut gone: Vec<i64> = times.iter().rev().enumerate().filter(|(i, t)| {
        let age = now - **t;
        let Ok(at) = Timestamp::from_second(**t) else { return true };
        let date = at.to_zoned_datetime(zone.clone()).date(); let week = date.iso_week_date();
        // the first one met is the last one of its day and week
        let (day, week) = (days.insert(date), weeks.insert((week.year(), week.week())));
        !(*i == 0 || age < rules.all * DAY || day && age < rules.daily * DAY || week && age < rules.weekly * DAY)
    }).map(|(_, t)| *t).collect();
    gone.reverse(); gone
}

fn root(program: &str, args: &[&str]) -> Answer<String> {
    let s = Run::new(program).args(args).seconds(600).done().map_err(|e| format!("{program}: {e}"))?;
    if s.ok() { Ok(s.text()) } else { Err(format!("{program}: {}", tail(&s.error(), 300))) }
}

/// The share of the disk that is free, in percent
fn free(at: &str) -> Answer<u64> {
    let c = std::ffi::CString::new(at).map_err(|e| e.to_string())?;
    // SAFETY: the structure is plain numbers, and the path ends with a zero
    let s = unsafe { let mut s: libc::statvfs = std::mem::zeroed(); if libc::statvfs(c.as_ptr(), &mut s) != 0 { return Err(std::io::Error::last_os_error().to_string()); } s };
    Ok(s.f_bavail * 100 / s.f_blocks.max(1))
}

fn drop_one(t: i64) -> Answer<()> { root("btrfs", &["subvolume", "delete", "-c", &format!("{TOP}/@history/{t}")]).map(|_| ()) }

/// Takes INNER out of the snapshot AT. No link on the way there is followed: it would lead out of the snapshot
fn take_out(at: &Path, inner: &Path) -> Answer<()> {
    let mut p = at.to_path_buf(); let mut parts = inner.components().peekable();
    while let Some(c) = parts.next() {
        p.push(c);
        let Ok(m) = fs::symlink_metadata(&p) else { return Ok(()) };
        if parts.peek().is_some() && !m.is_dir() { return Ok(()); }
    }
    let writable = |yes: bool| root("btrfs", &["property", "set", "-t", "subvol", &at.to_string_lossy(), "ro", if yes { "false" } else { "true" }]);
    writable(true)?;
    let r = match fs::symlink_metadata(&p) { Ok(m) if m.is_dir() => fs::remove_dir_all(&p), Ok(_) => fs::remove_file(&p), Err(e) => Err(e) };
    writable(false)?;
    r.map_err(|e| format!("{} could not be left out: {e}", inner.display()))
}

/// The part with the whole disk open, in a mount namespace of its own: nobody else ever sees it there
fn inside(h: &Home, what: &str) -> Answer<()> {
    fs::create_dir_all(TOP).map_err(|e| e.to_string())?;
    root("mount", &["-t", "btrfs", "-o", "subvolid=5,noatime", &h.device, TOP])?;
    let all = format!("{TOP}/@history"); let rules = Rules::now(); let more = matches!(what, "tick" | "keep" | "on");
    if !Path::new(&all).is_dir() {
        if !more { return Ok(()); }
        root("btrfs", &["subvolume", "create", &all])?;
    }
    if matches!(what, "clear" | "remove") {
        for t in times(&all) { drop_one(t)?; }
        // somebody may still look into it, then the empty one stays
        if what == "remove" { let _ = root("btrfs", &["subvolume", "delete", "-c", &all]); }
        return Ok(());
    }
    let now = Timestamp::now().as_second(); let due = more && (what == "keep" || rules.due(now, times(&all).last().copied()));
    for t in outdated(now, &times(&all), &rules, &TimeZone::system()) { drop_one(t)?; }
    // a full disk is worse than a short history: the oldest go first, their space comes back a little later
    while free(TOP)? < rules.free as u64 {
        let t = times(&all); if t.len() < 2 { break; }
        drop_one(t[0])?; let _ = Run::new("btrfs").args(["subvolume", "sync", TOP]).seconds(120).done();
    }
    if due && free(TOP)? >= 5 {
        root("btrfs", &["subvolume", "snapshot", "-r", &format!("{TOP}{}", h.root), &format!("{all}/{now}")])?;
    }
    // of all of them, for the case that it was interrupted the last time
    let mut why = Ok(());
    for t in times(&all) { for p in &rules.without { if let Err(e) = take_out(&Path::new(&all).join(t.to_string()), p) { why = Err(e); } } }
    why
}

fn shown() -> bool { fs::read_to_string("/proc/self/mountinfo").unwrap_or_default().lines().any(|l| l.split(' ').nth(4) == Some(SEEN)) }
fn show(h: &Home) -> Answer<()> {
    if shown() { return Ok(()); }
    fs::create_dir_all(SEEN).map_err(|e| e.to_string())?;
    root("mount", &["-t", "btrfs", "-o", "ro,nosuid,nodev,noexec,noatime,x-gvfs-hide,subvol=/@history", &h.device, SEEN]).map(|_| ())
}

fn as_root(what: &str, more: &[&str]) -> Answer<()> {
    if !is_root() { return Err("This needs root.".into()); }
    let _lock = {
        let f = fs::File::create("/run/argonix-history.lock").map_err(|e| e.to_string())?;
        f.lock().map_err(|e| e.to_string())?; f
    };
    match what {
        "on" => match fs::remove_file(OFF) { Err(e) if e.kind() != std::io::ErrorKind::NotFound => return Err(e.to_string()), _ => {} },
        "off" | "remove" => fs::create_dir_all("/etc/argonix").and_then(|()| fs::write(OFF, "")).map_err(|e| e.to_string())?,
        "set" => { let mut r = Rules::now(); for p in more.chunks(2) { r.set(p[0], p.get(1).copied().unwrap_or(""))?; } r.write()?; }
        "without" | "with" => {
            let p = below_home(more[0])?; if p.to_str().is_none_or(|p| p.contains('\n')) { return Err("A path like this cannot be left out.".into()); }
            let mut r = Rules::now(); r.without.retain(|q| *q != p);
            if what == "without" { r.without.push(p); }
            r.write()?;
            if what == "with" { return Ok(()); }
        }
        _ => {}
    }
    let off = Path::new(OFF).exists(); let timer = |how: &str| { let _ = Run::new("systemctl").args([how, TIMER]).seconds(30).done(); };
    let Some(h) = home() else { return if matches!(what, "tick" | "off" | "remove") { Ok(()) } else { Err("File history needs /home on a btrfs volume of its own, as Argonix's installer makes it.".into()) } };
    if off && matches!(what, "tick" | "off") {
        // what there is stays to be looked at, and nothing runs until it is turned on again
        let _ = show(&h); timer("stop"); return Ok(());
    }
    if what == "tick" && shown() {
        let r = Rules::now();
        if !r.due(Timestamp::now().as_second(), times(SEEN).last().copied()) && free("/home")? >= r.free as u64 { return Ok(()); }
    }
    if what == "remove" { timer("stop"); if shown() { root("umount", &["-l", SEEN])?; } }
    let me = std::env::current_exe().map_err(|e| e.to_string())?;
    let s = Run::new("unshare").args(["--mount", "--propagation", "private", "--"]).args([me.as_os_str(), "inside".as_ref(), what.as_ref()]).done().map_err(|e| e.to_string())?;
    if !s.ok() { return Err(tail(&s.error(), 400).into()); }
    match what { "remove" => return Ok(()), "on" => timer("start"), _ => {} }
    // without a first one there is nothing to show yet
    if off { let _ = show(&h); Ok(()) } else { show(&h) }
}

/// A path as it is written down, without a look at the disk
fn plain_below_home(p: &Path) -> Answer<PathBuf> {
    let inner = p.strip_prefix("/home").map_err(|_| "Only files in a home folder have earlier versions.")?;
    if inner.as_os_str().is_empty() || inner.components().any(|c| !matches!(c, Component::Normal(_))) { return Err("This is no file in a home folder.".into()); }
    Ok(inner.components().collect())
}
/// PATH below /home without links in the folders on the way to it, the last part as it is: a link has versions too
fn below_home(path: &str) -> Answer<PathBuf> {
    let p = Path::new(path); let name = p.file_name().ok_or("This is no file in a home folder.")?;
    let folder = p.parent().unwrap_or(Path::new("/"));
    // the folder itself may be gone
    let folder = folder.canonicalize().unwrap_or_else(|_| folder.into());
    plain_below_home(&folder.join(name))
}

fn kind(m: &fs::Metadata) -> &'static str { if m.is_dir() { "folder" } else if m.is_symlink() { "link" } else if m.is_file() { "file" } else { "other" } }

/// What tells two versions apart. A folder is another one when what lies directly in it is
type Mark = (u32, u64, i64, i64, Vec<(OsString, u64, i64, i64)>);
fn mark(p: &Path, skip: &[&OsStr]) -> Option<(fs::Metadata, Mark)> {
    let m = fs::symlink_metadata(p).ok()?; let mut inner = vec![];
    if m.is_dir() {
        inner = fs::read_dir(p).ok()?.flatten().filter(|e| !skip.contains(&e.file_name().as_os_str())).filter_map(|e| { let m = e.metadata().ok()?; Some((e.file_name(), if m.is_dir() { 0 } else { m.size() }, if m.is_dir() { 0 } else { m.mtime() }, if m.is_dir() { 0 } else { m.mtime_nsec() })) }).collect();
        inner.sort();
    }
    let k = if m.is_dir() { (m.mode() & libc::S_IFMT, 0, 0, 0, inner) } else { (m.mode() & libc::S_IFMT, m.size(), m.mtime(), m.mtime_nsec(), inner) };
    Some((m, k))
}

/// Each version once, at the first time it was seen, newest first. The one of now is not among them
fn versions(seen: &str, home: &str, inner: &Path, without: &[PathBuf]) -> Vec<Value> {
    // what is left out of a folder makes no other version of it
    let skip: Vec<&OsStr> = without.iter().filter(|p| p.parent() == Some(inner)).filter_map(|p| p.file_name()).collect();
    let now = mark(&Path::new(home).join(inner), &skip).map(|(_, k)| k); let mut before: Option<Mark> = None; let mut out = vec![];
    for t in times(seen) {
        let at = Path::new(seen).join(t.to_string()).join(inner);
        let Some((m, k)) = mark(&at, &skip) else { before = None; continue };
        if before.as_ref() == Some(&k) { continue; }
        if now.as_ref() != Some(&k) {
            out.push(json!({ "snapshot": t, "path": at.to_string_lossy(), "kind": kind(&m), "size": m.size(), "changed": m.mtime() }));
        }
        before = Some(k);
    }
    out.reverse(); out
}

/// What is no longer in a folder, each name with the last snapshot that has it
fn deleted(seen: &str, home: &str, inner: &Path) -> Vec<Value> {
    let there: BTreeSet<OsString> = fs::read_dir(Path::new(home).join(inner)).into_iter().flatten().flatten().map(|e| e.file_name()).collect();
    let mut gone = BTreeMap::new();
    for t in times(seen) {
        for e in fs::read_dir(Path::new(seen).join(t.to_string()).join(inner)).into_iter().flatten().flatten() {
            // hidden ones come and go by themselves
            if !there.contains(&e.file_name()) && !e.file_name().as_encoded_bytes().starts_with(b".") { gone.insert(e.file_name(), (t, e.path())); }
        }
    }
    let mut out: Vec<_> = gone.into_iter().filter_map(|(n, (t, p))| {
        let m = fs::symlink_metadata(&p).ok()?;
        Some((t, json!({ "name": n.to_str()?, "snapshot": t, "path": p.to_str()?, "kind": kind(&m), "size": m.size(), "changed": m.mtime() })))
    }).collect();
    out.sort_by_key(|(t, _)| -t);
    out.into_iter().map(|(_, v)| v).collect()
}

/// Copies what is at FROM to a new name beside TO and gives that. Blocks are shared with the snapshot, so it takes no space
fn beside(from: &Path, to: &Path) -> Answer<PathBuf> {
    let folder = to.parent().ok_or("This is no file in a home folder.")?;
    fs::create_dir_all(folder).map_err(|e| format!("{}: {e}", folder.display()))?;
    let n = argonix::random::<6>().map_err(|e| e.to_string())?.map(|b| format!("{b:02x}")).concat();
    let part = folder.join(format!(".argonix-history-{n}"));
    let s = Run::new("cp").args(["-a", "--reflink=auto", "-T", "--"]).args([from, &part]).done().map_err(|e| e.to_string())?;
    if s.ok() { return Ok(part); }
    remove(&part);
    Err(format!("It could not be copied: {}", tail(&s.error(), 300)))
}
fn remove(p: &Path) { let _ = if fs::symlink_metadata(p).is_ok_and(|m| m.is_dir()) { fs::remove_dir_all(p) } else { fs::remove_file(p) }; }

/// Gives PART the name TO, only where nothing has it
fn name_it(part: &Path, to: &Path) -> std::io::Result<()> {
    use std::os::unix::ffi::OsStrExt;
    let c = |p: &Path| std::ffi::CString::new(p.as_os_str().as_bytes()).map_err(std::io::Error::other);
    let (a, b) = (c(part)?, c(to)?);
    // SAFETY: both paths end with a zero and live until the call is over
    if unsafe { libc::renameat2(libc::AT_FDCWD, a.as_ptr(), libc::AT_FDCWD, b.as_ptr(), libc::RENAME_NOREPLACE) } == 0 { Ok(()) } else { Err(std::io::Error::last_os_error()) }
}

fn version(seen: &str, snapshot: &str, inner: &Path) -> Answer<PathBuf> {
    if snapshot.is_empty() || !snapshot.bytes().all(|b| b.is_ascii_digit()) { return Err("There is no such snapshot.".into()); }
    let p = Path::new(seen).join(snapshot).join(inner);
    fs::symlink_metadata(&p).map(|_| p).map_err(|_| "That version is no longer there.".into())
}

fn restore(seen: &str, home: &str, snapshot: &str, inner: &Path, trash: impl Fn(&Path) -> Answer<()>) -> Answer<PathBuf> {
    let from = version(seen, snapshot, inner)?; let to = Path::new(home).join(inner);
    let there = fs::symlink_metadata(&to).ok();
    if there.as_ref().is_some_and(|m| m.is_dir()) { return Err("A folder that is still there is not replaced as a whole. Open its earlier version and take what you need.".into()); }
    // the copy is whole before the version of now is touched
    let part = beside(&from, &to)?;
    if there.is_some() && let Err(e) = trash(&to) { remove(&part); return Err(e); }
    name_it(&part, &to).map_err(|e| format!("The version was copied to {}, but could not get its name: {e}", part.display()))?;
    Ok(to)
}

fn copy(seen: &str, home: &str, snapshot: &str, inner: &Path, zone: &TimeZone) -> Answer<PathBuf> {
    let from = version(seen, snapshot, inner)?; let to = Path::new(home).join(inner); let part = beside(&from, &to)?;
    let when = snapshot.parse().ok().and_then(|t| Timestamp::from_second(t).ok()).map(|t| t.to_zoned_datetime(zone.clone()).strftime("%Y-%m-%d %H.%M").to_string()).unwrap_or_default();
    let folder = fs::symlink_metadata(&from).is_ok_and(|m| m.is_dir());
    let name = to.file_name().unwrap_or_default().to_string_lossy().into_owned();
    let (stem, end) = match name.rfind('.') { Some(i) if i > 0 && !folder => name.split_at(i), _ => (name.as_str(), "") };
    for n in 1..1000 {
        let to = to.with_file_name(if n == 1 { format!("{stem} ({when}){end}") } else { format!("{stem} ({when}) {n}{end}") });
        match name_it(&part, &to) { Ok(()) => return Ok(to), Err(e) if e.kind() == std::io::ErrorKind::AlreadyExists => {} Err(e) => { remove(&part); return Err(e.to_string()); } }
    }
    remove(&part); Err("There are too many copies already.".into())
}

fn into_trash(p: &Path) -> Answer<()> {
    let s = Run::session("/usr/bin/gio").args(["trash".as_ref(), "--".as_ref(), p.as_os_str()]).seconds(60).done().map_err(|e| e.to_string())?;
    if s.ok() { Ok(()) } else { Err(format!("The version of now could not be put into the Trash, so nothing was changed: {}", tail(&s.error(), 200))) }
}

fn main() {
    let a = arguments(USAGE); let a: Vec<&str> = a.iter().map(String::as_str).collect();
    let list = |v: Vec<Value>| say(&Value::Array(v).to_string());
    let r = match a[..] {
        ["state"] => {
            let t = times(SEEN); let r = Rules::now();
            say(&json!({ "possible": home().is_some(), "on": !Path::new(OFF).exists(), "count": t.len(), "oldest": t.first(), "newest": t.last(),
                "every": r.every, "all": r.all, "daily": r.daily, "weekly": r.weekly, "free": r.free, "without": r.without.iter().map(|p| Path::new("/home").join(p)).collect::<Vec<_>>() }).to_string()); Ok(())
        }
        ["versions", p] => below_home(p).map(|i| list(versions(SEEN, "/home", &i, &Rules::now().without))),
        ["deleted", p] => below_home(p).map(|i| list(deleted(SEEN, "/home", &i))),
        ["restore", s, p] => below_home(p).and_then(|i| restore(SEEN, "/home", s, &i, into_trash)).map(|p| say(&p.to_string_lossy())),
        ["copy", s, p] => below_home(p).and_then(|i| copy(SEEN, "/home", s, &i, &TimeZone::system())).map(|p| say(&p.to_string_lossy())),
        [w @ ("tick" | "keep" | "on" | "off" | "clear" | "remove")] => as_root(w, &[]),
        ["set", ref m @ ..] if !m.is_empty() && m.len() % 2 == 0 => as_root("set", m),
        [w @ ("without" | "with"), p] => as_root(w, &[p]),
        ["inside", w] if is_root() => home().ok_or("no /home".into()).and_then(|h| inside(&h, w)),
        _ => fail(USAGE, 2),
    };
    if let Err(e) = r { fail(&e, 1) }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn place(name: &str) -> PathBuf { let d = std::env::temp_dir().join(format!("argonix-history-{name}-{}", std::process::id())); let _ = fs::remove_dir_all(&d); fs::create_dir_all(&d).unwrap(); d }
    fn put(p: &Path, text: &str, time: i64) {
        fs::create_dir_all(p.parent().unwrap()).unwrap(); fs::write(p, text).unwrap();
        fs::File::options().write(true).open(p).unwrap().set_modified(std::time::UNIX_EPOCH + std::time::Duration::from_secs(time as u64)).unwrap();
    }
    #[test]
    fn thins_out() {
        const HOUR: i64 = 3600;
        let now = 1_800_000_000; let z = TimeZone::UTC; let u = Rules::usual();
        let mut have: Vec<i64> = vec![]; // a year and a half of hours, thinned every hour as the timer does
        for h in 0..24 * 550 { have.push(now + h * HOUR); let gone = outdated(now + h * HOUR, &have, &u, &z); have.retain(|t| !gone.contains(t)); }
        let end = now + (24 * 550 - 1) * HOUR; let age = |t: &i64| end - t;
        assert_eq!(have.iter().filter(|t| age(t) < DAY).count(), 24);
        let days = have.iter().filter(|t| (DAY..30 * DAY).contains(&age(t))).count(); assert!((28..=30).contains(&days), "{days}");
        let weeks = have.iter().filter(|t| age(t) >= 30 * DAY).count(); assert!((46..=49).contains(&weeks), "{weeks}");
        assert!(have.iter().all(|t| age(t) < 365 * DAY));
        assert!(outdated(now + 9000 * DAY, &[now], &u, &z).is_empty(), "the last one stays, however old");
        let left = |r: &Rules| { let have: Vec<i64> = (0..24 * 100).map(|h| now - h * HOUR).rev().collect(); have.len() - outdated(now, &have, r, &z).len() };
        assert_eq!(left(&Rules { all: 3, daily: 0, weekly: 0, ..u.clone() }), 72);
        assert_eq!(left(&Rules { daily: 36500, weekly: 0, ..u.clone() }), 24 + 99, "a hundred days and a bit, two of them have hours that stay anyway");
        assert!((14..=17).contains(&(left(&Rules { daily: 0, weekly: 36500, ..u.clone() }) - 24)));
    }
    #[test]
    fn reads_the_rules() {
        let mut r = Rules::read("every=15\nall=99\nnonsense\ndaily=x\nweekly=0\nwithout=/home/me/Games\nwithout=/etc\nwithout=/home/me/../x\n");
        assert_eq!(r, Rules { every: 15, weekly: 0, without: vec!["me/Games".into()], ..Rules::usual() });
        assert_eq!(Rules::read(&r.text()), r); assert_eq!(Rules::read(""), Rules::usual());
        for (n, v) in [("every", "5"), ("all", "0"), ("free", "80"), ("daily", "-1"), ("without", "1"), ("free", "")] { assert!(r.set(n, v).is_err(), "{n} {v}"); }
        r.set("free", "20").unwrap(); assert_eq!(r.free, 20);
        assert!(r.due(1000, None) && r.due(1000, Some(0)) && !r.due(600, Some(0)) && r.due(0, Some(90000)));
    }
    #[test]
    fn finds_home() {
        let l = "30 1 0:27 /@ / rw - btrfs /dev/sda2 rw\n40 30 0:27 /@home /home rw,noatime shared:1 - btrfs /dev/sda2 rw,subvol=/@home\n";
        let h = home_in(l).unwrap(); assert_eq!((h.device.as_str(), h.root.as_str()), ("/dev/sda2", "/@home"));
        for no in ["30 1 0:27 /@ / rw - btrfs /dev/sda2 rw\n", "40 30 8:3 / /home rw - ext4 /dev/sda3 rw\n", "40 30 0:27 / /home rw - btrfs /dev/sda3 rw\n"] { assert!(home_in(no).is_none(), "{no}"); }
    }
    #[test]
    fn every_version_once() {
        let d = place("versions"); let (s, h) = (d.join("s"), d.join("home")); let f = Path::new("me/a.txt");
        for (t, text, m) in [(100, "one", 10), (200, "one", 10), (300, "two!", 20), (500, "now", 30)] { put(&s.join(t.to_string()).join(f), text, m); }
        fs::create_dir_all(s.join("400/me")).unwrap(); put(&h.join(f), "now", 30); put(&s.join("300/me/gone.txt"), "x", 5); put(&s.join("300/me/.hidden"), "x", 5);
        let (s, h) = (s.to_str().unwrap(), h.to_str().unwrap());
        let v = versions(s, h, f, &[]); assert_eq!(v.iter().map(|v| v["snapshot"].as_i64().unwrap()).collect::<Vec<_>>(), [300, 100]);
        let g = deleted(s, h, Path::new("me")); assert_eq!((g.len(), g[0]["name"].as_str()), (1, Some("gone.txt")));
        put(&Path::new(h).join("me/Games/x"), "x", 5); let me = Path::new("me"); let n = |w: &[PathBuf]| versions(s, h, me, w).len();
        assert_eq!(n(&["me/Games".into()]), n(&[]) - 1, "what is left out makes no other version of the folder");
        fs::remove_dir_all(d).unwrap();
    }
    #[test]
    fn brings_back() {
        let d = place("restore"); let (s, h) = (d.join("s"), d.join("home")); let f = Path::new("me/a.txt");
        put(&s.join("100").join(f), "old", 10); put(&h.join(f), "new", 20); put(&s.join("100/me/dir/x"), "in", 10);
        let bin = d.join("bin"); let (s, h) = (s.to_str().unwrap(), h.to_str().unwrap());
        assert!(restore(s, h, "100", f, |_| Err("no".into())).is_err());
        assert_eq!((fs::read_to_string(Path::new(h).join(f)).unwrap().as_str(), fs::read_dir(Path::new(h).join("me")).unwrap().count()), ("new", 1), "nothing changed, nothing left over");
        restore(s, h, "100", f, |p| fs::rename(p, &bin).map_err(|e| e.to_string())).unwrap();
        assert_eq!((fs::read_to_string(Path::new(h).join(f)).unwrap().as_str(), fs::read_to_string(&bin).unwrap().as_str()), ("old", "new"));
        let c = copy(s, h, "100", f, &TimeZone::UTC).unwrap(); assert_eq!(c.file_name().unwrap(), "a (1970-01-01 00.01).txt");
        assert_eq!(copy(s, h, "100", f, &TimeZone::UTC).unwrap().file_name().unwrap(), "a (1970-01-01 00.01) 2.txt");
        // a deleted folder comes back whole, one that is there is left alone
        let dir = Path::new("me/dir"); restore(s, h, "100", dir, |_| unreachable!()).unwrap(); assert_eq!(fs::read_to_string(Path::new(h).join("me/dir/x")).unwrap(), "in");
        assert!(restore(s, h, "100", dir, |_| unreachable!()).is_err()); assert!(restore(s, h, "../1", f, |_| unreachable!()).is_err());
        fs::remove_dir_all(d).unwrap();
    }
    #[test]
    fn only_in_home() {
        for no in ["/etc/passwd", "/home", "home/a", "/", "/home/me/../../etc/passwd", "/nowhere/../home/x/.."] { assert!(below_home(no).is_err(), "{no}"); }
        assert_eq!(below_home("/home/nobody-here/gone/file").unwrap(), Path::new("nobody-here/gone/file"));
    }
}
