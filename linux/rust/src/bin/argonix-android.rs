// argonix-android - Android programs on Argonix: sets Waydroid up, tells Android how large its windows are, installs .apk files
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::{Run, arguments, fail, is_root, say, tail, unlock};
use serde_json::{Value, json};
use sha2::{Digest, Sha256};
use std::collections::{BTreeMap, VecDeque};
use std::fs::{self, File, OpenOptions};
use std::io::{BufRead, BufReader, Read, Write};
use std::os::fd::{AsRawFd, FromRawFd, OwnedFd};
use std::os::unix::fs::{FileExt, MetadataExt, OpenOptionsExt, PermissionsExt, symlink};
use std::os::unix::process::CommandExt;
use std::os::unix::net::{UnixDatagram, UnixListener, UnixStream};
use std::path::{Path, PathBuf};
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering::Relaxed};
use std::sync::mpsc::{Receiver, channel};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

const USAGE: &str = "argonix-android - Android programs on Argonix, by Waydroid
usage: argonix-android on              loads Waydroid and Android with Google Play and sets them up, in the background (root)
       argonix-android off [--data]    removes them again, with --data also the programs and what they stored (root)
       argonix-android open PACKAGE    opens a program, and starts Android before that if need be
       argonix-android install FILE    installs an .apk, .apks, .apkm or .xapk file. Says how it went as JSON
       argonix-android remove PACKAGE  removes a program
       argonix-android restart         ends all of Android and starts it anew, when it hangs or crashed
       argonix-android quit PACKAGE    ends a program at once, whatever it is doing
       argonix-android begin           waits until Android is set up, starts it, gets the number under which Google registers it and says
                                       when that is there. Goes on until somebody has signed in to the Play Store
       argonix-android store           opens the Play Store. Before the first sign-in it looks anew whether Google knows this computer
       argonix-android stay on|off     whether Android runs from the login on, for its notifications, or sleeps when no program of it is open
       argonix-android tidy [--data]   takes the programs of an Android that is gone out of the Launchpad, with --data also its number
       argonix-android fetch | serve   what the two services run";
const PLACE: &str = "/var/lib/argonix/android";
const STATE: &str = "/run/argonix-android/setup";
const WINDOWS: &str = "/run/argonix-android/windows";
const APPS: &str = "/run/argonix-android/apps";
const CONFIG: &str = "/var/lib/waydroid/waydroid.cfg";
const SESSION: &str = "argonix-android-session.service";
const CHANNELS: [(&str, &str); 2] = [("system.img", "https://ota.waydro.id/system/lineage/waydroid_x86_64/GAPPS.json"), ("vendor.img", "https://ota.waydro.id/vendor/waydroid_x86_64/MAINLINE.json")];
// the Android all this was tried with. A newer one comes with an update of Argonix
const ANDROID: &str = "lineage-20.";
// the first lets SourceForge choose. Which one is fast differs from place to place, so all of them are asked and the fast ones do more
const MIRRORS: [&str; 5] = ["downloads", "psychz.dl", "pilotfiber.dl", "phoenixnap.dl", "netcologne.dl"];
const PIECE: u64 = 16 << 20;
const ROOM: u64 = 8 << 30;
const LARGEST_APP: u64 = 8 << 30;

type Answer<T> = Result<T, String>;
fn io<T>(r: std::io::Result<T>) -> Answer<T> { r.map_err(|e| e.to_string()) }

/// com.example.app. Goes into commands of a shell, so nothing else may be in it
fn good_package(p: &str) -> bool { (1..=200).contains(&p.len()) && p.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'.' || c == b'_') && !p.starts_with('.') }

fn store(to: &Path, text: &[u8], mode: u32) -> Answer<()> {
    let part = to.with_extension("part");
    let _ = fs::remove_file(&part);
    let mut f = io(OpenOptions::new().write(true).create_new(true).mode(mode).open(&part))?;
    io(f.write_all(text))?; io(f.set_permissions(fs::Permissions::from_mode(mode)))?; io(fs::rename(&part, to))
}
/// What Settings shows. PART is of this step
fn state(step: &str, part: f64, trouble: &str) {
    let at = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_secs());
    let _ = fs::create_dir_all("/run/argonix-android");
    let _ = store(Path::new(STATE), json!({"step": step, "part": part, "trouble": trouble, "time": at}).to_string().as_bytes(), 0o644);
}

// ---- setting up

