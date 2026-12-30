// argonix-disks - what the Disks app does with drives, through UDisks2, which asks for the password where one is needed
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::{Run, arguments, fail, say, tail};
use serde_json::{Map, Value, json};
use std::fs::{self, File};
use std::io::{BufRead, BufReader, Read};
use std::os::unix::fs::OpenOptionsExt;
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};

const USAGE: &str = "argonix-disks - drives and their volumes, for the Disks app. DEVICE is a name such as sda1
usage: argonix-disks list                                 every drive with its volumes and free space, as JSON
       argonix-disks mount|unmount|eject DEVICE
       argonix-disks check|repair DEVICE                  says good or damaged. A repair checks first, and only touches what is damaged
       argonix-disks erase DEVICE FORMAT NAME [gpt|dos]   a volume, or a whole drive with one volume on it
       argonix-disks add DRIVE OFFSET SIZE FORMAT NAME    a new volume in free space, in bytes
       argonix-disks delete DEVICE
       argonix-disks resize DEVICE SIZE                   in bytes, its files stay
       argonix-disks image DEVICE FILE exact|disc|files   a copy of all of it, of the disc that is on it, or a new disc (.iso) with the files of a volume
       argonix-disks restore FILE DEVICE                  an image onto a drive, whose content is lost. Compares both afterwards
       argonix-disks open FILE                            an image as a drive that can be read. Says its DEVICE
While image and restore work they say how far they are: what they do, bytes, all bytes. They stop when standard input ends";
const MIB: u64 = 1 << 20;
const ROOT: &str = "/org/freedesktop/UDisks2";
const FS: &str = "Filesystem";
/// The formats offered, with the bytes a name may have
const FORMATS: [(&str, usize); 5] = [("btrfs", 255), ("ext4", 16), ("exfat", 15), ("vfat", 11), ("ntfs", 32)];

type Answer<T> = Result<T, String>;

/// Calls UDisks. A check or a format may take hours, so it waits as long as that needs.
fn call(path: &str, interface: &str, method: &str, args: &[&str]) -> Answer<Value> {
    let s = Run::new("busctl").args(["--system", "--json=short", "--timeout=86400", "call", "org.freedesktop.UDisks2", path, interface, method, "--"])
        .args(args).done().map_err(|e| e.to_string())?;
    if !s.ok() {
        let e = s.error();
        if e.contains("Not authorized") { return Err("This needs the password of an administrator.".into()); }
        return Err(tail(e.trim().trim_start_matches("Call failed: "), 400).to_string());
    }
    Ok(serde_json::from_str::<Value>(&s.text()).map(|v| v["data"][0].clone()).unwrap_or(Value::Null))
}

