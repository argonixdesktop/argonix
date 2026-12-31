// Whether the desktop still runs with what comes, and what has to happen before all of it is in use
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::*;
use std::collections::{BTreeSet, HashMap, HashSet};
use std::os::unix::fs::MetadataExt;

const OURS: &str = "/usr/lib/argonix/";

fn number(b: &[u8], at: u64, size: usize) -> Option<u64> {
    let at = usize::try_from(at).ok()?; let mut n = [0u8; 8];
    n[..size].copy_from_slice(b.get(at..at.checked_add(size)?)?);
    Some(u64::from_le_bytes(n))
}
/// The libraries a program asks for, from its dynamic section. 64 bits, little endian: all that Argonix is made of.
fn needs(b: &[u8]) -> Option<BTreeSet<String>> {
    if b.get(..6)? != b"\x7fELF\x02\x01" { return None; }
    let (at, size, n) = (number(b, 32, 8)?, number(b, 54, 2)?, number(b, 56, 2)?);
    let mut parts = vec![];
    for i in 0..n { let p = at.checked_add(i * size)?; parts.push((number(b, p, 4)?, number(b, p.checked_add(8)?, 8)?, number(b, p.checked_add(16)?, 8)?, number(b, p.checked_add(32)?, 8)?)); }
    let place = |v: u64| parts.iter().find(|q| q.0 == 1 && v >= q.2 && v - q.2 < q.3).and_then(|q| q.1.checked_add(v - q.2));
    let Some(&(_, from, _, len)) = parts.iter().find(|q| q.0 == 2) else { return Some(BTreeSet::new()) };
    let mut entries = vec![];
    for i in 0..len / 16 {
        let p = from.checked_add(i * 16)?; let e = (number(b, p, 8)?, number(b, p.checked_add(8)?, 8)?);
        if e.0 == 0 { break; }
        entries.push(e);
    }
    let Some(names) = entries.iter().find(|e| e.0 == 5).and_then(|e| place(e.1)) else { return Some(BTreeSet::new()) };
    entries.iter().filter(|e| e.0 == 1).map(|e| {
        let s = b.get(usize::try_from(names.checked_add(e.1)?).ok()?..)?; let end = s.iter().position(|c| *c == 0)?;
        String::from_utf8(s[..end].to_vec()).ok()
    }).collect()
}

/// Libraries that the desktop needs and that would be gone. COME are the packages to come.
pub fn fits(come: &[String]) -> Res<Vec<String>> {
    let mut new = HashMap::new();
    for p in come {
        let info = ok("bsdtar", &["-xOf", p, ".PKGINFO"])?;
        new.insert(info.lines().find_map(|l| l.strip_prefix("pkgname = ")).ok_or_else(|| Trouble::new("failed", format!("{p} is no package")))?.to_string(), p.as_str());
    }
    let (mut want, mut own) = (BTreeSet::new(), HashSet::new());
    // each of our packages as it will be, the new one or the one that stays
    for n in ok("pacman", &["-Qq"])?.lines().filter(|n| *n == "argonix" || n.starts_with("argonix-")) {
        let t = Folder::new(HERE)?;
        let paths: Vec<PathBuf> = if let Some(p) = new.get(n) { ok("bsdtar", &["-xf", p, "-C", &t.at("")])?; files(t.path()).into_iter().map(|f| f.0).collect() }
            else { ok("pacman", &["-Qlq", n])?.lines().filter(|l| !l.ends_with('/')).map(PathBuf::from).collect() };
        for p in paths {
            if let Some(n) = p.file_name() { own.insert(n.to_string_lossy().into_owned()); }
            if !std::fs::symlink_metadata(&p).is_ok_and(|m| m.is_file()) { continue; }
            let mut start = [0u8; 4];
            if !std::fs::File::open(&p).and_then(|mut f| io::Read::read_exact(&mut f, &mut start)).is_ok() || start != *b"\x7fELF" { continue; }
            // one of 32 bits has libraries of its own, which are not looked at
            want.extend(needs(&std::fs::read(&p)?).unwrap_or_default());
        }
    }
    // what is there now, without what is replaced, and with what comes
    let there = run("pacman", &["-Qq"])?.text(); let there: HashSet<&str> = there.lines().collect();
    let replaced: Vec<&str> = new.keys().map(String::as_str).filter(|n| there.contains(n)).collect();
    let old = if replaced.is_empty() { String::new() } else { ok("pacman", &[&["-Qlq"], &replaced[..]].concat())? };
    let old: HashSet<&str> = old.lines().collect(); let mut have = HashSet::new();
    for e in std::fs::read_dir("/usr/lib")?.flatten() {
        let n = e.file_name().to_string_lossy().into_owned();
        if n.contains(".so") && !old.contains(format!("/usr/lib/{n}").as_str()) { have.insert(n); }
    }
    for p in new.values() { have.extend(ok("bsdtar", &["-tf", p])?.lines().filter_map(|f| f.strip_prefix("usr/lib/")).filter(|f| !f.contains('/') && f.contains(".so")).map(String::from)); }
    Ok(want.into_iter().filter(|w| !have.contains(w) && !own.contains(w)).collect())
}