struct Image { url: String, id: String, size: u64, zip: PathBuf, img: &'static str }

fn image(img: &'static str, text: &str) -> Answer<Image> {
    let v: Value = serde_json::from_str(text).map_err(|_| "offline")?;
    let newest = v["response"].as_array().into_iter().flatten().filter(|r| r["filename"].as_str().is_some_and(|f| f.starts_with(ANDROID)))
        .max_by_key(|r| r["datetime"].as_u64().unwrap_or(0)).ok_or("source")?;
    let (name, url, id) = (newest["filename"].as_str().unwrap_or(""), newest["url"].as_str().unwrap_or(""), newest["id"].as_str().unwrap_or(""));
    let plain = |t: &str| t.bytes().all(|c| c.is_ascii_alphanumeric() || b"._-/".contains(&c)) && !t.contains("..");
    // https://sourceforge.net/projects/waydroid/files/images/.../NAME.zip/download, of which the middle is the same on every mirror
    let path = url.strip_prefix("https://sourceforge.net/projects/waydroid/files/").map(|p| p.trim_end_matches("/download")).filter(|p| plain(p) && p.ends_with(name)).ok_or("source")?;
    let size = newest["size"].as_u64().filter(|s| (1 << 20..8 << 30).contains(s)).ok_or("source")?;
    if name.contains('/') || !plain(name) || id.len() != 64 || !id.bytes().all(|c| c.is_ascii_hexdigit()) { return Err("source".into()); }
    Ok(Image { url: path.into(), id: id.to_lowercase(), size, zip: Path::new(PLACE).join(name), img })
}

/// Pieces of one file from several servers at once: a slow one gets fewer, one that fails three times no more. What was there before
/// an interruption is not loaded again. The sum over the whole file says in the end whether it is the right one
fn load(image: &Image, done: &AtomicU64, tick: &(dyn Fn() + Sync)) -> Answer<()> {
    let list = image.zip.with_extension("pieces");
    let kept: Vec<u64> = fs::read_to_string(&list).ok().filter(|t| t.lines().next() == Some(&image.id) && image.zip.exists())
        .map(|t| t.lines().skip(1).filter_map(|l| l.parse().ok()).collect()).unwrap_or_default();
    let f = io(OpenOptions::new().read(true).write(true).create(true).truncate(kept.is_empty()).mode(0o600).open(&image.zip))?;
    io(f.set_len(image.size))?;
    if kept.is_empty() { io(fs::write(&list, format!("{}\n", image.id)))?; }
    let log = Mutex::new(io(OpenOptions::new().append(true).open(&list))?);
    let length = |n: u64| PIECE.min(image.size - n * PIECE);
    let all = image.size.div_ceil(PIECE);
    let left: Mutex<VecDeque<u64>> = Mutex::new((0..all).filter(|n| !kept.contains(n)).collect());
    done.fetch_add(kept.iter().filter(|n| **n < all).map(|n| length(*n)).sum(), Relaxed);
    let missing = AtomicU64::new(left.lock().unwrap().len() as u64);
    let full = AtomicBool::new(false);
    std::thread::scope(|s| {
        for mirror in MIRRORS {
            let (left, missing, full, log, f) = (&left, &missing, &full, &log, &f);
            s.spawn(move || {
                let mut failed = 0;
                while failed < 3 && missing.load(Relaxed) > 0 && !full.load(Relaxed) {
                    let Some(n) = left.lock().unwrap().pop_front() else { std::thread::sleep(Duration::from_millis(300)); continue };
                    let (from, size) = (n * PIECE, length(n));
                    // one that crawls gives its piece to another
                    let got = Run::new("curl").args(["-sfL", "--proto", "=https", "--proto-redir", "=https", "--connect-timeout", "10", "--speed-limit", "150000", "--speed-time", "15",
                        "--max-filesize", &size.to_string(), "-r", &format!("{from}-{}", from + size - 1), &format!("https://{mirror}.sourceforge.net/project/waydroid/{}", image.url)]).seconds(300).done();
                    match got {
                        Ok(said) if said.ok() && said.out.len() as u64 == size => {
                            if f.write_all_at(&said.out, from).is_err() { full.store(true, Relaxed); break; }
                            let _ = writeln!(log.lock().unwrap(), "{n}");
                            missing.fetch_sub(1, Relaxed); done.fetch_add(size, Relaxed); tick(); failed = 0;
                        }
                        _ => { left.lock().unwrap().push_front(n); failed += 1; std::thread::sleep(Duration::from_secs(1)); }
                    }
                }
            });
        }
    });
    if full.load(Relaxed) { return Err("space".into()); }
    if missing.load(Relaxed) > 0 { return Err("offline".into()); }
    Ok(())
}
fn sum(path: &Path) -> Answer<String> {
    let mut f = io(File::open(path))?; let mut h = Sha256::new(); let mut b = vec![0; 1 << 20];
    loop { let n = io(f.read(&mut b))?; if n == 0 { break; } h.update(&b[..n]); }
    Ok(h.finalize().iter().map(|b| format!("{b:02x}")).collect())
}
fn free(path: &str) -> u64 {
    let Ok(c) = std::ffi::CString::new(path) else { return 0 };
    // SAFETY: a zeroed statvfs is a valid one, and the call only fills it in
    unsafe { let mut s: libc::statvfs = std::mem::zeroed(); if libc::statvfs(c.as_ptr(), &mut s) == 0 { s.f_bavail * s.f_frsize } else { 0 } }
}
/// Everything of [properties] is Argonix's. The same key twice, and Waydroid does not start
fn configured(old: &str, language: Option<&str>) -> String {
    let mut out = String::new(); let mut inside = false;
    for l in old.lines() {
        if l.starts_with('[') { inside = l.trim() == "[properties]"; }
        if !inside { out.push_str(l); out.push('\n'); }
    }
    out + "[properties]\npersist.waydroid.multi_windows = true\npersist.wm.debug.caption_on_shell = true\n" + &language.map_or(String::new(), |l| format!("persist.sys.locale = {l}\n"))
}

fn fetch() -> Answer<()> {
    state("look", 0., "");
    let _ = Run::new("modprobe").args(["-a", "binder_linux"]).done();
    if !fs::read_to_string("/proc/filesystems").unwrap_or_default().contains("binder") && !Path::new("/dev/binder").exists() { return Err("kernel".into()); }
    if !Path::new(PLACE).exists() {
        io(fs::create_dir_all("/var/lib/argonix"))?;
        // on btrfs a volume of its own, or every snapshot of the system keeps the gigabytes of an Android that was removed
        if !Run::new("btrfs").args(["subvolume", "create", PLACE]).done().is_ok_and(|s| s.ok()) { io(fs::create_dir_all(PLACE))?; }
    }
    io(fs::set_permissions(PLACE, fs::Permissions::from_mode(0o755)))?;
    let images = Path::new(PLACE).join("images");
    if !CHANNELS.iter().all(|(n, _)| images.join(n).exists()) {
        if free(PLACE) < ROOM { return Err("space".into()); }
        let mut found = vec![];
        for (img, url) in CHANNELS {
            let said = io(Run::new("curl").args(["-sfL", "--proto", "=https", "--max-time", "30", "--max-filesize", "1000000", url]).seconds(40).done())?;
            if !said.ok() { return Err("offline".into()); }
            found.push(image(img, &said.text())?);
        }
        let all: u64 = found.iter().map(|i| i.size).sum(); let done = AtomicU64::new(0);
        let tick = || state("load", done.load(Relaxed) as f64 / all as f64, "");
        tick();
        for i in &found {
            load(i, &done, &tick)?;
            if sum(&i.zip)? != i.id { let _ = fs::remove_file(&i.zip); let _ = fs::remove_file(i.zip.with_extension("pieces")); return Err("damaged".into()); }
        }
        let new = Path::new(PLACE).join("images.new");
        let _ = fs::remove_dir_all(&new); io(fs::create_dir(&new))?;
        for (n, i) in found.iter().enumerate() {
            state("unpack", n as f64 * 0.8, "");
            let said = io(Run::new("bsdtar").args(["--no-same-owner", "--no-same-permissions", "-xf", &i.zip.to_string_lossy(), "-C", &new.to_string_lossy(), i.img]).done())?;
            if !said.ok() || !fs::symlink_metadata(new.join(i.img)).is_ok_and(|m| m.is_file()) { return Err(if free(PLACE) < 1 << 28 { "space" } else { "damaged" }.into()); }
        }
        let _ = fs::remove_dir_all(&images); io(fs::rename(&new, &images))?;
        for i in &found { let _ = fs::remove_file(&i.zip); let _ = fs::remove_file(i.zip.with_extension("pieces")); }
    }
    // the archive names an owner, and Android is what is in them: nobody but root may change them
    for (n, _) in CHANNELS { io(std::os::unix::fs::chown(images.join(n), Some(0), Some(0)))?; io(fs::set_permissions(images.join(n), fs::Permissions::from_mode(0o644)))?; }
    state("install", 0., "");
    let addon = "/usr/lib/argonix/bin/argonix-addon";
    let said = io(Run::from({ let mut c = Command::new(addon); c.args(["install", "android"]); c }).done())?;
    if !said.ok() { eprintln!("{}", tail(&said.error(), 600)); return Err("package".into()); }
    // Waydroid takes images from there and then never loads any itself
    io(fs::create_dir_all("/etc/waydroid-extra"))?;
    let link = Path::new("/etc/waydroid-extra/images");
    if fs::symlink_metadata(link).is_ok_and(|m| m.is_symlink()) { io(fs::remove_file(link))?; }
    io(symlink(&images, link))?;
    state("install", 0.5, "");
    let waydroid = |a: &[&str]| -> Answer<()> {
        let said = io(Run::new("waydroid").args(a).seconds(120).done())?;
        if said.ok() { Ok(()) } else { eprintln!("{}", tail(&said.error(), 600)); Err("setup".into()) }
    };
    waydroid(&["init", "-f"])?;
    let old = io(fs::read_to_string(CONFIG))?;
    store(Path::new(CONFIG), configured(&old, language().as_deref()).as_bytes(), 0o644)?;
    waydroid(&["upgrade", "--offline"])?;
    for a in [["daemon-reload", "--quiet"], ["enable", "argonix-android.service"]] { let _ = Run::new("systemctl").args(a).seconds(60).done(); }
    io(fs::write(Path::new(PLACE).join("ready"), ""))?;
    state("ready", 1., "");
    Ok(())
}

/// The folder NAME in FOLDER, with no link followed: root goes through a home where somebody else may change them
fn inside(folder: &File, name: &str) -> Answer<File> {
    let c = std::ffi::CString::new(name).map_err(|e| e.to_string())?;
    // SAFETY: the name ends with a zero, and the number that comes back is a new file that belongs to nobody else
    unsafe {
        let n = libc::openat(folder.as_raw_fd(), c.as_ptr(), libc::O_RDONLY | libc::O_DIRECTORY | libc::O_NOFOLLOW | libc::O_CLOEXEC);
        if n < 0 { Err(std::io::Error::last_os_error().to_string()) } else { Ok(OwnedFd::from_raw_fd(n).into()) }
    }
}
fn home_of(uid: u32) -> Option<PathBuf> {
    let said = Run::new("getent").args(["passwd", &uid.to_string()]).seconds(5).done().ok()?.text();
    said.trim().split(':').nth(5).map(PathBuf::from).filter(|h| h.is_absolute() && h.components().count() > 2)
}
fn off(data: bool) -> Answer<()> {
    let ctl = |a: &[&str]| { let _ = Run::new("systemctl").args(a).seconds(60).done(); };
    ctl(&["stop", "argonix-android-setup.service", "waydroid-container.service", "argonix-android.service"]);
    ctl(&["disable", "argonix-android.service"]);
    if Run::new("pacman").args(["-Q", "waydroid"]).done().is_ok_and(|s| s.ok()) {
        let said = io(Run::from({ let mut c = Command::new("/usr/lib/argonix/bin/argonix-addon"); c.args(["remove", "android"]); c }).done())?;
        if !said.ok() { return Err(tail(&said.error(), 600).into()); }
    }
    // the session of the user ends with it and calls the container once more, which wakes that again
    ctl(&["stop", "waydroid-container.service"]);
    // what is mounted there would be emptied with it
    if fs::read_to_string("/proc/self/mounts").unwrap_or_default().lines().any(|l| l.split(' ').nth(1).is_some_and(|p| p.starts_with("/var/lib/waydroid"))) { return Err("Android did not stop".into()); }
    for d in ["/var/lib/waydroid", "/etc/waydroid-extra"] { let _ = fs::remove_dir_all(d); }
    if !Run::new("btrfs").args(["subvolume", "delete", PLACE]).done().is_ok_and(|s| s.ok()) { let _ = fs::remove_dir_all(PLACE); }
    let _ = fs::remove_file(STATE);
    if data {
        let uid: u32 = std::env::var("PKEXEC_UID").ok().and_then(|u| u.parse().ok()).ok_or("whose data?")?;
        let home = io(File::open(home_of(uid).ok_or("no home folder")?))?;
        if io(home.metadata())?.uid() != uid { return Err("not their home folder".into()); }
        if let Ok(share) = inside(&home, ".local").and_then(|l| inside(&l, "share")) {
            let at = PathBuf::from(format!("/proc/self/fd/{}/waydroid", share.as_raw_fd()));
            if fs::symlink_metadata(&at).is_ok_and(|m| m.is_dir()) { io(fs::remove_dir_all(&at))?; }
        }
    }
    Ok(())
}

// ---- the service beside a running Android

/// A shell in Android that stays: a command takes 8 ms in it, and 150 with one of its own
struct Shell { child: Child, to: ChildStdin, from: Receiver<String> }
fn attached() -> Command {
    let mut c = Command::new("/usr/bin/lxc-attach");
    c.env_clear().env("PATH", "/usr/bin").args(["-P", "/var/lib/waydroid/lxc", "-n", "waydroid", "--clear-env", "--", "/system/bin/sh"]);
    c
}
impl Shell {
    fn new() -> Answer<Self> {
        let mut child = io(attached().stdin(Stdio::piped()).stdout(Stdio::piped()).stderr(Stdio::null()).spawn())?;
        let to = child.stdin.take().ok_or("no input")?;
        let out = child.stdout.take().ok_or("no output")?;
        let (send, from) = channel();
        std::thread::spawn(move || { for l in BufReader::new(out).split(b'\n').map_while(Result::ok) { if send.send(String::from_utf8_lossy(&l).trim_end_matches('\r').to_string()).is_err() { break; } } });
        Ok(Shell { child, to, from })
    }
    /// What it said, errors too. One that does not answer is given up, with the shell
    fn run(&mut self, command: &str, seconds: u64) -> Answer<String> {
        io(writeln!(self.to, "{{ {command}; }} 2>&1 < /dev/null; echo; echo @@"))?;
        let until = Instant::now() + Duration::from_secs(seconds); let mut said = String::new();
        loop {
            let l = self.from.recv_timeout(until.saturating_duration_since(Instant::now())).map_err(|_| "Android does not answer")?;
            if l == "@@" { return Ok(said.trim().to_string()); }
            said.push_str(&l); said.push('\n');
        }
    }
}
impl Drop for Shell { fn drop(&mut self) { let _ = self.child.kill(); let _ = self.child.wait(); } }

/// The desktop draws title bars, shadows and movement itself, and takes the edges to resize a window. It has a keyboard, on the screen
/// too for tablets, so Android's stays away. Its title bar of 0 would be one without an end and take every click, so it has 1 (0x100 is
/// one pixel, 1 is none), which the compositor cuts off
/// Programs made for one size only would leave their window and fill the display when it is resized, so all of them may be
const STYLE: &str = "settings put global force_resizable_activities 1; settings put global enable_non_resizable_multi_window 1; settings put secure show_ime_with_hard_keyboard 0; settings put global render_shadows_in_compositor 1; settings put global window_animation_scale 0; settings put global transition_animation_scale 0; \
for d in decor_shadow_focused_thickness decor_shadow_unfocused_thickness resize_corner resize_handle; do \
cmd overlay fabricate --target com.android.systemui --name Argonix_$d com.android.systemui:dimen/freeform_$d 0x05 0x00000001; cmd overlay enable --user 0 com.android.shell:Argonix_$d; done; \
cmd overlay fabricate --target com.android.systemui --name Argonix_caption com.android.systemui:dimen/freeform_decor_caption_height 0x05 0x00000100; cmd overlay enable --user 0 com.android.shell:Argonix_caption";

/// de-DE for LANG=de_DE.UTF-8, where it is a language at all
fn language() -> Option<String> {
    let text = fs::read_to_string("/etc/locale.conf").ok()?;
    let l = text.lines().find_map(|l| l.strip_prefix("LANG="))?.trim_matches('"').split(['.', '@']).next()?.replace('_', "-");
    (l.len() == 5 && l.bytes().enumerate().all(|(n, c)| if n == 2 { c == b'-' } else { c.is_ascii_alphabetic() })).then_some(l)
}
/// America/Chicago
fn zone() -> Option<String> {
    let l = fs::canonicalize("/etc/localtime").ok()?.to_str()?.strip_prefix("/usr/share/zoneinfo/")?.to_string();
    l.bytes().all(|c| c.is_ascii_alphanumeric() || b"/_+-".contains(&c)).then_some(l)
}

/// The Android that runs, for the thread of the windows and for those of the requests
struct Android { uid: u32, scale: f64 }

/// "place PACKAGE WIDTH HEIGHT X Y" of the compositor
fn placed(text: &str) -> Option<(&str, [i64; 4])> {
    let mut w = text.split(' ');
    if w.next() != Some("place") { return None; }
    let package = w.next().filter(|p| good_package(p))?;
    let mut n = [0; 4];
    for v in &mut n { *v = w.next()?.parse().ok().filter(|v| (0..=32767).contains(v))?; }
    (w.next().is_none() && n[0] > 0 && n[1] > 0).then_some((package, n))
}
/// A window of Android, from a line "  taskId=11: com.example/com.example.Main bounds=[1,2][3,4] userId=0 visible=true topActivity=..."
#[derive(Debug, PartialEq)]
struct Task<'a> { id: u32, package: &'a str, at: [i64; 4], visible: bool }
fn task(line: &str) -> Option<Task<'_>> {
    let (id, rest) = line.trim().strip_prefix("taskId=")?.split_once(": ")?;
    let (package, _) = rest.split_once('/')?;
    let mut n = rest.split_once("bounds=[")?.1.splitn(4, [',', ']']);
    let (l, t) = (n.next()?.parse().ok()?, n.next()?.parse().ok()?);
    let (r, b) = n.next()?.strip_prefix('[').map(|r| (r, n.next())).and_then(|(r, b)| Some((r.parse().ok()?, b?.split(']').next()?.parse().ok()?)))?;
    Some(Task { id: id.parse().ok()?, package, at: [l, t, r, b], visible: rest.contains(" visible=true") })
}
/// Of several windows of a program the one that shows, the front one comes first. The Play Store opens its sign-in as a second one
fn task_of(list: &str, package: &str) -> Option<u32> {
    let all = || list.lines().filter_map(task).filter(|t| t.package == package);
    all().find(|t| t.visible).or_else(|| all().next()).map(|t| t.id)
}
/// "Physical size: 1920x1200", and after an "Override size: " what counts instead
fn display(said: &str) -> Option<(i64, i64)> {
    let (w, h) = said.lines().rfind(|l| l.contains(" size: "))?.rsplit_once(": ")?.1.trim().split_once('x')?;
    Some((w.parse().ok()?, h.parse().ok()?)).filter(|(w, h)| *w > 0 && *h > 0)
}
/// Android puts a second window of a program a step further down each time, past the edge in the end. Where one goes of which less
/// than half shows: to the middle, no larger than the display
fn rescued(at: [i64; 4], (dw, dh): (i64, i64)) -> Option<[i64; 4]> {
    let [l, t, r, b] = at; let (w, h) = (r - l, b - t);
    if w <= 0 || h <= 0 { return None; }
    let seen = (r.min(dw) - l.max(0)).max(0) * (b.min(dh) - t.max(0)).max(0);
    if seen * 2 >= w * h { return None; }
    let (w, h) = (w.min(dw * 9 / 10), h.min(dh * 85 / 100)); let (x, y) = ((dw - w) / 2, (dh - h) / 2);
    Some([x, y, x + w, y + h])
}