/// Everything UDisks knows, by path
struct World(Map<String, Value>);
impl World {
    fn now() -> Self {
        match call(ROOT, "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", &[]) {
            Ok(Value::Object(m)) => World(m),
            Ok(_) => fail("The drives could not be read.", 1),
            Err(e) => fail(&format!("The drives could not be read: {e}"), 1),
        }
    }
    fn has(&self, path: &str, interface: &str) -> bool { !self.0.get(path).map_or(&Value::Null, |o| &o[format!("org.freedesktop.UDisks2.{interface}")]).is_null() }
    fn get(&self, path: &str, interface: &str, name: &str) -> &Value {
        self.0.get(path).map_or(&Value::Null, |o| &o[format!("org.freedesktop.UDisks2.{interface}")][name]["data"])
    }
    fn text(&self, path: &str, interface: &str, name: &str) -> &str { self.get(path, interface, name).as_str().unwrap_or("") }
    fn number(&self, path: &str, interface: &str, name: &str) -> u64 { self.get(path, interface, name).as_u64().unwrap_or(0) }
    fn yes(&self, path: &str, interface: &str, name: &str) -> bool { self.get(path, interface, name).as_bool().unwrap_or(false) }
    fn device(&self, path: &str) -> String { bytes(self.get(path, "Block", "Device")).trim_start_matches("/dev/").to_string() }
    fn blocks(&self) -> impl Iterator<Item = &String> { self.0.keys().filter(|p| self.has(p, "Block")) }
    fn find(&self, device: &str) -> Answer<String> {
        let d = device.trim_start_matches("/dev/");
        self.blocks().find(|p| self.device(p) == d).cloned().ok_or_else(|| "This drive is not there any more.".into())
    }
    fn parts(&self, disk: &str) -> Vec<String> {
        let mut v: Vec<String> = self.blocks().filter(|p| self.text(p, "Partition", "Table") == disk).cloned().collect();
        v.sort_by_key(|p| self.number(p, "Partition", "Offset")); v
    }
    fn mounts(&self, path: &str) -> Vec<String> { self.get(path, FS, "MountPoints").as_array().map(|a| a.iter().map(bytes).collect()).unwrap_or_default() }
    /// What lies on a device: itself, its partitions, and what an encrypted one of them opens to
    fn above(&self, path: &str) -> Vec<String> {
        let mut all = vec![path.to_string()]; let mut i = 0;
        while i < all.len() {
            for p in self.blocks() {
                if (self.text(p, "Partition", "Table") == all[i] || self.text(p, "Block", "CryptoBackingDevice") == all[i]) && !all.contains(p) { all.push(p.clone()); }
            }
            i += 1;
        }
        all
    }
    /// The computer runs from it
    fn system(&self, path: &str) -> bool {
        self.above(path).iter().any(|p| self.yes(p, "Swapspace", "Active")
            || self.mounts(p).iter().any(|m| ["/", "/home", "/boot", "/efi", "/usr", "/var"].contains(&m.as_str()) || m.starts_with("/boot/") || m.starts_with("/run/argonix")))
    }
    fn free(&self, disk: &str) -> Vec<(u64, u64)> {
        let size = self.number(disk, "Block", "Size");
        let taken: Vec<(u64, u64)> = self.parts(disk).iter().filter(|p| !self.yes(p, "Partition", "IsContained"))
            .map(|p| (self.number(p, "Partition", "Offset"), self.number(p, "Partition", "Size"))).collect();
        gaps(size, &taken)
    }
}

/// A path comes as its bytes with a zero at the end
fn bytes(v: &Value) -> String {
    let b: Vec<u8> = v.as_array().map(|a| a.iter().filter_map(|n| n.as_u64()).map(|n| n as u8).take_while(|&n| n != 0).collect()).unwrap_or_default();
    String::from_utf8_lossy(&b).into_owned()
}

/// The room between the partitions, in whole MiB. The first and the last one belong to the partition table.
fn gaps(size: u64, taken: &[(u64, u64)]) -> Vec<(u64, u64)> {
    let mut out = vec![]; let mut at = MIB;
    let end = size.saturating_sub(MIB) / MIB * MIB;
    let mut taken = taken.to_vec(); taken.sort_unstable();
    for (from, n) in taken.into_iter().chain([(end, 0)]) {
        let to = from.min(end) / MIB * MIB;
        if to >= at + 8 * MIB { out.push((at, to - at)); }
        at = at.max((from + n).div_ceil(MIB) * MIB);
    }
    out
}

/// Used and whole size of what is mounted at a place
fn usage(mount: &str) -> Option<(u64, u64)> {
    let c = std::ffi::CString::new(mount).ok()?;
    // SAFETY: a zeroed statvfs is a valid one, and the path ends with a zero
    let s = unsafe { let mut s: libc::statvfs = std::mem::zeroed(); if libc::statvfs(c.as_ptr(), &mut s) != 0 { return None; } s };
    Some(((s.f_blocks - s.f_bfree) * s.f_frsize, s.f_blocks * s.f_frsize))
}

fn volume(w: &World, p: &str) -> Value {
    // an encrypted one that is open shows what is in it
    let inner = w.above(p).into_iter().skip(1).find(|q| w.has(q, FS)).unwrap_or_else(|| p.to_string());
    let mounts = w.mounts(&inner);
    let mount = mounts.iter().find(|m| *m == "/").or_else(|| mounts.first());
    let room = mount.and_then(|m| usage(m));
    json!({ "device": w.device(p), "label": w.text(&inner, "Block", "IdLabel"), "format": w.text(&inner, "Block", "IdType"), "uuid": w.text(&inner, "Block", "IdUUID"),
        "encrypted": w.has(p, "Encrypted"), "type": w.text(p, "Partition", "Type"), "size": w.number(p, "Block", "Size"), "offset": w.number(p, "Partition", "Offset"),
        "mount": mount, "used": room.map(|r| r.0), "system": w.system(p), "container": w.yes(p, "Partition", "IsContainer"), "readonly": w.yes(p, "Block", "ReadOnly") })
}

