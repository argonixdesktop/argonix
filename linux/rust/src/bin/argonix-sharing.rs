// argonix-sharing - folders of this computer for the others on the local network
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::{Run, arguments, fail, is_root, say, tail};
use serde_json::{Value, json};
use std::ffi::CStr;
use std::fs;
use std::io::Read;
use std::os::unix::fs::{MetadataExt, PermissionsExt};
use std::path::{Component, Path, PathBuf};

const USAGE: &str = "argonix-sharing - folders of this computer for the others on the local network (SMB: Macs, Windows, Linux, phones)
usage: argonix-sharing list                                             as JSON, with the name of this computer
   as root, through pkexec, for the person who asks:
       argonix-sharing add PATH NAME view|change everyone|password      the password comes on standard input
       argonix-sharing remove PATH
The file server runs only while something is shared, and only the local network reaches it.";
const LIST: &str = "/etc/argonix/shares.json";
const CONFIG: &str = "/etc/argonix/smb.conf";
const STATE: &str = "/var/lib/argonix/samba";
const SERVICE: &str = "argonix-sharing.service";
/// Tells the others that this computer shares something
const CARD: &str = "/etc/avahi/services/argonix-sharing.service";

type Answer<T> = Result<T, String>;

#[derive(Clone, Debug, PartialEq)]
struct Share { path: String, name: String, change: bool, everyone: bool, user: String }

fn read_list(text: &str) -> Vec<Share> {
    let v: Value = serde_json::from_str(text).unwrap_or_default();
    v.as_array().into_iter().flatten().filter_map(|s| Some(Share { path: s["path"].as_str()?.into(), name: s["name"].as_str()?.into(), change: s["change"].as_bool()?, everyone: s["everyone"].as_bool()?, user: s["user"].as_str()?.into() })).collect()
}
fn shares() -> Vec<Share> { fs::read_to_string(LIST).map(|t| read_list(&t)).unwrap_or_default() }
fn as_json(l: &[Share]) -> Value { l.iter().map(|s| json!({ "path": s.path, "name": s.name, "change": s.change, "everyone": s.everyone, "user": s.user })).collect() }
fn computer() -> String { fs::read_to_string("/proc/sys/kernel/hostname").unwrap_or_default().trim().split('.').next().unwrap_or("").to_string() }

/// What smb.conf reads as something else: % stands for names, a backslash goes on in the next line
fn plain(t: &str) -> bool { !t.is_empty() && t.trim() == t && !t.chars().any(|c| c.is_control() || "%\\\"".contains(c)) }
fn good_name(n: &str) -> bool {
    plain(n) && n.chars().count() <= 60 && !n.starts_with('.') && !n.ends_with('$') && !n.chars().any(|c| "/[]:;|=,+*?<>#".contains(c)) && !["global", "homes", "printers", "print$", "ipc$"].contains(&n.to_lowercase().as_str())
}
/// Only what is the person's own: a folder inside their home folder or on a drive of theirs, and nothing hidden
fn good_path(p: &Path, user: &str) -> Answer<()> {
    let own = [Path::new("/home").join(user), Path::new("/run/media").join(user)];
    let inside = own.iter().find_map(|o| p.strip_prefix(o).ok()).ok_or("Only folders in your home folder and on your drives can be shared.")?;
    if inside.as_os_str().is_empty() { return Err("The whole home folder holds passwords and mail. Share a folder in it instead.".into()); }
    if inside.components().any(|c| !matches!(c, Component::Normal(n) if !n.to_string_lossy().starts_with('.'))) { return Err("Hidden folders cannot be shared.".into()); }
    if p.to_str().is_some_and(plain) { Ok(()) } else { Err("A folder with these characters in its name cannot be shared.".into()) }
}

