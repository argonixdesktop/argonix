// Updates that install themselves: whether they may, whether now is a good time, and what keeps them from being in the way
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::*;

/// There when it is wanted. Settings and the menu bar look for it too.
pub const AUTO: &str = "/var/lib/argonix/update/auto";
const POWER: &str = "/sys/class/power_supply";
const MODULES: &str = "/usr/lib/modules";
/// In a folder of modules that was only kept for the kernel that runs.
const KEPT: &str = "kept-until-restart";

pub fn wanted() -> bool { Path::new(AUTO).exists() }

/// Whether the computer itself, not a mouse, runs from its battery.
fn on_battery(at: &str) -> bool {
    std::fs::read_dir(at).into_iter().flatten().flatten().any(|e| {
        let is = |n: &str, v: &str| read(e.path().join(n)).is_ok_and(|t| t.trim() == v);
        is("type", "Battery") && !is("scope", "Device") && is("status", "Discharging")
    })
}
/// NetworkManager's word for a connection that costs: 1 yes, 3 it seems so.
fn metered(said: &str) -> bool { matches!(said.trim(), "u 1" | "u 3") }

/// Why it has to wait, or nothing: battery, metered, or snapshot, an earlier state of the system.
pub fn held() -> Option<&'static str> {
    if read("/proc/cmdline").unwrap_or_default().contains("argonix_snapshot=") { return Some("snapshot"); }
    if on_battery(POWER) { return Some("battery"); }
    let nm = "org.freedesktop.NetworkManager";
    let s = run("busctl", &["--timeout=5", "get-property", nm, "/org/freedesktop/NetworkManager", nm, "Metered"]);
    if s.is_ok_and(|s| s.ok() && metered(&s.text())) { Some("metered") } else { None }
}

/// The modules of the kernel that runs. A new kernel takes them away, and until the restart no new USB stick would open.
pub struct Modules { now: PathBuf, aside: PathBuf }
impl Modules {
    pub fn keep() -> Option<Self> { Self::keep_in(Path::new(MODULES), read("/proc/sys/kernel/osrelease").ok()?.trim()) }
    fn keep_in(all: &Path, release: &str) -> Option<Self> {
        if release.is_empty() || release.contains('/') { return None; }
        let m = Modules { now: all.join(release), aside: all.join(format!(".{release}.kept")) };
        // those of an earlier update, which nothing runs any more
        for e in std::fs::read_dir(all).ok()?.flatten() { if e.path() != m.now && e.path().join(KEPT).exists() { let _ = gone(e.path()); } }
        gone(&m.aside).ok()?;
        if !m.now.join("pkgbase").exists() { return None; }
        // the same files under a second name: takes no room and no time
        let done = run("cp", &["-al", "--", m.now.to_str()?, m.aside.to_str()?]).is_ok_and(|s| s.ok());
        if !done { let _ = gone(&m.aside); }
        done.then_some(m)
    }
    pub fn give_back(self) -> io::Result<()> {
        if self.now.join("pkgbase").exists() { return gone(&self.aside); }
        // without these two nothing takes it for a kernel that can be started
        gone(self.aside.join("vmlinuz"))?; gone(self.aside.join("pkgbase"))?;
        put(self.aside.join(KEPT), "", 0o644)?;
        gone(&self.now)?;
        std::fs::rename(&self.aside, &self.now)
    }
}

extern "C" fn later(_: libc::c_int) {}
/// From here on a shutdown waits until the packages are on: systemd asks only this program to end, and it goes on.
pub fn finish_first() {
    // SAFETY: the handler does nothing. It is a handler and not SIG_IGN, as programs that are started would inherit that
    unsafe { libc::signal(libc::SIGTERM, later as extern "C" fn(libc::c_int) as libc::sighandler_t); }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn folder() -> Folder { Folder::new(std::env::temp_dir().to_str().unwrap()).unwrap() }
    #[test]
    fn power_and_network() {
        let t = folder(); let at = t.at("");
        let supply = |n: &str, files: &[(&str, &str)]| for (f, v) in files { put(t.path().join(n).join(f), &format!("{v}\n"), 0o644).unwrap(); };
        assert!(!on_battery(&at) && !on_battery("/nowhere"));
        supply("mouse", &[("type", "Battery"), ("scope", "Device"), ("status", "Discharging")]); assert!(!on_battery(&at));
        supply("BAT0", &[("type", "Battery"), ("status", "Charging")]); assert!(!on_battery(&at));
        supply("BAT0", &[("status", "Discharging")]); assert!(on_battery(&at));
        assert!(metered("u 1\n") && metered("u 3\n") && !metered("u 4\n") && !metered("u 0") && !metered("u 2") && !metered(""));
    }
    #[test]
    fn modules_stay() {
        let t = folder(); let all = t.path(); let is = |p: &str| all.join(p).exists();
        let kernel = |r: &str| for f in ["pkgbase", "vmlinuz", "kernel/usb.ko"] { put(all.join(r).join(f), r, 0o644).unwrap(); };
        // a new kernel took the old one's away
        kernel("1"); let m = Modules::keep_in(all, "1").unwrap(); gone(all.join("1")).unwrap(); kernel("2"); m.give_back().unwrap();
        assert!(is("1/kernel/usb.ko") && !is("1/pkgbase") && !is("1/vmlinuz") && !is(".1.kept") && is("2/pkgbase"));
        // another update before the restart leaves them, one after it clears up
        assert!(Modules::keep_in(all, "1").is_none() && is("1/kernel/usb.ko"));
        let m = Modules::keep_in(all, "2").unwrap(); assert!(!is("1"));
        // and nothing changes when the kernel stayed
        m.give_back().unwrap(); assert!(is("2/pkgbase") && is("2/vmlinuz") && !is(".2.kept") && !is("2/kept-until-restart"));
        assert!(Modules::keep_in(all, "../x").is_none() && Modules::keep_in(all, "").is_none());
    }
}