fn list() -> Value {
    let w = World::now(); let mut disks = vec![];
    for p in w.blocks() {
        let name = w.device(p); let drive = w.text(p, "Block", "Drive"); let image = w.has(p, "Loop");
        if w.has(p, "Partition") || w.number(p, "Block", "Size") == 0 || (drive.len() < 2 && !image) || w.text(p, "Block", "CryptoBackingDevice").len() > 1 { continue; }
        let table = w.has(p, "PartitionTable");
        let volumes: Vec<Value> = if table { w.parts(p).iter().map(|q| volume(&w, q)).collect() }
            else if w.text(p, "Block", "IdUsage").is_empty() { vec![] } else { vec![volume(&w, p)] };
        let model = format!("{} {}", w.text(drive, "Drive", "Vendor"), w.text(drive, "Drive", "Model"));
        disks.push(json!({ "device": name, "name": model.trim(), "bus": w.text(drive, "Drive", "ConnectionBus"), "size": w.number(p, "Block", "Size"), "image": image,
            "file": bytes(w.get(p, "Loop", "BackingFile")), "removable": w.yes(drive, "Drive", "Removable"), "ejectable": w.yes(drive, "Drive", "Ejectable") || w.yes(drive, "Drive", "CanPowerOff"),
            "table": if table { w.text(p, "PartitionTable", "Type") } else { "" }, "system": w.system(p), "readonly": w.yes(p, "Block", "ReadOnly"),
            "free": if table { w.free(p).into_iter().map(|(o, s)| json!({ "offset": o, "size": s })).collect() } else { vec![] }, "volumes": volumes }));
    }
    disks.sort_by_key(|d| d["device"].as_str().map(String::from));
    Value::Array(disks)
}

fn on(path: &str, interface: &str, method: &str, args: &[&str]) -> Answer<Value> { call(path, &format!("org.freedesktop.UDisks2.{interface}"), method, args) }
const NO: [&str; 2] = ["a{sv}", "0"];

fn unmount(w: &World, path: &str) -> Answer<bool> {
    let mut any = false;
    for p in w.above(path) {
        for _ in w.mounts(&p) { on(&p, FS, "Unmount", &NO)?; any = true; }
    }
    Ok(any)
}
/// Something else may have been quicker, the session mounts new volumes by itself
fn mount(path: &str) -> Answer<()> {
    match on(path, FS, "Mount", &NO) { Err(e) if !e.contains("already mounted") => Err(e), _ => Ok(()) }
}
fn not_the_system(w: &World, path: &str) -> Answer<()> {
    if w.system(path) { Err("Argonix is running from it.".into()) } else if w.yes(path, "Block", "ReadOnly") { Err("It is write-protected.".into()) } else { Ok(()) }
}

fn name_fits(format: &str, name: &str) -> Answer<String> {
    let most = FORMATS.iter().find(|f| f.0 == format).ok_or("There is no such format.")?.1;
    let name = if format == "vfat" { name.trim().to_uppercase() } else { name.trim().to_string() };
    let long = if matches!(format, "exfat" | "ntfs") { name.encode_utf16().count() } else { name.len() };
    if long > most { return Err(format!("The name is too long, this format takes {most} characters.")); }
    if name.chars().any(|c| c.is_control() || c == '/' || (format == "vfat" && (!c.is_ascii() || "\"*+,.:;<=>?[\\]|".contains(c)))) {
        return Err("The name has a character this format does not take.".into());
    }
    Ok(name)
}

fn add(disk: &str, offset: u64, size: u64, format: &str, name: &str) -> Answer<()> {
    let (offset, size) = (offset.to_string(), size.to_string());
    on(disk, "PartitionTable", "CreatePartitionAndFormat", &["ttssa{sv}sa{sv}", &offset, &size, "", "", "0", format,
        "3", "label", "s", name, "take-ownership", "b", "true", "update-partition-type", "b", "true"]).map(|_| ())
}

