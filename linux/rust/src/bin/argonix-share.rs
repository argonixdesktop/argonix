// argonix-share - folders that other computers on the network share
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::{Run, Said, arguments, fail, is_root, say, secret, tail};
use std::fs::{DirBuilder, OpenOptions};
use std::io::{ErrorKind, Read, Write};
use std::net::{IpAddr, Ipv4Addr, SocketAddr, TcpStream, ToSocketAddrs};
use std::os::fd::AsRawFd;
use std::os::unix::fs::{DirBuilderExt, OpenOptionsExt};
use std::path::{Path, PathBuf};
use std::time::Duration;

const USAGE: &str = "argonix-share - folders that other computers on the network share (SMB: Windows, Macs, NAS)
usage: argonix-share list HOST ADDRESS            says a line per shared folder: its name, a tab, its comment
       argonix-share connect HOST ADDRESS SHARE   mounts one below /run/media/NAME and says where
       argonix-share disconnect PATH
The name and the password come as two lines on standard input, a third line \"keep\" stores them once they were accepted.
Without them the stored ones are used, or a guest's. ADDRESS may be - for a HOST to be looked up.
Exit status 3: a name and password are needed or were wrong, 4: the computer does not answer, 5: there is no such folder.
mount and unmount are for argonix-share itself: it runs them as root through pkexec";
const LOGIN: i32 = 3;
const AWAY: i32 = 4;
const MISSING: i32 = 5;

fn good_host(h: &str) -> bool {
    let b = h.as_bytes(); let end = |c: &u8| c.is_ascii_alphanumeric() || *c == b'_';
    (1..=253).contains(&b.len()) && end(&b[0]) && end(&b[b.len() - 1]) && b.iter().all(|c| end(c) || b".-".contains(c))
}
/// Whether a character can be seen, or is a plain space: none that end a line, turn the direction of writing or hide.
fn visible(c: char) -> bool {
    !c.is_control() && (c == ' ' || !c.is_whitespace()) && !matches!(c, '\u{ad}' | '\u{600}'..='\u{605}' | '\u{61c}' | '\u{6dd}' | '\u{70f}' | '\u{890}'..='\u{891}' | '\u{8e2}' | '\u{180e}'
        | '\u{200b}'..='\u{200f}' | '\u{202a}'..='\u{202e}' | '\u{2060}'..='\u{206f}' | '\u{e000}'..='\u{f8ff}' | '\u{feff}' | '\u{fff0}'..='\u{fffb}' | '\u{fffe}'..='\u{ffff}' | '\u{110bd}' | '\u{110cd}'
        | '\u{13430}'..='\u{1343f}' | '\u{1bca0}'..='\u{1bca3}' | '\u{1d173}'..='\u{1d17a}' | '\u{e0000}'..)
}
fn good_share(s: &str) -> bool { !s.is_empty() && s.chars().count() <= 80 && !s.starts_with('.') && s.chars().all(|c| c != '/' && c != '\\' && visible(c)) }
fn host_name(h: &str) -> &str { if good_host(h) { h } else { fail("That is not the name of a computer.", AWAY) } }
fn share_name(s: &str) -> &str { if good_share(s) { s } else { fail("That is not the name of a shared folder.", MISSING) } }
fn ip(a: &str) -> Ipv4Addr { a.parse().unwrap_or_else(|_| fail("That is not an address.", AWAY)) }

// --- as the person

fn address(host: &str, given: &str) -> Ipv4Addr {
    if given != "-" { return ip(given); }
    // names in .local are asked for on the network itself, which the C library does not do here
    if host.ends_with(".local") && let Ok(s) = Run::new("avahi-resolve").args(["-4", "-n", host]).seconds(15).done() {
        let t = s.text(); let w: Vec<&str> = t.split_whitespace().collect();
        if let [_, a] = w[..] { return ip(a); }
    }
    let found = (host, 445).to_socket_addrs().ok().and_then(|mut l| l.find_map(|a| match a.ip() { IpAddr::V4(a) => Some(a), IpAddr::V6(_) => None }));
    found.unwrap_or_else(|| fail("There is no computer with that name.", AWAY))
}

