// argonix-history - earlier versions of the files in /home, from snapshots btrfs makes every hour
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::{Run, arguments, fail, is_root, say, tail};
use jiff::{Timestamp, tz::TimeZone};
use serde_json::{Value, json};
use std::collections::{BTreeMap, BTreeSet, HashSet};
use std::ffi::OsString;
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
       argonix-history tick                       what the timer does: keeps the hour and thins out what is old
       argonix-history keep|on|off|clear          one now, turns it on or off, removes all of them";
/// Where everybody finds the snapshots, read only. The files in them keep their owners and permissions
const SEEN: &str = "/run/argonix-history";
/// The whole disk, seen by this program only
const TOP: &str = "/run/argonix-history-disk";
const OFF: &str = "/etc/argonix/history-off";
const HOUR: i64 = 3600;
const DAY: i64 = 24 * HOUR;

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

/// The times of the snapshots in a folder, oldest first
fn times(at: &str) -> Vec<i64> {
    let mut t: Vec<i64> = fs::read_dir(at).into_iter().flatten().flatten().filter_map(|e| e.file_name().to_str()?.parse().ok()).filter(|t| *t > 0).collect();
    t.sort_unstable(); t
}

/// Which snapshots go: all of the last day stay, the last one of each day for a month, the last one of each week for a year
fn outdated(now: i64, times: &[i64], zone: &TimeZone) -> Vec<i64> {
    let (mut days, mut weeks) = (HashSet::new(), HashSet::new());
    let mut gone: Vec<i64> = times.iter().rev().enumerate().filter(|(i, t)| {
        let age = now - **t;
        let Ok(at) = Timestamp::from_second(**t) else { return true };
        let date = at.to_zoned_datetime(zone.clone()).date(); let week = date.iso_week_date();
        // the first one met is the last one of its day and week
        let (day, week) = (days.insert(date), weeks.insert((week.year(), week.week())));
        !(*i == 0 || age < DAY || day && age < 30 * DAY || week && age < 365 * DAY)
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

/// The part with the whole disk open, in a mount namespace of its own: nobody else ever sees it there
fn inside(h: &Home, what: &str) -> Answer<()> {
    fs::create_dir_all(TOP).map_err(|e| e.to_string())?;
    root("mount", &["-t", "btrfs", "-o", "subvolid=5,noatime", &h.device, TOP])?;
    let all = format!("{TOP}/@history");
    if what == "clear" {
        for t in times(&all) { drop_one(t)?; }
        return Ok(());
    }
    if !Path::new(&all).is_dir() { root("btrfs", &["subvolume", "create", &all])?; }
    let now = Timestamp::now().as_second(); let last = times(&all).last().copied();
    // a clock that was wrong for a while must not stop it until that time comes again
    let due = what == "keep" || last.is_none_or(|t| (now - t).abs() >= HOUR - 5 * 60);
    for t in outdated(now, &times(&all), &TimeZone::system()) { drop_one(t)?; }
    // a full disk is worse than a short history: the oldest go first, their space comes back a little later
    while free(TOP)? < 10 {
        let t = times(&all); if t.len() < 2 { break; }
        drop_one(t[0])?; let _ = Run::new("btrfs").args(["subvolume", "sync", TOP]).seconds(120).done();
    }
    if due && free(TOP)? >= 5 {
        root("btrfs", &["subvolume", "snapshot", "-r", &format!("{TOP}{}", h.root), &format!("{all}/{now}")])?;
    }
    Ok(())
}

fn show(h: &Home) -> Answer<()> {
    if fs::read_to_string("/proc/self/mountinfo").unwrap_or_default().lines().any(|l| l.split(' ').nth(4) == Some(SEEN)) { return Ok(()); }
    fs::create_dir_all(SEEN).map_err(|e| e.to_string())?;
    root("mount", &["-t", "btrfs", "-o", "ro,nosuid,nodev,noexec,noatime,x-gvfs-hide,subvol=/@history", &h.device, SEEN]).map(|_| ())
}

fn as_root(what: &str) -> Answer<()> {
    if !is_root() { return Err("This needs root.".into()); }
    let _lock = {
        let f = fs::File::create("/run/argonix-history.lock").map_err(|e| e.to_string())?;
        f.lock().map_err(|e| e.to_string())?; f
    };
    match what {
        "on" => match fs::remove_file(OFF) { Err(e) if e.kind() != std::io::ErrorKind::NotFound => return Err(e.to_string()), _ => {} },
        "off" => { fs::create_dir_all("/etc/argonix").and_then(|()| fs::write(OFF, "")).map_err(|e| e.to_string())?; return Ok(()); }
        _ => {}
    }
    let Some(h) = home() else { return if what == "tick" { Ok(()) } else { Err("File history needs /home on a btrfs volume of its own, as Argonix's installer makes it.".into()) } };
    if what == "tick" && Path::new(OFF).exists() {
        // what there is stays to be looked at
        return if fs::metadata(SEEN).is_ok() { Ok(()) } else { let _ = show(&h); Ok(()) };
    }
    let me = std::env::current_exe().map_err(|e| e.to_string())?;
    let s = Run::new("unshare").args(["--mount", "--propagation", "private", "--"]).args([me.as_os_str(), "inside".as_ref(), what.as_ref()]).done().map_err(|e| e.to_string())?;
    if !s.ok() { return Err(tail(&s.error(), 400).into()); }
    show(&h)
}

/// PATH below /home without links in the folders on the way to it, the last part as it is: a link has versions too
fn below_home(path: &str) -> Answer<PathBuf> {
    let p = Path::new(path); let name = p.file_name().ok_or("This is no file in a home folder.")?;
    let folder = p.parent().unwrap_or(Path::new("/"));
    // the folder itself may be gone
    let folder = folder.canonicalize().unwrap_or_else(|_| folder.into());
    let full = folder.join(name); let inner = full.strip_prefix("/home").map_err(|_| "Only files in a home folder have earlier versions.")?;
    if !path.starts_with('/') || inner.as_os_str().is_empty() || inner.components().any(|c| !matches!(c, Component::Normal(_))) { return Err("This is no file in a home folder.".into()); }
    Ok(inner.into())
}

fn kind(m: &fs::Metadata) -> &'static str { if m.is_dir() { "folder" } else if m.is_symlink() { "link" } else if m.is_file() { "file" } else { "other" } }

/// What tells two versions apart. A folder is another one when what lies directly in it is
type Mark = (u32, u64, i64, i64, Vec<(OsString, u64, i64, i64)>);
fn mark(p: &Path) -> Option<(fs::Metadata, Mark)> {
    let m = fs::symlink_metadata(p).ok()?; let mut inner = vec![];
    if m.is_dir() {
        inner = fs::read_dir(p).ok()?.flatten().filter_map(|e| { let m = e.metadata().ok()?; Some((e.file_name(), if m.is_dir() { 0 } else { m.size() }, if m.is_dir() { 0 } else { m.mtime() }, if m.is_dir() { 0 } else { m.mtime_nsec() })) }).collect();
        inner.sort();
    }
    let k = if m.is_dir() { (m.mode() & libc::S_IFMT, 0, 0, 0, inner) } else { (m.mode() & libc::S_IFMT, m.size(), m.mtime(), m.mtime_nsec(), inner) };
    Some((m, k))
}

/// Each version once, at the first time it was seen, newest first. The one of now is not among them
fn versions(seen: &str, home: &str, inner: &Path) -> Vec<Value> {
    let now = mark(&Path::new(home).join(inner)).map(|(_, k)| k); let mut before: Option<Mark> = None; let mut out = vec![];
    for t in times(seen) {
        let at = Path::new(seen).join(t.to_string()).join(inner);
        let Some((m, k)) = mark(&at) else { before = None; continue };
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
            let t = times(SEEN);
            say(&json!({ "possible": home().is_some(), "on": !Path::new(OFF).exists(), "count": t.len(), "oldest": t.first(), "newest": t.last() }).to_string()); Ok(())
        }
        ["versions", p] => below_home(p).map(|i| list(versions(SEEN, "/home", &i))),
        ["deleted", p] => below_home(p).map(|i| list(deleted(SEEN, "/home", &i))),
        ["restore", s, p] => below_home(p).and_then(|i| restore(SEEN, "/home", s, &i, into_trash)).map(|p| say(&p.to_string_lossy())),
        ["copy", s, p] => below_home(p).and_then(|i| copy(SEEN, "/home", s, &i, &TimeZone::system())).map(|p| say(&p.to_string_lossy())),
        [w @ ("tick" | "keep" | "on" | "off" | "clear")] => as_root(w),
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
        let now = 1_800_000_000; let z = TimeZone::UTC;
        let mut have: Vec<i64> = vec![]; // a year and a half of hours, thinned every hour as the timer does
        for h in 0..24 * 550 { have.push(now + h * HOUR); let gone = outdated(now + h * HOUR, &have, &z); have.retain(|t| !gone.contains(t)); }
        let end = now + (24 * 550 - 1) * HOUR; let age = |t: &i64| end - t;
        assert_eq!(have.iter().filter(|t| age(t) < DAY).count(), 24);
        let days = have.iter().filter(|t| (DAY..30 * DAY).contains(&age(t))).count(); assert!((28..=30).contains(&days), "{days}");
        let weeks = have.iter().filter(|t| age(t) >= 30 * DAY).count(); assert!((46..=49).contains(&weeks), "{weeks}");
        assert!(have.iter().all(|t| age(t) < 365 * DAY));
        assert!(outdated(now + 9000 * DAY, &[now], &z).is_empty(), "the last one stays, however old");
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
        let v = versions(s, h, f); assert_eq!(v.iter().map(|v| v["snapshot"].as_i64().unwrap()).collect::<Vec<_>>(), [300, 100]);
        let g = deleted(s, h, Path::new("me")); assert_eq!((g.len(), g[0]["name"].as_str()), (1, Some("gone.txt")));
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