fn fill(path: &str, format: &str, name: &str) -> Answer<()> {
    on(path, "Block", "Format", &["sa{sv}", format, "3", "label", "s", name, "take-ownership", "b", "true", "update-partition-type", "b", "true"]).map(|_| ())
}

fn erase(device: &str, format: &str, name: &str, table: Option<&str>) -> Answer<()> {
    let name = name_fits(format, name)?; let w = World::now(); let p = w.find(device)?;
    not_the_system(&w, &p)?; unmount(&w, &p)?;
    if w.has(&p, "Partition") || table.is_none() {
        return fill(&p, format, &name);
    }
    let table = table.filter(|t| ["gpt", "dos"].contains(t)).ok_or("There is no such partition map.")?;
    for q in w.parts(&p) { if !w.yes(&q, "Partition", "IsContainer") { on(&q, "Block", "Format", &["sa{sv}", "empty", "0"])?; } }
    on(&p, "Block", "Format", &["sa{sv}", table, "0"])?;
    let free = gaps(w.number(&p, "Block", "Size"), &[]);
    let &(offset, size) = free.first().ok_or("It is too small.")?;
    let mut done = add(&p, offset, size, format, &name);
    // what was at the same place before shows up again with the new partition, and the session may mount it before it is formatted
    for _ in 0..5 {
        if done.is_ok() { break; }
        std::thread::sleep(std::time::Duration::from_millis(300));
        let w = World::now(); let Some(q) = w.parts(&p).into_iter().next() else { break };
        done = unmount(&w, &q).and_then(|_| fill(&q, format, &name));
    }
    done
}

fn resize(device: &str, size: u64) -> Answer<()> {
    let w = World::now(); let p = w.find(device)?;
    if !w.has(&p, "Partition") || !w.has(&p, FS) { return Err("Its size cannot be changed.".into()); }
    let format = w.text(&p, "Block", "IdType"); let old = w.number(&p, "Partition", "Size"); let size = size / MIB * MIB;
    let can = call(&format!("{ROOT}/Manager"), "org.freedesktop.UDisks2.Manager", "CanResize", &["s", format]).map_err(|_| "The size of this format cannot be changed.")?;
    if can[0] != true { return Err("The size of this format cannot be changed.".into()); }
    // 2 and 4: smaller and larger while it is not mounted, 8 and 16: while it is
    let ways = can[1].as_u64().unwrap_or(0); let smaller = size < old; let mounted = !w.mounts(&p).is_empty();
    let (off, live) = if smaller { (ways & 2 != 0, ways & 8 != 0) } else { (ways & 4 != 0, ways & 16 != 0) };
    if !smaller {
        let at = w.number(&p, "Partition", "Offset"); let end = at + old;
        let room = w.free(w.text(&p, "Partition", "Table")).iter().find(|g| g.0 >= end && g.0 - end < 2 * MIB).map_or(0, |g| g.0 + g.1 - end);
        if size > old + room { return Err("There is not enough free space right behind it.".into()); }
    }
    let system = w.system(&p);
    if mounted && !live {
        if system || !off { return Err("Argonix is running from it, its format does not allow this now.".into()); }
        unmount(&w, &p)?;
    } else if !mounted && !off { mount(&p)?; }
    let n = size.to_string();
    let files = |n: &str| {
        // resize2fs wants it checked right before when it is not mounted
        if format.starts_with("ext") && (!mounted || !live) && World::now().mounts(&p).is_empty() { on(&p, FS, "Repair", &NO)?; }
        let v = on(&p, FS, "Resize", &["ta{sv}", n, "0"])?;
        // ntfsresize leaves the mark that Windows shall check it, and with that Linux does not mount it
        if format == "ntfs" { on(&p, FS, "Repair", &NO)?; }
        Ok(v)
    };
    let part = || on(&p, "Partition", "Resize", &["ta{sv}", &n, "0"]);
    // the partition is never smaller than what is on it
    let done = if smaller { files(&n).and_then(|_| part()) } else { part().and_then(|_| files("0")) };
    if mounted && !live { let again = mount(&p); done?; return again; }
    done.map(|_| ())
}