type Person = (String, String);
fn store(host: &str) -> Option<PathBuf> {
    let set = |n: &str| std::env::var_os(n).filter(|v| !v.is_empty()).map(PathBuf::from);
    let base = set("XDG_DATA_HOME").or_else(|| Some(set("HOME")?.join(".local/share")))?;
    Some(base.join("argonix/servers").join(host.to_ascii_lowercase() + ".cred"))
}
/// Encrypted by systemd for this person on this computer, never written down in the clear.
fn creds(verb: &str, host: &str, data: &[u8]) -> Result<Vec<u8>, String> {
    let name = format!("--name=argonix-server-{}", host.to_ascii_lowercase());
    let s = Run::new("systemd-creds").as_person().args(["--user", &name, verb, "-", "-"]).input(data).seconds(30).done().map_err(|e| e.to_string())?;
    if s.ok() && !s.out.is_empty() { Ok(s.out) } else { Err(tail(&s.error(), 200).to_string()) }
}
fn keep(host: &str, who: &Person) {
    let write = || -> Result<(), String> {
        let b = creds("encrypt", host, serde_json::json!([who.0, who.1]).to_string().as_bytes())?;
        let f = store(host).ok_or("there is no home folder")?; let dir = f.parent().ok_or("there is no home folder")?;
        let new = f.with_extension("cred.new");
        let go = || -> std::io::Result<()> {
            if let Some(up) = dir.parent() { std::fs::create_dir_all(up)?; }
            match DirBuilder::new().mode(0o700).create(dir) { Err(e) if e.kind() != ErrorKind::AlreadyExists => return Err(e), _ => () }
            OpenOptions::new().write(true).create(true).truncate(true).mode(0o600).open(&new)?.write_all(&b)?;
            std::fs::rename(&new, &f)
        };
        go().map_err(|e| e.to_string())
    };
    if let Err(e) = write() { let _ = writeln!(std::io::stderr(), "The password could not be stored: {e}"); }
}
fn stored(host: &str) -> Option<Person> {
    serde_json::from_slice(&creds("decrypt", host, &std::fs::read(store(host)?).ok()?).ok()?).ok()
}

/// All that comes on standard input, which is never much.
fn input() -> String {
    let mut b = vec![];
    if std::io::stdin().take(16384).read_to_end(&mut b).is_err() { return String::new(); }
    String::from_utf8(b).unwrap_or_else(|_| fail("The name or the password was not accepted.", LOGIN))
}
/// The name and password to use, and whether to keep them.
fn person(host: &str) -> (Person, bool) {
    let t = input(); let mut l = t.split('\n'); let mut line = || l.next().unwrap_or("").to_string();
    let who = (line(), line());
    if !who.0.is_empty() { return (who, line() == "keep"); }
    (stored(host).unwrap_or_else(|| ("guest".into(), String::new())), false)
}
/// The file the programs of Samba read a login from, AS they want it: with spaces around = or without.
fn login(who: &Person, eq: &str) -> std::os::fd::OwnedFd {
    let (domain, user) = who.0.split_once('\\').unwrap_or(("", &who.0));
    let mut t = format!("username{eq}{user}\npassword{eq}{}\n", who.1);
    if !domain.is_empty() { t += &format!("domain{eq}{domain}\n"); }
    secret(t.as_bytes()).unwrap_or_else(|e| fail(&format!("It could not be connected: {e}"), 1))
}
/// Whether neither can break out of its line in that file.
fn one_line(who: &Person) -> bool { !who.0.is_empty() && !who.0.chars().chain(who.1.chars()).any(|c| c < ' ') }

fn reachable(place: Ipv4Addr) {
    if TcpStream::connect_timeout(&SocketAddr::from((place, 445)), Duration::from_secs(6)).is_err() { fail("The computer does not answer.", AWAY); }
}