fn config(l: &[Share], computer: &str) -> String {
    let mut t = format!("# written by argonix-sharing, which writes it anew at every change
[global]
    server role = standalone server
    server string = {computer}
    server min protocol = SMB2_10
    smb ports = 445
    disable netbios = yes
    hosts allow = 127.0.0.0/8 10.0.0.0/8 172.16.0.0/12 192.168.0.0/16 169.254.0.0/16 ::1 fe80::/10 fc00::/7
    map to guest = Bad User
    guest account = nobody
    load printers = no
    printcap name = /dev/null
    disable spoolss = yes
    multicast dns register = no
    private dir = {STATE}/private
    state directory = {STATE}/state
    cache directory = {STATE}/cache
    lock directory = /run/argonix-sharing
    pid directory = /run/argonix-sharing
    ncalrpc dir = /run/argonix-sharing/ncalrpc
    log level = 0
    wide links = no
    vfs objects = catia fruit streams_xattr
    fruit:metadata = stream
    fruit:veto_appledouble = no
");
    for s in l {
        t += &format!("[{}]\n    path = {}\n    read only = {}\n    force user = {}\n    create mask = 0644\n    directory mask = 0755\n    veto files = /.*/\n    delete veto files = no\n    {}\n",
            s.name, s.path, if s.change { "no" } else { "yes" }, s.user, if s.everyone { "guest ok = yes\n    guest only = yes".into() } else { format!("guest ok = no\n    valid users = {}", s.user) });
    }
    t
}

// --- as root

fn run(program: &str, args: &[&str]) -> Answer<()> {
    let s = Run::new(program).args(args).seconds(60).done().map_err(|e| format!("{program}: {e}"))?;
    if s.ok() { Ok(()) } else { Err(format!("{program}: {}", tail(&s.error(), 300))) }
}
fn write(path: &str, text: &str, mode: u32) -> Answer<()> {
    let new = format!("{path}.new"); let e = |e: std::io::Error| format!("{path}: {e}");
    fs::write(&new, text).map_err(e)?; fs::set_permissions(&new, fs::Permissions::from_mode(mode)).map_err(e)?; fs::rename(&new, path).map_err(e)
}
/// Who asks, by what pkexec says
fn person() -> Answer<(u32, String)> {
    let uid: u32 = std::env::var("PKEXEC_UID").ok().and_then(|u| u.parse().ok()).filter(|u| *u >= 1000).ok_or("argonix-sharing is started by pkexec, for a person.")?;
    // SAFETY: a plain lookup, and its answer is copied before anything else runs in this program of one thread
    let name = unsafe { let p = libc::getpwuid(uid); if p.is_null() { return Err("There is no such person.".into()); } CStr::from_ptr((*p).pw_name).to_string_lossy().into_owned() };
    if name.chars().all(|c| c.is_ascii_alphanumeric() || "-_.".contains(c)) { Ok((uid, name)) } else { Err("This account cannot share folders.".into()) }
}
fn put(l: &[Share]) -> Answer<()> {
    let helper = std::env::current_exe().ok().and_then(|p| p.parent().map(|d| d.join("argonix-firewall"))).unwrap_or_else(|| PathBuf::from("/usr/lib/argonix/bin/argonix-firewall"));
    let firewall = |on: &str| run("bash", &[&helper.to_string_lossy(), "share", on]);
    fs::create_dir_all("/etc/argonix").map_err(|e| e.to_string())?;
    if l.is_empty() {
        // first nobody reaches it any more
        let shut = firewall("off"); let _ = fs::remove_file(CARD);
        run("systemctl", &["disable", "--now", SERVICE])?;
        let _ = fs::remove_file(CONFIG); return write(LIST, "[]", 0o644).and(shut);
    }
    for d in ["private", "state", "cache"] { fs::create_dir_all(format!("{STATE}/{d}")).map_err(|e| e.to_string())?; }
    fs::set_permissions(format!("{STATE}/private"), fs::Permissions::from_mode(0o700)).map_err(|e| e.to_string())?;
    write(CONFIG, &config(l, &computer()), 0o644)?; write(LIST, &as_json(l).to_string(), 0o644)?;
    run("systemctl", &["enable", "--quiet", SERVICE])?; run("systemctl", &["reload-or-restart", SERVICE])?; firewall("on")?;
    let _ = fs::create_dir_all("/etc/avahi/services");
    write(CARD, "<?xml version=\"1.0\" standalone='no'?>\n<!DOCTYPE service-group SYSTEM \"avahi-service.dtd\">\n<service-group>\n  <name replace-wildcards=\"yes\">%h</name>\n  <service><type>_smb._tcp</type><port>445</port></service>\n</service-group>\n", 0o644)?;
    run("systemctl", &["start", "avahi-daemon.service"])
}
fn add(path: &str, name: &str, change: bool, everyone: bool) -> Answer<()> {
    let (uid, user) = person()?; let real = fs::canonicalize(path).map_err(|_| "The folder is not there.")?;
    good_path(&real, &user)?;
    let m = fs::metadata(&real).map_err(|e| e.to_string())?;
    if !m.is_dir() { return Err("Only folders can be shared.".into()); }
    if m.uid() != uid { return Err("The folder belongs to somebody else.".into()); }
    if !good_name(name) { return Err("That name cannot be used for a shared folder.".into()); }
    if Run::new("systemctl").args(["is-active", "--quiet", "smb.service"]).seconds(10).done().is_ok_and(|s| s.ok()) { return Err("Another file server, smb.service, is running on this computer.".into()); }
    let path = real.to_string_lossy().into_owned(); let mut l = shares(); l.retain(|s| s.path != path);
    if l.iter().any(|s| s.name.eq_ignore_ascii_case(name)) { return Err("There is already a shared folder with this name.".into()); }
    l.push(Share { path, name: name.into(), change, everyone, user: user.clone() });
    let mut word = String::new();
    if !everyone {
        std::io::stdin().take(1024).read_to_string(&mut word).map_err(|e| e.to_string())?;
        word = word.trim_end_matches('\n').to_string();
        if word.chars().count() < 4 || word.contains('\n') { return Err("The password is too short.".into()); }
    }
    // nothing half done stays: a folder that could not be shared is not reachable either
    let before = shares(); if let Err(e) = put(&l) { let _ = put(&before); return Err(e); }
    if !everyone {
        let s = Run::new("smbpasswd").args(["-c", CONFIG, "-a", "-s", &user]).input(format!("{word}\n{word}\n").as_bytes()).seconds(30).done().map_err(|e| e.to_string())?;
        if !s.ok() { put(&before)?; return Err(format!("The password could not be set: {}", tail(&s.error(), 200))); }
    }
    Ok(())
}
fn remove(path: &str) -> Answer<()> {
    let (_, user) = person()?; let mut l = shares(); let n = l.len();
    // one that is gone from the disk can be taken off too
    let real = fs::canonicalize(path).map(|p| p.to_string_lossy().into_owned()).unwrap_or_else(|_| path.into());
    l.retain(|s| !((s.path == real || s.path == path) && s.user == user));
    if l.len() == n { return Err("This folder is not shared.".into()); }
    put(&l)
}

fn main() {
    let a = arguments(USAGE); let a: Vec<&str> = a.iter().map(String::as_str).collect();
    let r = match a[..] {
        ["list"] => { say(&json!({ "computer": computer(), "shares": as_json(&shares()) }).to_string()); Ok(()) }
        ["add", ..] | ["remove", _] if !is_root() => Err("That needs an administrator.".into()),
        ["add", path, name, change @ ("view" | "change"), who @ ("everyone" | "password")] => add(path, name, change == "change", who == "everyone"),
        ["remove", path] => remove(path),
        _ => fail(USAGE, 2),
    };
    if let Err(e) = r { fail(&e, 1) }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn shares_only_what_is_ones_own() {
        for good in ["/home/me/Pictures", "/home/me/a/b c", "/run/media/me/DISK", "/run/media/me/DISK/x"] { assert!(good_path(Path::new(good), "me").is_ok(), "{good}"); }
        for bad in ["/home/me", "/home/you/x", "/home/me/.ssh", "/home/me/a/.b", "/etc", "/", "/home/meme/x", "/run/media/me", "/home/me/a%U", "/home/me/a\\", "/home/me/a\nb", "/home/me/x "] { assert!(good_path(Path::new(bad), "me").is_err(), "{bad}"); }
    }
    #[test]
    fn names() {
        for good in ["Pictures", "Our Films", "Übung", "a-b_c.d"] { assert!(good_name(good), "{good}"); }
        for bad in ["", "global", "Homes", "a]b", "x\n[y", "%U", ".x", "x$", "a/b", " a"] { assert!(!good_name(bad), "{bad}"); }
    }
    #[test]
    fn list_and_config() {
        let l = vec![Share { path: "/home/me/Films".into(), name: "Films".into(), change: false, everyone: true, user: "me".into() }, Share { path: "/home/me/W".into(), name: "Work".into(), change: true, everyone: false, user: "me".into() }];
        assert_eq!(read_list(&as_json(&l).to_string()), l); assert!(read_list("nonsense").is_empty());
        let c = config(&l, "box"); let (films, work) = c.split_once("[Work]").unwrap();
        assert!(films.contains("[Films]\n    path = /home/me/Films\n    read only = yes") && films.contains("guest only = yes"));
        assert!(work.contains("read only = no") && work.contains("valid users = me") && work.contains("guest ok = no"));
    }
}