/// Reads all of a mounted btrfs against its checksums and changes nothing. This is how the running system is checked.
fn scrub(mount: &str) -> Answer<bool> {
    let s = Run::new("pkexec").as_person().args(["/usr/bin/btrfs", "scrub", "start", "-B", "-r", mount]).done().map_err(|e| e.to_string())?;
    match s.code { Some(0) => Ok(true), Some(3) => Ok(false), _ => Err(tail(&s.error(), 400).to_string()) }
}
/// e2fsck says with a 4 in its number that there is damage left, even where it had to give up. That is an answer, no failure.
fn damaged(format: &str, error: &str) -> bool {
    format.starts_with("ext") && error.split("exit code ").nth(1).and_then(|t| t.split(':').next()).and_then(|n| n.trim().parse::<u32>().ok()).is_some_and(|n| n & 4 != 0)
}

fn check(device: &str, repair: bool) -> Answer<bool> {
    let w = World::now(); let p = w.find(device)?; let format = w.text(&p, "Block", "IdType");
    if !w.has(&p, FS) { return Err("There is nothing on it that can be checked.".into()); }
    if w.system(&p) {
        return match w.mounts(&p).first() { Some(m) if format == "btrfs" && !repair => scrub(m), _ => Err("Argonix is running from it.".into()) };
    }
    let was = unmount(&w, &p)?;
    let look = || match on(&p, FS, "Check", &NO) { Ok(v) => Ok(v == true), Err(e) if damaged(format, &e) => Ok(false), Err(e) => Err(e) };
    let mut good = look();
    if repair && good == Ok(false) {
        // its own developers say that the automatic repair can make it worse
        good = if format == "btrfs" { Err("This format has no safe automatic repair. Copy the files to another drive, then erase it.".into()) }
            else { on(&p, FS, "Repair", &NO).and_then(|_| look()) };
    }
    if was { let again = mount(&p); if good == Ok(true) { again?; } }
    good
}

fn eject(device: &str) -> Answer<()> {
    let w = World::now(); let p = w.find(device)?;
    if w.system(&p) { return Err("Argonix is running from it.".into()); }
    unmount(&w, &p)?;
    if w.has(&p, "Loop") { return on(&p, "Loop", "Delete", &NO).map(|_| ()); }
    let drive = w.text(&p, "Block", "Drive");
    if w.yes(drive, "Drive", "CanPowerOff") { on(drive, "Drive", "PowerOff", &NO) } else { on(drive, "Drive", "Eject", &NO) }.map(|_| ())
}

// --- images

/// Whether a file lies on a device: the mount it is under is the longest one that its path starts with
fn lies_on(w: &World, path: &str, file: &Path) -> bool {
    let all: Vec<(String, String)> = w.blocks().flat_map(|p| w.mounts(p).into_iter().map(move |m| (m, p.clone()))).collect();
    let on = all.iter().filter(|(m, _)| file.starts_with(m)).max_by_key(|(m, _)| m.len()); on.is_some_and(|(_, p)| w.above(path).contains(p))
}
/// Ends with the window that started it: what was half done goes
fn watch(part: Option<PathBuf>) {
    std::thread::spawn(move || { let _ = std::io::stdin().lock().read_to_end(&mut vec![]); if let Some(p) = part { let _ = fs::remove_file(p); } std::process::exit(130); });
}
/// Passes on how far it is until it ends. What is no progress is what went wrong
fn follow(mut c: Child, progress: impl Fn(&str) -> Option<String>) -> Answer<()> {
    let mut why = String::new();
    if let Some(e) = c.stderr.take() {
        for l in BufReader::new(e).split(b'\n').map_while(Result::ok).flat_map(|l| l.split(|&b| b == b'\r').map(|l| String::from_utf8_lossy(l).into_owned()).collect::<Vec<_>>()) {
            match progress(&l) { Some(p) => say(&p), None => if !l.trim().is_empty() { why += &l; why.push('\n'); } }
        }
    }
    if c.wait().map_err(|e| e.to_string())?.success() { Ok(()) } else { Err(tail(why.trim(), 400).to_string()) }
}
/// Runs argonix-image as root. The image is opened here, with what the person may do
fn as_root(args: &[&str], from: Stdio, to: Stdio) -> Answer<()> {
    let me = std::env::current_exe().map_err(|e| e.to_string())?;
    let c = Command::new("/usr/bin/pkexec").arg(me.with_file_name("argonix-image")).args(args).stdin(from).stdout(to).stderr(Stdio::piped()).spawn().map_err(|e| e.to_string())?;
    follow(c, |l| { let mut w = l.split(' '); (matches!(w.next(), Some("read" | "write" | "check")) && w.clone().count() == 2 && w.all(|n| n.parse::<u64>().is_ok())).then(|| l.to_string()) })
}
/// 12.34% done, as xorriso says it
fn percent(l: &str) -> Option<String> {
    if !l.starts_with("xorriso : UPDATE") { return None; }
    Some(l.split_once("% done").and_then(|(b, _)| b.rsplit(' ').next()?.parse::<f64>().ok()).map_or(String::new(), |p| format!("read {:.0} 10000", p * 100.0)))
}