/// The folders in what smbclient -g -L says, and their comments. Those that end in $ are for administrators.
fn folders(said: &str) -> Vec<(&str, &str)> {
    said.lines().filter_map(|l| l.strip_prefix("Disk|")?.rsplit_once('|')).filter(|(n, _)| !n.is_empty() && !n.ends_with('$')).collect()
}
fn list(host: &str, place: &str) {
    let (who, keeping) = person(host);
    if !one_line(&who) { fail("The name or the password was not accepted.", LOGIN); }
    let place = address(host, place); reachable(place);
    let f = login(&who, " = ");
    let s = Run::new("smbclient").args(["-s", "/dev/null", "-g", "-t", "10", "-A", &format!("/proc/self/fd/{}", f.as_raw_fd()), "-I", &place.to_string(), "-L", host])
        .pass(&f).seconds(40).done().unwrap_or_else(|e| fail(&format!("The computer did not say what it shares: {e}"), AWAY));
    if !s.ok() {
        let said = s.text() + &s.error();
        if ["LOGON_FAILURE", "ACCESS_DENIED", "ACCOUNT_", "PASSWORD_", "LOGON_TYPE"].iter().any(|w| said.contains(w)) { fail("The name or the password was not accepted.", LOGIN); }
        fail(&format!("The computer did not say what it shares: {}", tail(&said, 200)), AWAY);
    }
    if keeping { keep(host, &who); }
    for (name, comment) in folders(&s.text()) { say(&format!("{name}\t{comment}")); }
}

fn as_root(args: &[&str], data: &str) -> Said {
    // the file itself, as polkit's rules name it
    let me = std::env::current_exe().unwrap_or_else(|e| fail(&format!("It could not be connected: {e}"), 1));
    Run::new("pkexec").as_person().args([me]).args(args).input(data.as_bytes()).done().unwrap_or_else(|e| fail(&format!("It could not be connected: {e}"), 1))
}
fn connect(host: &str, place: &str, share: &str) {
    let (who, keeping) = person(host); let place = address(host, place); reachable(place);
    let s = as_root(&["mount", host, &place.to_string(), share], &format!("{}\n{}\n", who.0, who.1));
    if s.ok() && keeping { keep(host, &who); }
    let t = s.text(); if !t.is_empty() { say(t.trim_end_matches('\n')); }
    if !s.ok() { fail(s.error().trim(), s.code.filter(|c| [LOGIN, AWAY, MISSING].contains(c)).unwrap_or(1)); }
}
fn disconnect(path: &str) {
    let s = as_root(&["unmount", path], "");
    if !s.ok() { fail(s.error().trim(), s.code.unwrap_or(1)); }
}

// --- as root, for the person who asked

struct Asking { name: String, uid: u32, gid: u32 }
fn asking() -> Asking {
    let find = || {
        if !is_root() { return None; }
        let uid: u32 = std::env::var("PKEXEC_UID").ok()?.parse().ok()?;
        // SAFETY: the program has one thread here, so what getpwuid points to stays until it is copied
        let (name, gid) = unsafe {
            let p = libc::getpwuid(uid);
            if p.is_null() { return None; }
            (std::ffi::CStr::from_ptr((*p).pw_name).to_str().ok()?.to_string(), (*p).pw_gid)
        };
        // it becomes the name of a folder
        (!name.is_empty() && !name.starts_with('.') && !name.contains('/')).then_some(Asking { name, uid, gid })
    };
    find().unwrap_or_else(|| fail("This is for argonix-share itself.", 1))
}

/// \040 and the like in the kernel's lists, as they were.
fn plain(s: &[u8]) -> Option<String> {
    let (mut out, mut i) = (vec![], 0);
    while i < s.len() {
        let code = (s[i] == b'\\').then(|| std::str::from_utf8(s.get(i + 1..i + 4)?).ok()).flatten().and_then(|d| u8::from_str_radix(d, 8).ok());
        match code { Some(c) => { out.push(c); i += 4 } None => { out.push(s[i]); i += 1 } }
    }
    String::from_utf8(out).ok()
}
/// The shares below a person's folder in the kernel's list: where, and what.
fn mounted(list: &[u8], folder: &str) -> Vec<(String, String)> {
    list.split(|c| *c == b'\n').filter_map(|l| {
        let mut w = l.split(|c| *c == b' '); let at = plain(w.nth(4)?)?;
        w.find(|x| *x == b"-")?;
        let (kind, source) = (w.next()?, plain(w.next()?)?);
        ([&b"cifs"[..], b"smb3"].contains(&kind) && Path::new(&at).parent() == Some(Path::new(folder))).then_some((at, source))
    }).collect()
}
fn mounts(folder: &str) -> Vec<(String, String)> {
    mounted(&std::fs::read("/proc/self/mountinfo").unwrap_or_else(|e| fail(&format!("It could not be connected: {e}"), 1)), folder)
}