/// "volume is 5 in range [0..15]"
fn loudest(said: &str) -> Option<u32> { said.rsplit_once("..")?.1.split(']').next()?.trim().parse().ok().filter(|n| (1..=100).contains(n)) }

/// A datagram and who sent it
fn received(s: &UnixDatagram, buffer: &mut [u8]) -> Option<(usize, u32)> {
    let mut control = [0u64; 8];
    let mut iov = libc::iovec { iov_base: buffer.as_mut_ptr().cast(), iov_len: buffer.len() };
    // SAFETY: every pointer is to something that outlives the call, the kernel says how much of each it filled, and the credentials are
    // read only from a message that has them
    unsafe {
        let mut m: libc::msghdr = std::mem::zeroed();
        m.msg_iov = &mut iov; m.msg_iovlen = 1; m.msg_control = control.as_mut_ptr().cast(); m.msg_controllen = std::mem::size_of_val(&control);
        let n = libc::recvmsg(s.as_raw_fd(), &mut m, libc::MSG_CMSG_CLOEXEC);
        if n < 0 { return None; }
        let c = libc::CMSG_FIRSTHDR(&m);
        if c.is_null() || (*c).cmsg_level != libc::SOL_SOCKET || (*c).cmsg_type != libc::SCM_CREDENTIALS { return Some((n as usize, u32::MAX)); }
        Some((n as usize, std::ptr::read_unaligned(libc::CMSG_DATA(c).cast::<libc::ucred>()).uid))
    }
}
fn option(fd: i32, name: i32) -> Answer<()> {
    let on: libc::c_int = 1;
    // SAFETY: the value is an int and lives through the call
    if unsafe { libc::setsockopt(fd, libc::SOL_SOCKET, name, (&raw const on).cast(), 4) } < 0 { Err(std::io::Error::last_os_error().to_string()) } else { Ok(()) }
}
fn peer(s: &UnixStream) -> Option<u32> {
    // SAFETY: a ucred of zeros is a valid one, and the kernel fills in no more than its size
    unsafe {
        let mut c: libc::ucred = std::mem::zeroed(); let mut n = std::mem::size_of::<libc::ucred>() as libc::socklen_t;
        (libc::getsockopt(s.as_raw_fd(), libc::SOL_SOCKET, libc::SO_PEERCRED, (&raw mut c).cast(), &mut n) == 0).then_some(c.uid)
    }
}