fn image(device: &str, file: &str, what: &str) -> Answer<()> {
    let w = World::now(); let p = w.find(device)?; let file = Path::new(file);
    let folder = file.parent().ok_or("There is no such folder.")?.canonicalize().map_err(|e| e.to_string())?; let name = file.file_name().ok_or("The image has no name.")?;
    let file = folder.join(name); let mut part = name.to_os_string(); part.push(".part"); let part = folder.join(part);
    if what != "files" {
        if w.system(&p) { return Err("Argonix is running from it. Start the computer from the installer to copy all of it.".into()); }
        if lies_on(&w, &p, &folder) { return Err("The image cannot be saved on the drive it is made of.".into()); }
    }
    let to = fs::OpenOptions::new().write(true).create(true).truncate(true).mode(0o600).custom_flags(libc::O_NOFOLLOW).open(&part).map_err(|e| format!("The image cannot be saved there: {e}"))?;
    watch(Some(part.clone()));
    let done = if what == "files" { files(&w, &p, &part, &folder) } else {
        // it must not change meanwhile
        let was = unmount(&w, &p);
        let r = was.clone().and_then(|_| as_root(&["read", &w.device(&p), if what == "disc" { "iso" } else { "all" }], Stdio::null(), to.into()));
        if was == Ok(true) { for q in w.above(&p) { if !w.mounts(&q).is_empty() { let _ = mount(&q); } } }
        r
    };
    if let Err(e) = done.and_then(|()| fs::rename(&part, &file).map_err(|e| e.to_string())) { let _ = fs::remove_file(&part); return Err(e); }
    Ok(())
}
/// A disc with the files of a volume, which any computer can read
fn files(w: &World, p: &str, part: &Path, folder: &Path) -> Answer<()> {
    let p = w.above(p).into_iter().find(|q| w.has(q, FS)).ok_or("There are no files on it.")?; let was = !w.mounts(&p).is_empty();
    if !was { mount(&p)?; }
    let now = World::now(); let all = now.mounts(&p); let from = all.iter().find(|m| *m != "/").or(all.first()).ok_or("It could not be opened.")?;
    let done = if from == "/" { Err("Argonix is running from it. Start the computer from the installer to copy all of it.".into()) }
        else if folder.starts_with(from) { Err("The image cannot be saved on the volume it is made of.".into()) }
        else {
            let label: String = w.text(&p, "Block", "IdLabel").chars().filter(|c| c.is_ascii_alphanumeric() || " _-".contains(*c)).take(32).collect();
            // files of more than 4 GB, long names, and names as Windows reads them. A + is not matched as itself
            Command::new("/usr/bin/xorriso").env("LC_ALL", "C.UTF-8").args(["-as", "mkisofs", "-iso-level", "3", "-r", "-J", "-joliet-long", "-V", if label.trim().is_empty() { "DISC" } else { label.trim() },
                "-m", "lost?found", "-m", "System Volume Information", "-m", "$RECYCLE.BIN", "-o"]).arg(part).arg(from).stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::piped()).spawn()
                .map_err(|e| format!("xorriso: {e}")).and_then(|c| follow(c, percent)).inspect(|()| say("read 10000 10000"))
        };
    if !was { let _ = unmount(&now, &p); }
    done
}