fn why_not(out: &str, err: &str) -> (String, i32) {
    let said = format!("{out}{err}");
    let n: i32 = said.split_once("mount error(").and_then(|(_, r)| r.split_once(')')?.0.parse().ok()).unwrap_or(0);
    match n {
        // mount.cifs takes no names with a comma, and says so in its own way
        _ if err.contains("credential file") => ("The name or the password was not accepted.".into(), LOGIN),
        libc::EACCES | libc::EPERM | libc::ENOKEY | libc::EKEYEXPIRED | libc::EKEYREVOKED | libc::EKEYREJECTED => ("The name or the password was not accepted.".into(), LOGIN),
        libc::ENOENT | libc::ENXIO => ("There is no such folder.".into(), MISSING),
        libc::ENETUNREACH | libc::ETIMEDOUT | libc::ECONNREFUSED | libc::EHOSTDOWN | libc::EHOSTUNREACH | libc::EINPROGRESS => ("The computer does not answer.".into(), AWAY),
        _ => (format!("It could not be connected: {}", tail(&said, 300)), 1),
    }
}
fn mount(host: &str, place: &str, share: &str) {
    let me = asking(); host_name(host); share_name(share); let place = ip(place);
    let t = input(); let mut l = t.split('\n'); let mut line = || l.next().unwrap_or("").to_string();
    let who = (line(), line());
    if !one_line(&who) { fail("The name or the password was not accepted.", LOGIN); }
    let (folder, source) = (format!("/run/media/{}", me.name), format!("//{host}/{share}"));
    if let Some((at, _)) = mounts(&folder).into_iter().find(|(_, what)| what.to_lowercase() == source.to_lowercase()) { return say(&at); }
    let no = |e: std::io::Error| -> ! { fail(&format!("It could not be connected: {e}"), 1) };
    // as UDisks makes it: root's, and only this person can look inside
    if !Path::new(&folder).is_dir() {
        std::fs::create_dir_all("/run/media").unwrap_or_else(|e| no(e));
        DirBuilder::new().mode(0o700).create(&folder).unwrap_or_else(|e| no(e));
        if !Run::new("setfacl").args(["-m", &format!("u:{}:rx", me.uid), &folder]).done().is_ok_and(|s| s.ok()) {
            // the next try makes it again, instead of finding one nobody can look into
            let _ = std::fs::remove_dir(&folder);
            fail("It could not be connected: the folder for it could not be made", 1);
        }
    }
    let at = (0..100).map(|n| if n == 0 { format!("{folder}/{share}") } else { format!("{folder}/{share}{n}") }).find(|at| match DirBuilder::new().mode(0o700).create(at) {
        Ok(()) => true, Err(e) if e.kind() == ErrorKind::AlreadyExists => false, Err(e) => no(e),
    }).unwrap_or_else(|| fail("There is no place left for it.", 1));
    let f = login(&who, "=");
    // soft and the short echo: a server that went away is an error after a while, not a program that hangs
    let options = format!("credentials=/proc/self/fd/{},ip={place},uid={},gid={},forceuid,forcegid,file_mode=0600,dir_mode=0700,nosuid,nodev,soft,echo_interval=10,iocharset=utf8", f.as_raw_fd(), me.uid, me.gid);
    let s = Run::new("mount.cifs").args([&source, &at, "-o", &options]).pass(&f).done();
    if s.as_ref().is_ok_and(Said::ok) { return say(&at); }
    let _ = std::fs::remove_dir(&at);
    let s = s.unwrap_or_else(|e| no(e));
    let (text, code) = why_not(&s.text(), &s.error()); fail(&text, code)
}
fn unmount(path: &str) {
    let folder = format!("/run/media/{}", asking().name);
    if !mounts(&folder).iter().any(|(at, _)| at == path) { fail("That is not a connected folder.", MISSING); }
    let s = match Run::new("umount").args(["-i", path]).seconds(15).done() {
        // the server is gone: nothing can be written any more
        Err(e) if e.kind() == ErrorKind::TimedOut => Run::new("umount").args(["-i", "-f", "-l", path]).done(),
        r => r,
    }.unwrap_or_else(|e| fail(&format!("It could not be disconnected: {e}"), 1));
    if !s.ok() { fail(s.error().trim(), 1); }
    let _ = std::fs::remove_dir(path);
}