/// Whether it is only used from a start on, and by this computer. New firmware can wait for the next start that comes anyway.
fn starts_with(n: &str, processor: &str, nvidia: bool) -> bool {
    if n.ends_with("-ucode") { return match n { "amd-ucode" => processor.contains("AuthenticAMD"), "intel-ucode" => processor.contains("GenuineIntel"), _ => false }; }
    if n.contains("nvidia") { return nvidia && !n.starts_with("linux-firmware"); }
    let kind = |r: &str| ["cachyos", "zen", "lts", "hardened", "rt"].iter().any(|k| r.starts_with(k));
    (n == "linux" || n.strip_prefix("linux-").is_some_and(kind)) && !n.ends_with("-headers") && !n.ends_with("-docs")
}
const CORE: [&str; 10] = ["systemd", "systemd-libs", "glibc", "dbus", "dbus-broker", "dbus-broker-units", "dbus-units", "polkit", "cryptsetup", "device-mapper"];

/// Whether a program still runs with files that are not there any more.
fn replaced(maps: &str) -> bool { maps.lines().any(|l| l.ends_with(" (deleted)") && (l.contains(" /usr/lib/") || l.contains(" /usr/bin/"))) }
/// restart, logout or nothing. A package only counts when this computer runs what was in it.
pub fn afterwards(names: &[String]) -> Option<&'static str> {
    let (cpu, nvidia) = (read("/proc/cpuinfo").unwrap_or_default(), Path::new("/proc/driver/nvidia/version").exists());
    let maps = |p: &str| replaced(&read(format!("/proc/{p}/maps")).unwrap_or_default());
    let modules = Path::new("/usr/lib/modules").join(read("/proc/sys/kernel/osrelease").unwrap_or_default().trim());
    if names.iter().any(|n| starts_with(n, &cpu, nvidia) || CORE.contains(&n.as_str())) || !modules.join("pkgbase").exists() || maps("1") { return Some("restart"); }
    for e in std::fs::read_dir("/proc").into_iter().flatten().flatten() {
        let p = e.file_name().to_string_lossy().into_owned();
        if !p.bytes().all(|c| c.is_ascii_digit()) { continue; }
        let (Ok(m), Ok(exe)) = (e.metadata(), std::fs::read_link(e.path().join("exe"))) else { continue };
        // the desktop and its helpers, not a browser that is open: that one is new when it is opened again
        let exe = exe.to_string_lossy(); let n = name(exe.strip_suffix(" (deleted)").unwrap_or(&exe));
        if m.uid() >= 1000 && (exe.starts_with(OURS) || ["pipewire", "wireplumber", "pipewire-pulse", "Xwayland"].contains(&n)) && maps(&p) { return Some("logout"); }
    }
    None
}
/// Whether the restart should not wait long: programs that draw with NVIDIA start no more when its driver is newer than what runs.
pub fn soon() -> bool {
    let runs = read("/sys/module/nvidia/version").unwrap_or_default(); let runs = runs.trim();
    !runs.is_empty() && !Path::new(&format!("/usr/lib/libnvidia-glcore.so.{runs}")).exists()
}
pub fn sessions() -> Vec<String> {
    run("loginctl", &["list-sessions", "--no-legend"]).map(|s| s.text().lines().filter_map(|l| Some(l.split_whitespace().next()?.to_string())).collect()).unwrap_or_default()
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn what_programs_need() {
        // the same as readelf says, for programs of the system
        for p in ["/usr/bin/bash", "/usr/bin/curl", "/usr/lib/libcrypto.so.3"] {
            let t = Run::new("readelf").args(["-dW", p]).done().unwrap().text();
            let want: BTreeSet<String> = t.lines().filter(|l| l.contains("(NEEDED)")).filter_map(|l| Some(l.split_once('[')?.1.trim_end_matches(']').to_string())).collect();
            let b = std::fs::read(p).unwrap(); assert_eq!(needs(&b), Some(want.clone()), "{p}"); assert!(!want.is_empty());
            // and nothing bad from broken ones
            for n in (0..b.len().min(70000)).step_by(97) { needs(&b[..n]); }
            let mut c = b.clone(); for i in 0..4000 { c[i] ^= (i * 31) as u8 | 1; if i > 6 { needs(&c); } }
            let mut d = b; for i in 32..2000 { let o = d[i]; for v in [0, 0x7f, 0xff] { d[i] = v; needs(&d); } d[i] = o; }
        }
    }
    #[test]
    fn what_needs_a_start() {
        let s = |n| starts_with(n, "vendor_id : AuthenticAMD", true);
        for n in ["linux", "linux-cachyos", "linux-cachyos-lts", "linux-zen", "amd-ucode", "nvidia-utils", "linux-cachyos-nvidia-open"] { assert!(s(n), "{n}"); }
        for n in ["linux-firmware", "linux-firmware-nvidia", "linux-cachyos-headers", "linux-api-headers", "intel-ucode", "x-ucode", "util-linux", "bash"] { assert!(!s(n), "{n}"); }
        assert!(!starts_with("nvidia-utils", "", false));
        assert!(replaced("7f-8 r-xp 0 0:1 2   /usr/lib/libc.so.6 (deleted)\n") && !replaced("7f-8 rw-s 0 0:1 2   /dev/shm/x (deleted)\n7f-8 r-xp 0 0:1 2   /usr/lib/libc.so.6\n"));
    }
}