/// What cannot be written to a drive as it is
fn packed(start: &[u8], end: &[u8]) -> Option<&'static str> {
    const PACKED: [&[u8]; 6] = [b"\xfd7zXZ\0", b"\x28\xb5\x2f\xfd", b"\x1f\x8b", b"PK\x03\x04", b"BZh", b"7z\xbc\xaf"];
    if PACKED.iter().any(|m| start.starts_with(m)) { return Some("This image is compressed. Extract it in Files first."); }
    // those of virtual machines and of macOS have a form of their own
    (start.starts_with(b"QFI\xfb") || start.starts_with(b"KDMV") || start.starts_with(b"vhdxfile") || start.starts_with(b"conectix") || end.starts_with(b"koly") || end.starts_with(b"conectix")).then_some("This kind of image cannot be written to a drive. Choose an .iso or .img file.")
}
fn restore(file: &str, device: &str) -> Answer<()> {
    use std::os::unix::fs::FileExt;
    let path = Path::new(file).canonicalize().map_err(|e| format!("The image cannot be opened: {e}"))?; let f = File::open(&path).map_err(|e| format!("The image cannot be opened: {e}"))?;
    let m = f.metadata().map_err(|e| e.to_string())?; if !m.is_file() || m.len() == 0 { return Err("That is not an image.".into()); }
    let (mut start, mut end) = ([0; 8], [0; 8]); let _ = f.read_at(&mut start, 0); let _ = f.read_at(&mut end, m.len().saturating_sub(512));
    if let Some(no) = packed(&start, &end) { return Err(no.into()); }
    let w = World::now(); let p = w.find(device)?; not_the_system(&w, &p)?; let room = w.number(&p, "Block", "Size");
    if m.len() > room { return Err(format!("The image needs {:.1} GB, the drive has {:.1} GB.", m.len() as f64 / 1e9, room as f64 / 1e9)); }
    if lies_on(&w, &p, &path) { return Err("The image is on this drive. Copy it to another one first.".into()); }
    unmount(&w, &p)?; watch(None);
    as_root(&["write", &w.device(&p)], f.into(), Stdio::null())?;
    let _ = on(&p, "Block", "Rescan", &NO); Ok(())
}
fn open(file: &str) -> Answer<String> {
    let path = Path::new(file).canonicalize().map_err(|e| format!("The image cannot be opened: {e}"))?; let path = path.to_string_lossy().into_owned();
    let there = |w: &World| w.blocks().find(|p| bytes(w.get(p, "Loop", "BackingFile")) == path).cloned();
    if there(&World::now()).is_none() {
        let s = Run::new("udisksctl").args(["loop-setup", "--no-user-interaction", "--read-only", "--file", &path]).seconds(120).done().map_err(|e| e.to_string())?;
        if !s.ok() { return Err(tail(&s.error(), 300).to_string()); }
    }
    // what is on it is known a moment later
    for i in 0..15 {
        let w = World::now();
        if let Some(p) = there(&w) {
            let on: Vec<String> = if w.has(&p, FS) { vec![p.clone()] } else { w.parts(&p).into_iter().filter(|q| w.has(q, FS)).collect() };
            if !on.is_empty() || i == 14 { for q in on { if w.mounts(&q).is_empty() { mount(&q)?; } } return Ok(w.device(&p)); }
        }
        std::thread::sleep(std::time::Duration::from_millis(200));
    }
    Err("The image could not be opened.".into())
}