fn main() {
    let args = arguments(USAGE);
    match args.iter().map(String::as_str).collect::<Vec<_>>()[..] {
        ["list", host, place] => list(host_name(host), place),
        ["connect", host, place, share] => connect(host_name(host), place, share_name(share)),
        ["disconnect", path] => disconnect(path),
        ["mount", host, place, share] => mount(host, place, share),
        ["unmount", path] => unmount(path),
        _ => fail(USAGE, 1),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn names() {
        for h in ["nas", "NAS_1", "a.b-c.local", "10.0.0.1", "_x"] { assert!(good_host(h), "{h}"); }
        for h in ["", "-x", "x-", ".x", "a b", "a/b", "a,b", "ä", "a\n", &"a".repeat(254)] { assert!(!good_host(h), "{h}"); }
        for s in ["Public", "My Files", "Büro", "Bu\u{308}ro", "a,b", "50%", "it's", "写真"] { assert!(good_share(s), "{s}"); }
        for s in ["", ".x", "..", "a/b", "a\\b", "a\nb", "a\u{202e}b", "a\u{a0}b", "a\u{200b}b", "a\u{2028}b", "a\u{feff}", "a\u{85}b", &"a".repeat(81)] { assert!(!good_share(s), "{s:?}"); }
    }
    #[test]
    fn the_kernels_list() {
        let l = b"1 2 0:5 / /run/media/me/My\\040Files rw,nosuid shared:7 - cifs //nas/My\\040Files rw\n1 2 0:5 / /run/media/you/x rw - cifs //nas/x rw\n1 2 0:5 / /run/media/me/usb rw - ext4 /dev/sdb1 rw\n1 2 0:5 / /run/media/me/a/b rw - smb3 //nas/b rw\n\nx";
        assert_eq!(mounted(l, "/run/media/me"), [("/run/media/me/My Files".to_string(), "//nas/My Files".to_string())]);
        assert_eq!(plain(b"a\\134b\\9\\").as_deref(), Some("a\\b\\9\\"));
    }
    #[test]
    fn what_a_server_shares() {
        assert_eq!(folders("Disk|Public|For all\nDisk|C$|\nIPC|IPC$|x\nDisk|a|b|c\nDisk||\nSMB1 disabled\n"), [("Public", "For all"), ("a|b", "c")]);
    }
    #[test]
    fn reasons() {
        assert_eq!(why_not("", "mount error(13): Permission denied").1, LOGIN);
        assert_eq!(why_not("", "mount error(2): No such file").1, MISSING);
        assert_eq!(why_not("", "mount error(113): could not connect").1, AWAY);
        assert_eq!(why_not("", "error 2 opening credential file x").1, LOGIN);
        assert_eq!(why_not("", "what").1, 1);
    }
    #[test]
    fn logins_stay_in_their_line() {
        assert!(one_line(&("me".into(), "pass word,=".into())) && !one_line(&("me".into(), "a\nuid=0".into())) && !one_line(&("a\rb".into(), "".into())) && !one_line(&("".into(), "x".into())));
        let mut t = String::new(); std::fs::File::from(login(&("WORK\\me".into(), "p".into()), "=")).read_to_string(&mut t).unwrap();
        assert_eq!(t, "username=me\npassword=p\ndomain=WORK\n");
    }
}