/// Waydroid's display service and Android's window manager can wait for each other for ever, when a window opens as the focus changes.
/// Android sees that after a minute and starts its system anew. This does the same at once. One that sleeps does not answer either, and one
/// that is just starting is slow: SYSTEM is the process that ran for a while, no other is ended
fn hung(system: &str) {
    if system.is_empty() || !system.bytes().all(|c| c.is_ascii_digit()) || sleeps() || !Path::new("/sys/fs/cgroup/lxc.payload.waydroid").exists() { return; }
    let Ok(mut shell) = Shell::new() else { return };
    if shell.run("am stack list >/dev/null", 5).is_ok() || sleeps() { return; }
    let Ok(mut shell) = Shell::new() else { return };
    if shell.run("pidof system_server", 5).is_ok_and(|p| p == system) {
        eprintln!("Android hangs, its system is started anew");
        let _ = shell.run(&format!("kill -9 {system}"), 5);
    }
}
const LOCK: &str = "com.android.systemui/com.android.systemui.keyguard.KeyguardService";
const LOCK_OFF: &str = "grep -qa keyguard.KeyguardService /data/system/users/0/package-restrictions.xml";
/// Runs the program of unlock.rs where Android takes itself for locked. Where its classes are Android tells only the programs it starts itself
fn unlocking() -> String {
    format!(r"if dumpsys activity activities | grep -q 'KeyguardShowing=true'; then (export CLASSPATH=/dev/argonix-unlock.dex $(tr '\0' '\n' < /proc/$(pidof zygote64 || pidof zygote)/environ | grep -E '^(ANDROID_|BOOTCLASSPATH|DEX2OATBOOTCLASSPATH|SYSTEMSERVERCLASSPATH)'); app_process / {} >/dev/null 2>&1 </dev/null); fi", unlock::CLASS)
}
/// The desktop has a lock, a second one inside of it is not wanted: it is off from the next start on
fn unlocked(shell: &mut Shell) -> Answer<()> {
    let mut child = io(attached().args(["-c", "umask 022; cat > /dev/argonix-unlock.dex"]).stdin(Stdio::piped()).stdout(Stdio::null()).stderr(Stdio::null()).spawn())?;
    let wrote = child.stdin.take().ok_or("no input")?.write_all(&unlock::dex());
    if !io(child.wait())?.success() { return Err("its program is not there".into()); }
    io(wrote)?;
    shell.run(&format!("{LOCK_OFF} || pm disable {LOCK} >/dev/null; {}", unlocking()), 30).map(|_| ())
}
/// "again" when Android has to start once more for it, which it can as soon as it wrote that down, some seconds after it was told
fn unlock() -> Answer<String> {
    let policy = inner(&format!("{}; dumpsys window policy", unlocking()), 30)?;
    if !locked(&policy) { return Ok(String::new()); }
    inner(&format!("for i in $(seq 80); do {LOCK_OFF} && sync && echo again && break; sleep .25; done"), 40)
}
/// Waits for Android, makes it look as it belongs here, and hands its windows their places
fn windows(s: &UnixDatagram, running: &Mutex<Option<Android>>) {
    let mut b = [0u8; 400];
    let _ = s.set_read_timeout(Some(Duration::from_secs(1)));
    loop {
        *running.lock().unwrap() = None;
        // nothing is asked of a container that is not there
        if !Path::new("/sys/fs/cgroup/lxc.payload.waydroid").exists() { while received(s, &mut b).is_some() {} continue; }
        if sleeps() { std::thread::sleep(Duration::from_millis(500)); continue; }
        let Ok(mut shell) = Shell::new() else { std::thread::sleep(Duration::from_secs(1)); continue };
        let mut up = false;
        while !up { match shell.run("getprop sys.boot_completed", 10) { Ok(v) if v == "1" => up = true, Ok(_) => std::thread::sleep(Duration::from_millis(200)), Err(_) => break } }
        if !up { std::thread::sleep(Duration::from_millis(500)); continue; }
        if let Err(e) = shell.run(STYLE, 60) { eprintln!("{e}"); continue; }
        if let Some(z) = zone() { let _ = shell.run(&format!("cmd alarm set-timezone {z}"), 20); }
        // Android begins at a third. How loud it is the desktop says, for it as for every program, so here it is all there is
        if let Some(n) = shell.run("cmd media_session volume --stream 3 --get", 10).ok().as_deref().and_then(loudest) { let _ = shell.run(&format!("cmd media_session volume --stream 3 --set {n}"), 10); }
        // before anybody is told that Android is there
        if let Err(e) = unlocked(&mut shell) { eprintln!("Android's lock stays: {e}"); }
        // from the next start on
        if let Some(l) = language() { let _ = shell.run(&format!("setprop persist.sys.locale {l}"), 20); }
        let mut property = |n: &str| shell.run(&format!("getprop {n}"), 10).unwrap_or_default();
        let (Ok(uid), scale) = (property("waydroid.host.uid").parse(), property("waydroid.display_scale").parse().ok().filter(|s| (0.5..=4.).contains(s)).unwrap_or(1.)) else { continue };
        *running.lock().unwrap() = Some(Android { uid, scale });
        eprintln!("Android runs, scale {scale}");
        let (system, since) = (shell.run("pidof system_server", 10).unwrap_or_default(), Instant::now());
        let mut looked = Instant::now();
        let screen = shell.run("wm size", 10).ok().as_deref().and_then(display);
        'run: loop {
            // of several places for one window only the last counts
            let mut latest: BTreeMap<String, [i64; 4]> = BTreeMap::new();
            let mut one = received(s, &mut b);
            if one.is_none() && !matches!(shell.child.try_wait(), Ok(None)) { break; }
            // also when nothing is asked of it: a program that opens is what makes it hang, and nobody else would notice
            if one.is_none() && looked.elapsed() > Duration::from_secs(3) {
                if !sleeps() {
                    let Ok(list) = shell.run("am stack list", 10) else { break };
                    for (t, to) in list.lines().filter_map(task).filter(|t| t.visible).filter_map(|t| { let to = rescued(t.at, screen?)?; Some((t, to)) }) {
                        eprintln!("a window of {} was off the display, at {:?}", t.package, t.at);
                        if shell.run(&format!("cmd activity task resize {} {} {} {} {}", t.id, to[0], to[1], to[2], to[3]), 10).is_err() { break 'run; }
                    }
                }
                looked = Instant::now();
            }
            let _ = s.set_nonblocking(true);
            while let Some((n, from)) = one {
                if from == uid && let Some((p, at)) = std::str::from_utf8(&b[..n]).ok().and_then(placed) { latest.insert(p.into(), at); }
                one = received(s, &mut b);
            }
            let _ = s.set_nonblocking(false);
            for (package, at) in latest {
                let [w, h, x, y] = at.map(|v| (v as f64 * scale).round() as i64);
                // asked each time: which of its windows shows changes, and one that was closed and opened again has another number
                let Ok(list) = shell.run("am stack list", 10) else { break 'run };
                let Some(t) = task_of(&list, &package) else { continue };
                match shell.run(&format!("cmd activity task resize {t} {x} {y} {} {}", x + w, y + h), 10) { Ok(said) if said.is_empty() => {} Ok(said) => eprintln!("{package} keeps its size: {}", tail(&said, 200)), Err(_) => break 'run }
            }
        }
        eprintln!("Android ended");
        // before the look at whether it hangs, which takes a while: a program opened meanwhile would go to an Android that is still starting
        *running.lock().unwrap() = None;
        if since.elapsed() > Duration::from_secs(60) { hung(&system); }
    }
}

/// What Android says about a package it does not take, as a word that Settings has a sentence for
fn reason(said: &str) -> &'static str {
    for (k, w) in [("NO_MATCHING_ABIS", "arm"), ("OLDER_SDK", "newer"), ("VERSION_DOWNGRADE", "older"), ("UPDATE_INCOMPATIBLE", "signature"), ("INSUFFICIENT_STORAGE", "space"), ("MISSING_SPLIT", "split"),
        ("PARSE_FAILED", "damaged"), ("INVALID_APK", "damaged"), ("NO_CERTIFICATES", "damaged")] { if said.contains(k) { return w; } }
    "failed"
}
fn inner(command: &str, seconds: u64) -> Answer<String> {
    let mut c = attached(); c.args(["-c", command]);
    io(Run::from(c).seconds(seconds).done()).map(|s| (s.text() + &s.error()).trim().to_string())
}
/// The files come one after the other through the socket and go straight into Android, nothing is stored here
fn install(from: &mut BufReader<UnixStream>, sizes: &[u64]) -> Answer<()> {
    let said = inner(&format!("pm install-create -r -S {}", sizes.iter().sum::<u64>()), 60)?;
    let id: u64 = said.split_once('[').and_then(|(_, r)| r.split_once(']')).and_then(|(n, _)| n.parse().ok()).ok_or_else(|| { eprintln!("{said}"); reason(&said) })?;
    let mut write = || -> Answer<()> {
        for (n, size) in sizes.iter().enumerate() {
            let mut child = io(attached().args(["-c", &format!("pm install-write -S {size} {id} {n}.apk -")]).stdin(Stdio::piped()).stdout(Stdio::piped()).stderr(Stdio::null()).spawn())?;
            let copied = std::io::copy(&mut from.by_ref().take(*size), &mut child.stdin.take().ok_or("failed")?);
            let out = io(child.wait_with_output())?;
            if copied.ok() != Some(*size) || !String::from_utf8_lossy(&out.stdout).contains("Success") { eprintln!("{}", String::from_utf8_lossy(&out.stdout)); return Err(reason(&String::from_utf8_lossy(&out.stdout)).into()); }
        }
        let said = inner(&format!("pm install-commit {id}"), 300)?;
        if said.contains("Success") { Ok(()) } else { eprintln!("{said}"); Err(reason(&said).into()) }
    };
    let done = write();
    if done.is_err() { let _ = inner(&format!("pm install-abandon {id}"), 30); }
    done
}
fn google(uid: u32) -> Answer<String> {
    let file = home_of(uid).ok_or("failed")?.join(".local/share/waydroid/data/data/com.google.android.gsf/databases/gservices.db");
    let db = rusqlite::Connection::open_with_flags(file, rusqlite::OpenFlags::SQLITE_OPEN_READ_ONLY | rusqlite::OpenFlags::SQLITE_OPEN_NOFOLLOW).map_err(|_| "wait")?;
    let id: String = db.query_row("select value from main where name = 'android_id'", [], |r| r.get(0)).map_err(|_| "wait")?;
    if !id.is_empty() && id.bytes().all(|c| c.is_ascii_digit()) { Ok(id) } else { Err("wait".into()) }
}
fn locked(policy: &str) -> bool { policy.lines().skip_while(|l| l.trim() != "KeyguardServiceDelegate").find_map(|l| l.trim().strip_prefix("showing=")) == Some("true") }
/// Its processes first: that needs nobody's answer, neither its own nor that of an Android that is busy. Then Android is to leave it ended,
/// and its tasks go, which would keep their windows or open it again. What tells is whether one is left
fn quit(package: &str) -> Answer<String> {
    let tasks = format!("am stack list | grep -F ': {package}/' | sed 's/.*taskId=\\([0-9]*\\):.*/\\1/'");
    let said = inner(&format!("p=$(pidof {package}); [ -z \"$p\" ] || kill -9 $p; am force-stop {package}; for t in $({tasks}); do am stack remove $t; done >/dev/null 2>&1; echo left $({tasks})"), 30)?;
    if said.lines().last().is_some_and(|l| l.trim() == "left") { Ok(String::new()) } else { eprintln!("{package} does not end: {}", tail(&said, 300)); Err("failed".into()) }
}
fn request(s: UnixStream, running: &Mutex<Option<Android>>) {
    let _ = s.set_read_timeout(Some(Duration::from_secs(60)));
    let Some(from) = peer(&s) else { return };
    let mut r = BufReader::new(s);
    let mut line = String::new();
    if r.by_ref().take(4000).read_line(&mut line).is_err() { return; }
    let words: Vec<&str> = line.split_whitespace().collect();
    let ours = running.lock().unwrap().as_ref().map(|a| (a.uid, a.scale));
    let answer = match (ours, words.as_slice()) {
        // Android belongs to who started it
        (Some((uid, _)), _) if uid != from => Err("other".to_string()),
        (None, _) => Err("off".into()),
        (_, ["ready"]) => if answers() { Ok(String::new()) } else { Err("off".into()) },
        (_, ["quit", p]) if good_package(p) => quit(p),
        (_, ["google"]) => google(from),
        // only whether there is one. Whose it is stays in Android
        (_, ["signed"]) => inner("dumpsys account | grep -c 'Account {name=.*type=com.google}'", 20).map(|n| if n.parse().unwrap_or(0) > 0 { "yes" } else { "no" }.into()),
        (_, ["unlock"]) => unlock(),
        (_, [w @ ("dark" | "light")]) => inner(&format!("cmd uimode night {}", if *w == "dark" { "yes" } else { "no" }), 20).map(|_| String::new()),
        (_, [w @ ("stay" | "sleep")]) => inner(&format!("setprop persist.waydroid.suspend {}", *w == "sleep"), 20).map(|_| String::new()),
        (_, ["remove", p]) if good_package(p) => inner(&format!("pm uninstall {p} || pm uninstall --user 0 {p}"), 60).and_then(|s| if s.contains("Success") { Ok(String::new()) } else { Err("failed".into()) }),
        (_, ["install", sizes @ ..]) => match sizes.iter().map(|n| n.parse::<u64>().ok().filter(|n| (1..=LARGEST_APP).contains(n))).collect::<Option<Vec<u64>>>() {
            Some(n) if (1..=200).contains(&n.len()) && n.iter().sum::<u64>() <= LARGEST_APP => install(&mut r, &n).map(|()| String::new()),
            _ => Err("damaged".into()),
        },
        _ => Err("failed".into()),
    };
    let text = match answer { Ok(v) => json!({"ok": true, "value": v}), Err(e) => json!({"ok": false, "trouble": e}) };
    let _ = writeln!(r.get_mut(), "{text}");
}
fn serve() -> Answer<()> {
    io(fs::create_dir_all("/run/argonix-android"))?;
    for p in [WINDOWS, APPS] { let _ = fs::remove_file(p); }
    let (w, a) = (io(UnixDatagram::bind(WINDOWS))?, io(UnixListener::bind(APPS))?);
    option(w.as_raw_fd(), libc::SO_PASSCRED)?;
    // everybody may knock, who it is the kernel says
    for p in [WINDOWS, APPS] { io(fs::set_permissions(p, fs::Permissions::from_mode(0o666)))?; }
    let running = Arc::new(Mutex::new(None));
    let r = running.clone(); std::thread::spawn(move || {
        let busy = Arc::new(());
        for s in a.incoming().flatten() {
            if Arc::strong_count(&busy) > 8 { continue; }
            let (r, held) = (r.clone(), busy.clone()); std::thread::spawn(move || { request(s, &r); drop(held); });
        }
    });
    windows(&w, &running); Ok(())
}

// ---- for the person

fn ask(line: &str, files: &[PathBuf]) -> Answer<String> {
    let mut s = UnixStream::connect(APPS).map_err(|_| "off")?;
    io(writeln!(s, "{line}"))?;
    // when the other end stops reading it has an answer already
    for f in files { if std::io::copy(&mut io(File::open(f))?, &mut s).is_err() { break; } }
    let mut said = String::new(); io(BufReader::new(s).read_line(&mut said))?;
    let v: Value = serde_json::from_str(&said).map_err(|_| "off")?;
    if v["ok"] == true { Ok(v["value"].as_str().unwrap_or("").into()) } else { Err(v["trouble"].as_str().unwrap_or("failed").into()) }
}
/// Android as it has to be before a program can open: running, and with its windows set up. The first start takes longest
fn awake() -> Answer<()> {
    if !Path::new(PLACE).join("ready").exists() { return Err("none".into()); }
    // the display of now, and Android needs it
    let _ = Run::session("systemctl").args(["--user", "import-environment", "WAYLAND_DISPLAY"]).seconds(10).done();
    // One that is said to run and does not answer has crashed or hangs, and would never answer. One that only sleeps is woken first
    // and one that has just been started, by another program maybe, gets its time
    let since = Run::session("systemctl").args(["--user", "show", "-P", "ActiveEnterTimestampMonotonic", SESSION]).seconds(10).done().ok().and_then(|s| s.text().trim().parse::<u64>().ok()).filter(|n| *n > 0);
    let up = fs::read_to_string("/proc/uptime").ok().and_then(|t| t.split('.').next()?.parse::<u64>().ok()).unwrap_or(0);
    let active = Run::session("systemctl").args(["--user", "is-active", "--quiet", SESSION]).seconds(10).done().is_ok_and(|s| s.ok());
    let mut stuck = since.filter(|_| active).map(|n| Instant::now() + Duration::from_secs(150u64.saturating_sub(up.saturating_sub(n / 1_000_000)).max(30)));
    if stuck.is_some() { unfreeze(); }
    let _ = Run::session("systemctl").args(["--user", "start", SESSION]).seconds(30).done();
    let mut until = Instant::now() + Duration::from_secs(120);
    loop {
        if stuck.is_some_and(|s| Instant::now() > s) { stuck = None; anew(); until = Instant::now() + Duration::from_secs(120); }
        match ask("ready", &[]) { Err(e) if e == "off" && Instant::now() < until => std::thread::sleep(Duration::from_millis(150)), Err(e) => return Err(e), Ok(_) => break }
    }
    // it sleeps when nothing of it was seen for a while. A program that opens wakes it, the rest here has to
    unfreeze();
    Ok(())
}
/// Its end stops the container too, and the next start makes it again. What the programs stored stays
fn anew() {
    eprintln!("Android does not answer and is started anew");
    for a in ["stop", "reset-failed", "start"] { let _ = Run::session("systemctl").args(["--user", a, SESSION]).seconds(60).done(); }
}
/// Waydroid looks up once who shows notifications and talks to that one for good. When Notification Center starts anew, no program of
/// Android would notify any more, until Android starts anew too. dbus-python follows when it is asked to
fn following(text: &str) -> Option<String> {
    let (old, new) = (r#"get_object("org.freedesktop.Notifications", "/org/freedesktop/Notifications")"#, r#"get_object("org.freedesktop.Notifications", "/org/freedesktop/Notifications", follow_name_owner_changes=True)"#);
    (text.matches(old).count() == 1).then(|| text.replace(old, new))
}
/// Waydroid as it is installed, with that, from a copy made at each start: updates of it arrive as ever. One that is different goes as it is
fn copied(from: &Path, to: &Path) -> Answer<PathBuf> {
    let part = "tools/services/notification_manager.py";
    let text = following(&io(fs::read_to_string(from.join(part)))?).ok_or("another Waydroid")?;
    if to.exists() { io(fs::remove_dir_all(to))?; }
    io(fs::create_dir_all(to))?;
    if !io(Run::new("cp").args(["-r", "--preserve=mode", "--", &from.join("tools").to_string_lossy(), &from.join("data").to_string_lossy(), &from.join("waydroid.py").to_string_lossy(), &to.to_string_lossy()]).seconds(20).done())?.ok() { return Err("copy".into()); }
    io(fs::write(to.join(part), text))?;
    Ok(to.join("waydroid.py"))
}
fn session() -> Answer<()> {
    let installed = fs::canonicalize("/usr/bin/waydroid").unwrap_or_else(|_| "/usr/bin/waydroid".into());
    let copy = std::env::var_os("XDG_RUNTIME_DIR").map(PathBuf::from).filter(|p| p.is_absolute()).ok_or_else(|| "no runtime folder".to_string()).and_then(|r| copied(installed.parent().ok_or("no folder")?, &r.join("argonix-waydroid")));
    let mut c = match &copy { Ok(p) => { let mut c = Command::new("/usr/bin/python3"); c.arg(p); c } Err(e) => { eprintln!("Waydroid as it is: {e}"); Command::new("/usr/bin/waydroid") } };
    Err(c.args(["session", "start"]).exec().to_string())
}
fn unfreeze() { let _ = Run::session("busctl").args(["--system", "call", "id.waydro.Container", "/ContainerManager", "id.waydro.ContainerManager", "Unfreeze"]).seconds(10).done(); }
/// The end of an Android is noticed up to a second late, and in that time the next one may be starting already. A program opened then gets lost
fn answers() -> bool {
    Path::new("/sys/fs/cgroup/lxc.payload.waydroid").exists() && (sleeps() || inner("getprop sys.boot_completed", 5).is_ok_and(|v| v == "1"))
}
/// One that sleeps does not answer, and is not woken only to be asked
fn sleeps() -> bool { fs::read_to_string("/sys/fs/cgroup/lxc.payload.waydroid/cgroup.events").map_or(true, |t| t.lines().any(|l| l == "frozen 1")) }

// ---- Google lets an Android that it did not certify into the Play Store once its owner told it the number. Only the person can do
// that, on Google's page. All around it happens by itself

/// What Settings shows: the number, and then "signed"
fn google_file() -> Answer<PathBuf> { Ok(config()?.join("argonix/android-google")) }
fn good_number(t: &str) -> bool { (8..=20).contains(&t.len()) && t.bytes().all(|c| c.is_ascii_digit()) }

fn begin() -> Answer<()> {
    let folder = config()?.join("argonix"); io(fs::create_dir_all(&folder))?; let file = google_file()?;
    // one is enough
    let run = std::env::var_os("XDG_RUNTIME_DIR").map(PathBuf::from).filter(|p| p.is_absolute()).ok_or("no session")?;
    let lock = io(OpenOptions::new().create(true).truncate(false).write(true).mode(0o600).open(run.join("argonix-android-begin")))?;
    // Settings takes it for a moment to see whether this runs
    if !(0..10).any(|n| { if n > 0 { std::thread::sleep(Duration::from_millis(50)); } lock.try_lock().is_ok() }) { return Ok(()); }
    // the download may take long, and may be given up
    let until = Instant::now() + Duration::from_secs(6 * 3600); let began = Instant::now();
    while !Path::new(PLACE).join("ready").exists() {
        let step = fs::read(STATE).ok().and_then(|t| serde_json::from_slice::<Value>(&t).ok()).map(|v| v["step"].as_str().unwrap_or("").to_string());
        if Instant::now() > until || began.elapsed() > Duration::from_secs(20) && step.as_deref().is_none_or(|s| s == "trouble") { return Ok(()); }
        std::thread::sleep(Duration::from_secs(1));
    }
    let kept = || fs::read_to_string(&file).unwrap_or_default().trim().to_string();
    if kept() == "signed" { return Ok(()); }
    if !good_number(&kept()) {
        awake()?;
        // somebody who did all this before
        if ask("signed", &[]).is_ok_and(|a| a == "yes") { return store(&file, b"signed", 0o600); }
        // Google gives the number soon after the first start, when there is a connection
        let until = Instant::now() + Duration::from_secs(900);
        let number = loop {
            unfreeze();
            match ask("google", &[]) { Ok(n) if good_number(&n) => break n, Err(e) if e == "other" => return Err(e), _ if Instant::now() > until => return Err("wait".into()), _ => std::thread::sleep(Duration::from_secs(3)) }
        };
        store(&file, number.as_bytes(), 0o600)?;
        let german = std::env::var("LANG").is_ok_and(|l| l.starts_with("de"));
        let (title, body) = if german { ("Android ist bereit", "Für den Play Store fehlt noch die Anmeldung bei Google. Klicke hier, Argonix führt dich hindurch.") }
            else { ("Android is ready", "The Play Store still needs you to sign in to Google. Click here and Argonix walks you through it.") };
        let _ = Run::session("busctl").args(["--user", "call", "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify", "susssasa{sv}i",
            if german { "Android-Apps" } else { "Android Apps" }, "0", "", title, body, "0", "1", "desktop-entry", "s", "argonix-android", "-1"]).seconds(10).done();
    }
    // whoever signs in does so in an Android that is awake. For some hours, and Settings starts this again
    let until = Instant::now() + Duration::from_secs(3 * 3600);
    while Instant::now() < until && Path::new(PLACE).join("ready").exists() && good_number(&kept()) {
        if !sleeps() && ask("signed", &[]).is_ok_and(|a| a == "yes") { return store(&file, b"signed", 0o600); }
        std::thread::sleep(Duration::from_secs(5));
    }
    Ok(())
}
/// The Play Store from the Dock or the Launchpad. Before Google knows this computer it would only say that it is not certified, so
/// Settings opens, with what is left to do
fn store_or_steps() -> Answer<()> {
    let file = google_file()?;
    if fs::read_to_string(&file).unwrap_or_default().trim() != "signed" {
        awake()?;
        match ask("signed", &[]).as_deref() {
            Ok("yes") => { io(fs::create_dir_all(config()?.join("argonix")))?; store(&file, b"signed", 0o600)?; }
            Ok("no") => {
                let here = io(std::env::current_exe())?; let settings = here.parent().ok_or("failed")?.join("../Applications/Settings.app/Contents/MacOS/Settings");
                return io(Command::new(settings).arg("android").stdin(Stdio::null()).spawn()).map(|_| ());
            }
            _ => {}
        }
    }
    open("com.android.vending")
}
/// Google's services keep for long what they last heard about this computer, unless they are started anew
fn play_store() -> Answer<()> {
    if fs::read_to_string(google_file()?).unwrap_or_default().trim() != "signed" {
        awake()?;
        if ask("signed", &[]).is_ok_and(|a| a == "no") { for p in ["com.android.vending", "com.google.android.gms"] { let _ = ask(&format!("quit {p}"), &[]); } }
    }
    open("com.android.vending")
}

/// Also when Android just sleeps, or is being looked at anew after it did
fn end(package: &str) -> Answer<()> {
    unfreeze(); let until = Instant::now() + Duration::from_secs(20);
    loop { match ask(&format!("quit {package}"), &[]) { Err(e) if e == "off" && !sleeps() && Instant::now() < until => std::thread::sleep(Duration::from_millis(200)), a => return a.map(|_| ()) } }
}

/// Opens it, in the look the desktop has now
fn open(package: &str) -> Answer<()> {
    awake()?;
    // the part that draws the lock can have said again that it shows. The first time Android still has the lock it started with
    if ask("unlock", &[]).is_ok_and(|a| a == "again") { anew(); awake()?; }
    let look = Run::session("busctl").args(["--user", "call", "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", "ReadOne", "ss", "org.freedesktop.appearance", "color-scheme"]).seconds(3).done();
    if let Ok(s) = look && s.ok() { let _ = ask(if s.text().trim().ends_with(" 1") { "dark" } else { "light" }, &[]); }
    // the first time Android is on it still writes down the names and icons of its programs, the desktop takes them from there
    let home = std::env::var_os("XDG_DATA_HOME").map(PathBuf::from).or_else(|| std::env::var_os("HOME").map(|h| Path::new(&h).join(".local/share")));
    if let Some(entry) = home.map(|h| h.join(format!("applications/waydroid.{package}.desktop"))) {
        let until = Instant::now() + Duration::from_secs(30);
        while !entry.exists() && Instant::now() < until { std::thread::sleep(Duration::from_millis(100)); }
    }
    io(Run::session("waydroid").args(["app", "launch", package]).seconds(60).done()).map(|_| ())
}

/// The name in a binary AndroidManifest.xml: a table of strings, then the elements, whose first is <manifest package="...">
fn package_in(xml: &[u8]) -> Option<String> {
    let u16_at = |o: usize| Some(u16::from_le_bytes(xml.get(o..o + 2)?.try_into().ok()?) as usize);
    let u32_at = |o: usize| Some(u32::from_le_bytes(xml.get(o..o + 4)?.try_into().ok()?) as usize);
    let pool = u16_at(2)?;
    if u16_at(0)? != 3 || u16_at(pool)? != 1 { return None; }
    let (count, utf8, first) = (u32_at(pool + 8)?, u32_at(pool + 16)? & 256 != 0, pool.checked_add(u32_at(pool + 20)?)?);
    let string = |n: usize| -> Option<String> {
        if n >= count { return None; }
        let mut o = first.checked_add(u32_at(pool + u16_at(pool + 2)? + n * 4)?)?;
        if utf8 {
            // its length twice, in characters and in bytes, each in one byte or two
            o += if xml.get(o)? & 128 != 0 { 2 } else { 1 };
            let (a, long) = (*xml.get(o)? as usize, xml.get(o)? & 128 != 0);
            let n = if long { (a & 127) << 8 | *xml.get(o + 1)? as usize } else { a };
            o += if long { 2 } else { 1 };
            return String::from_utf8(xml.get(o..o + n)?.to_vec()).ok();
        }
        let n = u16_at(o)?;
        String::from_utf16(&(0..n.min(1000)).map(|i| u16_at(o + 2 + i * 2).map(|c| c as u16)).collect::<Option<Vec<u16>>>()?).ok()
    };
    let mut at = pool.checked_add(u32_at(pool + 4)?)?;
    loop {
        let (kind, head, size) = (u16_at(at)?, u16_at(at + 2)?, u32_at(at + 4)?);
        if kind == 0x102 {
            let e = at + head;
            if string(u32_at(e + 4)?)? != "manifest" { return None; }
            let (from, each, n) = (u16_at(e + 8)?, u16_at(e + 10)?, u16_at(e + 12)?);
            return (0..n).map(|i| e + from + i * each).find_map(|a| if string(u32_at(a + 4)?)? == "package" { string(u32_at(a + 8)?) } else { None }).filter(|p| good_package(p));
        }
        if size < 8 { return None; }
        at = at.checked_add(size)?;
    }
}
fn package_of(apk: &Path) -> Option<String> { Run::new("bsdtar").args(["-xOf", &apk.to_string_lossy(), "AndroidManifest.xml"]).seconds(20).done().ok().and_then(|s| package_in(&s.out)) }

/// Of the parts of a program those for this computer: none for another processor when there is one for this
fn wanted(names: Vec<String>) -> Answer<Vec<String>> {
    let has = |n: &str, l: &[&str]| l.iter().any(|a| n.contains(a));
    let (ours, theirs) = (["x86_64", "x86"], ["arm64_v8a", "armeabi", "arm64-v8a"]);
    let split = |n: &String| has(n, &theirs) && !n.contains("base");
    if names.iter().any(split) && !names.iter().any(|n| has(n, &ours)) { return Err("arm".into()); }
    Ok(names.into_iter().filter(|n| !split(n)).collect())
}
/// Taken away when it goes
struct Folder(PathBuf);
impl Drop for Folder { fn drop(&mut self) { let _ = fs::remove_dir_all(&self.0); } }

fn put(file: &str) -> Answer<Value> {
    let file = fs::canonicalize(file).map_err(|_| "damaged")?;
    let mut magic = [0; 4];
    io(File::open(&file))?.read_exact(&mut magic).map_err(|_| "damaged")?;
    if &magic != b"PK\x03\x04" { return Err("damaged".into()); }
    let held; let mut parts = vec![file.clone()];
    // a bundle has the .apk files inside
    if package_of(&file).is_none() {
        let list = io(Run::new("bsdtar").args(["-tf", &file.to_string_lossy()]).seconds(60).done())?.text();
        let names: Vec<String> = list.lines().filter(|n| n.ends_with(".apk") && !n.contains('/') && !n.starts_with(['-', '@'])).map(String::from).collect();
        if names.is_empty() { return Err("damaged".into()); }
        let names = wanted(names)?;
        let id: String = argonix::random::<8>().map_err(|e| e.to_string())?.iter().map(|b| format!("{b:02x}")).collect();
        let cache = std::env::var_os("HOME").map(PathBuf::from).filter(|h| h.is_absolute()).ok_or("failed")?.join(".cache");
        held = Folder(cache.join(format!("argonix-android-{id}")));
        io(fs::create_dir_all(&held.0))?;
        let folder = held.0.to_string_lossy().into_owned();
        // names with a * or [ in them would be patterns, so all of them are unpacked and the ones wanted taken
        if !io(Run::new("bsdtar").args(["-xf", &file.to_string_lossy(), "-C", &folder, "--include", "*.apk"]).seconds(600).done())?.ok() { return Err("space".into()); }
        parts = names.iter().map(|n| held.0.join(n)).filter(|p| fs::symlink_metadata(p).is_ok_and(|m| m.is_file())).collect();
        if parts.is_empty() { return Err("damaged".into()); }
    }
    let package = parts.iter().find_map(|p| package_of(p)).ok_or("damaged")?;
    say(&json!({"step": "start"}).to_string()); awake()?;
    say(&json!({"step": "install"}).to_string());
    let sizes = parts.iter().map(|p| io(fs::metadata(p)).map(|m| m.len().to_string())).collect::<Answer<Vec<_>>>()?;
    ask(&format!("install {}", sizes.join(" ")), &parts)?;
    // Waydroid writes its entry for the Launchpad a moment later. Some programs have none, they only help others
    let entry = applications()?.join(format!("waydroid.{package}.desktop"));
    let until = Instant::now() + Duration::from_secs(10); let mut name = None;
    while name.is_none() && Instant::now() < until {
        name = fs::read_to_string(&entry).ok().and_then(|t| t.lines().find_map(|l| l.strip_prefix("Name=").map(String::from)));
        if name.is_none() { std::thread::sleep(Duration::from_millis(200)); }
    }
    Ok(json!({"step": "done", "package": package, "name": name}))
}
/// The file says it for the next login and to the service, which reads it itself
fn stay(on: bool) -> Answer<()> {
    let config = config()?;
    let file = config.join("argonix/android-stays");
    if on { io(fs::create_dir_all(config.join("argonix")))?; io(fs::write(&file, ""))?; awake()?; } else if file.exists() { io(fs::remove_file(&file))?; }
    match ask(if on { "stay" } else { "sleep" }, &[]) { Err(e) if on || e != "off" => Err(e), _ => Ok(()) }
}
fn config() -> Answer<PathBuf> {
    std::env::var_os("XDG_CONFIG_HOME").map(PathBuf::from).filter(|p| p.is_absolute()).or_else(|| std::env::var_os("HOME").map(|h| PathBuf::from(h).join(".config"))).ok_or_else(|| "no home folder".into())
}
fn applications() -> Answer<PathBuf> {
    let data = std::env::var_os("XDG_DATA_HOME").map(PathBuf::from).filter(|p| p.is_absolute());
    Ok(data.or_else(|| std::env::var_os("HOME").map(|h| PathBuf::from(h).join(".local/share"))).ok_or("no home folder")?.join("applications"))
}
fn tidy(data: bool) -> Answer<()> {
    // an Android that keeps what it stored keeps its number and its account
    if data { let _ = fs::remove_file(google_file()?); }
    for e in io(fs::read_dir(applications()?))?.flatten() {
        let n = e.file_name().to_string_lossy().into_owned();
        if n.starts_with("waydroid.") && n.ends_with(".desktop") { let _ = fs::remove_file(e.path()); }
    }
    Ok(())
}

fn main() {
    let a = arguments(USAGE); let a: Vec<&str> = a.iter().map(String::as_str).collect();
    let root = || if !is_root() { fail("This needs an administrator.", 1) };
    let done = match a.as_slice() {
        ["on"] => { root(); state("look", 0., ""); io(Run::new("systemctl").args(["start", "--no-block", "argonix-android-setup.service"]).seconds(30).done()).and_then(|s| if s.ok() { Ok(()) } else { Err(s.error()) }) }
        ["fetch"] => { root(); fetch().inspect_err(|e| state("trouble", 0., e)) }
        ["off"] => { root(); off(false) }
        ["off", "--data"] => { root(); off(true) }
        ["serve"] => { root(); serve() }
        ["open", "com.android.vending"] => store_or_steps(),
        ["open", p] if good_package(p) => open(p),
        ["install", f] => match put(f) { Ok(v) => { say(&v.to_string()); Ok(()) } Err(e) => { say(&json!({"step": "trouble", "trouble": e}).to_string()); std::process::exit(1) } },
        ["remove", p] if good_package(p) => awake().and_then(|()| ask(&format!("remove {p}"), &[])).map(|_| ()),
        ["quit", p] if good_package(p) => end(p),
        ["begin"] => begin(),
        ["store"] => play_store(),
        ["restart"] => { anew(); awake() }
        ["session"] => session(),
        ["stay", w @ ("on" | "off")] => stay(*w == "on"),
        ["tidy"] => tidy(false),
        ["tidy", "--data"] => tidy(true),
        _ => fail(USAGE, 2),
    };
    if let Err(e) = done { fail(&e, 1) }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn places() {
        assert_eq!(placed("place com.a_b.C 800 600 0 74"), Some(("com.a_b.C", [800, 600, 0, 74])));
        for bad in ["place com.a;reboot 1 1 0 0", "place com.a 0 1 0 0", "place com.a 1 1 0", "place com.a 1 1 0 0 0", "place com.a 1 1 -1 0", "place $(id) 1 1 0 0", "move com.a 1 1 0 0", "place com.a 99999 1 0 0", ""] { assert_eq!(placed(bad), None, "{bad}"); }
    }
    #[test]
    fn lock() {
        let l = |shows: &str| locked(&format!("  showing=x\n    KeyguardServiceDelegate\n      showing={shows}\n      secure=true\n"));
        assert_eq!([l("true"), l("false"), locked("")], [true, false, false]);
    }
    #[test]
    fn tasks() {
        let l = "RootTask id=11 bounds=[0,0][9,9]\n  taskId=11: com.example.apps/com.example.Main bounds=[1,2][3,4] userId=0 visible=true\n  taskId=12: com.example/com.example.Main bounds=[1,2][3,4] userId=0 visible=false\n  taskId=13: com.example/com.example.SignIn bounds=[1213,1199][2410,1874] userId=0 visible=true topActivity=ComponentInfo{com.example/com.example.SignIn}";
        assert_eq!(task_of(l, "com.example"), Some(13)); assert_eq!(task_of(l, "com.other"), None);
        assert_eq!(task_of(&l.replace("visible=true", "visible=false"), "com.example"), Some(12));
        assert_eq!(l.lines().filter_map(task).last().unwrap().at, [1213, 1199, 2410, 1874]);
    }
    /// What Android said on the ASUS, 2026-12-31
    #[test]
    fn a_real_list() {
        let l = "RootTask id=25 bounds=[275,87][739,911] displayId=0 userId=0\n  taskId=25: com.google.android.apps.messaging/com.google.android.apps.messaging.main.MainActivity bounds=[275,87][739,911] userId=0 visible=true topActivity=ComponentInfo{com.google.android.apps.messaging/com.google.android.apps.messaging.dittosatellite.impl.DittoWebActivity}\nRootTask id=21 bounds=[362,192][1642,1033] displayId=0 userId=0\n  taskId=21: com.android.vending/com.android.vending.AssetBrowserActivity bounds=[362,192][1642,1033] userId=0 visible=true topActivity=ComponentInfo{com.android.vending/com.android.vending.AssetBrowserActivity}\nRootTask id=1 bounds=[0,0][1920,1200] displayId=0 userId=0\n  taskId=10: com.android.launcher3/com.android.launcher3.uioverrides.QuickstepLauncher bounds=[0,0][1920,1200] userId=0 visible=true topActivity=ComponentInfo{com.android.launcher3/com.android.launcher3.uioverrides.QuickstepLauncher}\nRootTask id=6 bounds=[0,0][1920,1200] displayId=0 userId=0\n  taskId=7: unknown bounds=[0,0][1920,1200] userId=0 visible=false\n  taskId=8: unknown bounds=[1920,0][2880,1200] userId=0 visible=false\nPhysical size: 1920x1200";
        let all: Vec<_> = l.lines().filter_map(task).collect();
        assert_eq!(all.iter().map(|t| t.id).collect::<Vec<_>>(), [25, 21, 10]); assert!(all.iter().all(|t| t.visible));
        assert_eq!(all[0].at, [275, 87, 739, 911]);
        assert_eq!((task_of(l, "com.android.vending"), task_of(l, "com.google.android.apps.messaging")), (Some(21), Some(25)));
        let d = display(l).unwrap(); assert_eq!(d, (1920, 1200)); assert!(all.iter().all(|t| rescued(t.at, d).is_none()));
    }
    #[test]
    fn off_the_display() {
        let d = display("Physical size: 1920x1200").unwrap(); assert_eq!(d, (1920, 1200));
        assert_eq!(display("Physical size: 1x2\nOverride size: 30x40"), Some((30, 40)));
        // the Play Store's sign-in on the ASUS, 2026-12-31
        let to = rescued([1213, 1199, 2410, 1874], d).unwrap(); assert_eq!(to, [361, 262, 1558, 937]); assert_eq!(rescued(to, d), None);
        assert_eq!(rescued([362, 192, 1642, 1033], d), None); assert_eq!(rescued([0, 53, 1920, 1200], d), None); assert_eq!(rescued([0, 0, 0, 0], d), None);
    }
    #[test]
    fn config() {
        let c = configured("[waydroid]\narch = x86_64\n[properties]\npersist.waydroid.multi_windows = false\n[other]\na = b\n", Some("de-DE"));
        assert_eq!(c.matches("multi_windows").count(), 1); assert!(c.contains("[other]\na = b\n") && c.contains("arch = x86_64")); assert_eq!(configured(&c, Some("de-DE")), c);
    }
    #[test]
    fn channel_file() {
        let id = "a".repeat(64);
        let j = |url: &str, name: &str| json!({"response": [{"datetime": 5, "filename": "lineage-99-x.zip", "id": id, "size": 1u64 << 30, "url": "x"}, {"datetime": 1, "filename": name, "id": id, "size": 1u64 << 30, "url": url}]}).to_string();
        let good = image("system.img", &j("https://sourceforge.net/projects/waydroid/files/images/system/lineage-20.0-x.zip/download", "lineage-20.0-x.zip")).unwrap();
        assert_eq!(good.url, "images/system/lineage-20.0-x.zip");
        assert!(image("system.img", &j("https://example.org/lineage-20.0-x.zip", "lineage-20.0-x.zip")).is_err());
        assert!(image("system.img", &j("https://sourceforge.net/projects/waydroid/files/../lineage-20.0-x.zip/download", "lineage-20.0-x.zip")).is_err());
        assert!(image("system.img", &j("https://sourceforge.net/projects/waydroid/files/a/lineage-20./../x.zip", "lineage-20./../x.zip")).is_err());
    }
    #[test]
    fn parts() {
        let v = |l: &[&str]| l.iter().map(|s| s.to_string()).collect::<Vec<_>>();
        assert_eq!(wanted(v(&["base.apk", "split_config.arm64_v8a.apk", "split_config.x86_64.apk", "split_config.en.apk"])), Ok(v(&["base.apk", "split_config.x86_64.apk", "split_config.en.apk"])));
        assert_eq!(wanted(v(&["base.apk", "split_config.arm64_v8a.apk"])), Err("arm".into()));
        assert_eq!(wanted(v(&["base.apk", "config.en.apk"])), Ok(v(&["base.apk", "config.en.apk"])));
    }
    #[test]
    fn follows() {
        let t = "x = dbus.SessionBus().get_object(\"org.freedesktop.Notifications\", \"/org/freedesktop/Notifications\"),"; let n = following(t).unwrap();
        assert!(n.ends_with("\"/org/freedesktop/Notifications\", follow_name_owner_changes=True),")); assert_eq!((following(&n), following("")), (None, None));
    }
    #[test]
    fn loud() {
        assert_eq!(loudest("[V] will get volume\n[V] Connecting to AudioService\n[V] volume is 5 in range [0..15]"), Some(15)); assert_eq!((loudest("Error: no service"), loudest("[0..x]"), loudest("")), (None, None, None));
    }
    #[test]
    fn numbers() {
        assert!(good_number("3847561029384756102")); for bad in ["", "signed", "12", "3847561029384756102;x", "384756102938475610211"] { assert!(!good_number(bad), "{bad}"); }
    }
    #[test]
    fn manifest() {
        assert_eq!(package_in(b""), None); assert_eq!(package_in(&[3, 0, 8, 0, 255, 255, 255, 255, 1, 0, 28, 0]), None);
        // whatever is in a file from the internet, it ends with an answer
        let mut n = 1u32;
        for _ in 0..20000 { let b: Vec<u8> = (0..80).map(|i| { n = n.wrapping_mul(1664525).wrapping_add(1013904223); match i { 0 => 3, 2 => 8, 8 => 1, 1 | 3 | 9 => 0, _ => (n >> 24) as u8 & if n & 4096 == 0 { 31 } else { 255 } } }).collect(); let _ = package_in(&b); }
    }
}