fn main() {
    let a = arguments(USAGE); let a: Vec<&str> = a.iter().map(String::as_str).collect();
    let number = |s: &str| s.parse::<u64>().unwrap_or_else(|_| fail(USAGE, 2));
    let done = match a[..] {
        ["list"] => { say(&list().to_string()); Ok(()) }
        ["mount", d] => World::now().find(d).and_then(|p| mount(&p)),
        ["unmount", d] => { let w = World::now(); w.find(d).and_then(|p| { if w.system(&p) { return Err("Argonix is running from it.".into()); } unmount(&w, &p).map(|_| ()) }) }
        ["eject", d] => eject(d),
        ["check", d] | ["repair", d] => check(d, a[0] == "repair").map(|good| say(if good { "good" } else { "damaged" })),
        ["erase", d, format, name] => erase(d, format, name, None),
        ["erase", d, format, name, table] => erase(d, format, name, Some(table)),
        ["add", d, offset, size, format, name] => name_fits(format, name).and_then(|name| {
            let (offset, size) = (number(offset), number(size)); let w = World::now(); let p = w.find(d)?;
            if !w.free(&p).iter().any(|g| offset >= g.0 && offset.saturating_add(size) <= g.0 + g.1) { return Err("This space is not free any more.".into()); }
            add(&p, offset, size, format, &name)
        }),
        ["delete", d] => { let w = World::now(); w.find(d).and_then(|p| {
            if !w.has(&p, "Partition") { return Err("It is a whole drive. Erase it instead.".into()); }
            not_the_system(&w, &p)?; unmount(&w, &p)?; on(&p, "Partition", "Delete", &NO).map(|_| ())
        }) }
        ["image", d, file, what @ ("exact" | "disc" | "files")] => image(d, file, what),
        ["restore", file, d] => restore(file, d),
        ["open", file] => open(file).map(|d| say(&d)),
        ["resize", d, size] => resize(d, number(size)),
        _ => fail(USAGE, 2),
    };
    if let Err(e) = done { fail(&e, 1); }
}

#[cfg(test)]
mod tests {
    use super::*;
    const G: u64 = 1 << 30;
    #[test] fn an_empty_drive_is_free() { assert_eq!(gaps(G, &[]), [(MIB, G - 2 * MIB)]); }
    #[test] fn the_room_between() {
        assert_eq!(gaps(G, &[(500 * MIB, 100 * MIB), (MIB, 99 * MIB)]), [(100 * MIB, 400 * MIB), (600 * MIB, G - 601 * MIB)]);
    }
    #[test] fn a_full_one_has_none() { assert!(gaps(G, &[(MIB, G - 2 * MIB)]).is_empty() && gaps(G, &[(MIB, G - MIB)]).is_empty() && gaps(0, &[]).is_empty()); }
    #[test] fn odd_partitions_are_not_touched() { assert_eq!(gaps(G, &[(32256, 100 * MIB)])[0].0, 101 * MIB); }
    #[test] fn names() {
        assert_eq!(name_fits("vfat", " stick ").unwrap(), "STICK");
        assert!(name_fits("vfat", "twelve chars").is_err() && name_fits("vfat", "a.b").is_err() && name_fits("ext4", "a/b").is_err() && name_fits("zfs", "a").is_err());
        assert!(name_fits("ext4", "ääääääää").is_ok() && name_fits("ext4", "äääääääää").is_err() && name_fits("exfat", "äääääääää").is_ok());
    }
    #[test] fn what_e2fsck_says() {
        assert!(damaged("ext4", "Process reported exit code 12: e2fsck") && damaged("ext4", "exit code 4: x") && !damaged("ext4", "exit code 8: x") && !damaged("vfat", "exit code 4: x") && !damaged("ext4", ""));
    }
    #[test] fn images() {
        assert_eq!(percent("xorriso : UPDATE :  12.34% done, estimate finish").as_deref(), Some("read 1234 10000")); assert_eq!((percent("xorriso : UPDATE : 5 files added").as_deref(), percent("xorriso : FAILURE : x")), (Some(""), None));
        assert!(packed(b"\x1f\x8b\x08", b"").is_some() && packed(b"", b"koly").is_some() && packed(b"\0\0\0\0", b"\0").is_none() && packed(b"EFI", b"").is_none());
        let w = World(serde_json::from_value(json!({ "/a": { "org.freedesktop.UDisks2.Block": {}, "org.freedesktop.UDisks2.Filesystem": { "MountPoints": { "data": [[47, 0]] } } }, "/b": { "org.freedesktop.UDisks2.Block": {}, "org.freedesktop.UDisks2.Filesystem": { "MountPoints": { "data": [[47, 109, 0]] } } } })).unwrap());
        assert!(lies_on(&w, "/b", Path::new("/m/x")) && !lies_on(&w, "/a", Path::new("/m/x")) && lies_on(&w, "/a", Path::new("/mm/x")));
    }
    #[test] fn paths() { assert_eq!(bytes(&json!([47, 97, 0])), "/a"); assert_eq!(bytes(&Value::Null), ""); }
}
