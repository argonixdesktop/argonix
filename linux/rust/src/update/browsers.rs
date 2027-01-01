// The browsers: each comes from who makes it, with their signature. Google's terms do not let others hand Chrome on
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::packages::{Package, why};
use super::*;
use regex_lite::Regex;
use sha2::{Digest, Sha256};
use std::collections::HashMap;

#[derive(Clone, Debug, PartialEq)]
pub struct Deb { pub browser: &'static str, pub file: String, pub sum: String }
#[derive(Clone)]
pub struct Browser {
    pub key: &'static str, title: &'static str, package: &'static str, deb: &'static str, entry: &'static str, license: &'static str, url: &'static str,
    at: &'static str, suite: &'static str, signing: &'static str, signer: &'static str, needs: &'static str,
}
static BROWSERS: [Browser; 2] = [
    Browser { key: "chrome", title: "Google Chrome", package: "google-chrome", deb: "google-chrome-stable", entry: "google-chrome.desktop", license: "custom:chrome", url: "https://www.google.com/chrome",
        at: "https://dl.google.com/linux/chrome/deb/", suite: "stable", signing: "https://dl.google.com/linux/linux_signing_key.pub",
        signer: "EB4C1BFD4F042F6DDDCCEC917721F63BD38B4796", // as on google.com/linuxrepositories, it signs the keys in use
        needs: "alsa-lib gtk3 libcups libxss libxtst nss ttf-liberation xdg-utils" },
    Browser { key: "firefox", title: "Firefox", package: "firefox-mozilla", deb: "firefox", entry: "firefox.desktop", license: "MPL-2.0", url: "https://www.firefox.com",
        at: "https://packages.mozilla.org/apt/", suite: "mozilla", signing: "https://packages.mozilla.org/apt/repo-signing-key.gpg",
        signer: "35BAA0B33E9EB396F59CA838C0BA5CE6DC6315A3", // as Mozilla prints it where it explains its .deb packages
        needs: "alsa-lib dbus ffmpeg fontconfig gtk3 libpulse libxcomposite libxcursor libxdamage libxi libxrandr libxt mime-types nss" },
];
pub fn known(key: &str) -> Option<&'static Browser> { BROWSERS.iter().find(|b| b.key == key) }

type Fetch<'a> = &'a dyn Fn(&str, &str, u32) -> Res<()>;
fn fetch(url: &str, to: &str, seconds: u32) -> Res<()> {
    // a line that stands still for half a minute is no line
    let s = tool("curl").seconds(u64::from(seconds) + 10).args(["-fsSL", "--proto", "=https", "--tlsv1.2", "--connect-timeout", "15", "-y", "30", "-Y", "1000", "-m", &seconds.to_string(), "-o", to, url])
        .done().map_err(|e| Trouble::new("offline", e.to_string()))?;
    if s.ok() { Ok(()) } else { Err(Trouble::new("offline", tail(&s.error(), 300))) }
}
fn hex(b: &[u8]) -> String { b.iter().map(|b| format!("{b:02x}")).collect() }
fn sum_of(path: &str) -> io::Result<String> { let mut h = Sha256::new(); io::copy(&mut std::fs::File::open(path)?, &mut h)?; Ok(hex(&h.finalize())) }

fn installed(b: &Browser) -> Res<Option<String>> { Ok(run("pacman", &["-Q", b.package])?.text().split_whitespace().nth(1).map(String::from)) }
fn later(a: &str, b: &str) -> Res<bool> { ok("vercmp", &[a, b])?.trim().parse::<i32>().map(|n| n > 0).map_err(|_| Trouble::new("failed", "vercmp is not understood")) }

/// The sum the signed text names for the list of packages.
fn signed_sum(release: &str) -> Option<&str> {
    release.split_once("\nSHA256:")?.1.lines().find_map(|l| {
        let w: Vec<&str> = l.strip_prefix(' ')?.split_whitespace().collect();
        match w[..] { [sum, _, "main/binary-amd64/Packages"] if sum.len() == 64 && sum.bytes().all(|c| c.is_ascii_hexdigit()) => Some(sum), _ => None }
    })
}
/// The packages of this browser in the list: version, file, size and sum. Those with something odd in them are left out.
fn offered(list: &str, deb: &str) -> Vec<(String, String, u64, String)> {
    let (version, file) = (Regex::new(r"^[0-9.]+-[0-9]+$").expect("a good pattern"), Regex::new(r"^pool/[A-Za-z0-9_./~-]+\.deb$").expect("a good pattern"));
    list.split("\n\n").filter_map(|e| {
        let f: HashMap<&str, &str> = e.lines().filter(|l| l.starts_with(|c: char| c.is_ascii_uppercase())).filter_map(|l| l.split_once(": ")).collect();
        if *f.get("Package")? != deb || *f.get("Architecture").unwrap_or(&"amd64") != "amd64" { return None; }
        // 162.0.2~build1 is 162.0.2-1 here
        let v = f.get("Version")?.replace("~build", "-"); let at = *f.get("Filename")?; let sum = f.get("SHA256")?.to_ascii_lowercase();
        (version.is_match(&v) && file.is_match(at) && !at.contains("..") && sum.len() == 64).then_some((v, at.to_string(), f.get("Size")?.parse().ok()?, sum))
    }).collect()
}
/// The newest one its maker has signed, nothing when HAD is as new.
fn newest(b: &Browser, had: Option<&str>, below: &str, fetch: Fetch) -> Res<Option<Package>> {
    std::fs::create_dir_all(below)?;
    let t = Folder::new(below)?; let (lists, key, signed, list, release, home) = (format!("{}dists/{}", b.at, b.suite), t.at("key"), t.at("in"), t.at("list"), t.at("release"), t.at("gpg"));
    fetch(b.signing, &key, 60)?; fetch(&format!("{lists}/InRelease"), &signed, 60)?; fetch(&format!("{lists}/main/binary-amd64/Packages"), &list, 60)?;
    std::fs::DirBuilder::new().mode(0o700).create(&home)?;
    let gpg = |a: &[&str]| run("gpg", &[&["--homedir", &home, "--batch", "--no-autostart"], a].concat());
    gpg(&["--import", &key])?;
    // only what was signed is read, not what stands around it
    let s = gpg(&["--status-fd", "1", "--output", &release, "--decrypt", &signed])?;
    let end = format!(" {}", b.signer);
    if !s.ok() || !s.text().lines().any(|l| l.starts_with("[GNUPG:] VALIDSIG ") && l.ends_with(&end)) { return Err(Trouble::new("source", format!("the signature for {} is not good", b.title))); }
    // read once: what is checked is what is used
    let text = std::fs::read(&list)?;
    if signed_sum(&read(&release)?) != Some(&hex(&Sha256::digest(&text))) { return Err(Trouble::new("source", format!("the list with {} is not the signed one", b.title))); }
    let mut best: Option<(String, String, u64, String)> = None;
    for o in offered(&String::from_utf8_lossy(&text), b.deb) { if best.as_ref().map_or(Ok(true), |n| later(&o.0, &n.0))? { best = Some(o); } }
    let (version, file, size, sum) = best.ok_or_else(|| Trouble::new("source", format!("{} is not in the list", b.title)))?;
    if let Some(h) = had && !later(&version, h)? { return Ok(None); }
    Ok(Some(Package { repo: "browsers".into(), name: b.package.into(), version, had: had.map(String::from), size, deb: Some(Deb { browser: b.key, file, sum }) }))
}
/// The installed ones that are not the newest.
pub fn newer() -> Vec<Package> {
    // they are an extra: when a maker cannot be asked, all others still get their updates
    BROWSERS.iter().filter_map(|b| installed(b).and_then(|had| match had { Some(h) => newest(b, Some(&h), HERE, &fetch), None => Ok(None) })
        .unwrap_or_else(|e| { let _ = writeln!(io::stderr(), "{}: {e}", b.title); None })).collect()
}

const CHROME: &str = r#"#!/bin/bash
# starts Chrome with what ~/.config/chrome-flags.conf says
flags=${XDG_CONFIG_HOME:-$HOME/.config}/chrome-flags.conf
[ ! -f "$flags" ] || mapfile -t more < <(grep -v '^#' "$flags" | xargs -n1)
# on graphics cards without fences its pages flicker on Wayland
[ -z "$ARGONIX_NO_FENCES" ] || [[ " ${more[*]} $*" = *" --ozone-platform"* ]] || set -- --ozone-platform=x11 "$@"
exec /opt/google/chrome/google-chrome "${more[@]}" "$@"
"#;
fn chrome_entry(t: &str) -> String {
    let t = t.replace("x-scheme-handler/ftp;", "").replace("x-scheme-handler/ftp", "");
    if t.contains("StartupWMClass=Google-chrome") { return t; }
    t.split_inclusive('\n').map(|l| if l.starts_with("Exec=") { format!("StartupWMClass=Google-chrome\n{l}") } else { l.into() }).collect()
}
fn firefox_entry(t: &str) -> String {
    let mut first = true;
    t.split_inclusive('\n').map(|l| if l.starts_with("MimeType=") && std::mem::take(&mut first) { "MimeType=text/html;application/xhtml+xml;application/pdf;x-scheme-handler/http;x-scheme-handler/https;\n" } else { l }).collect()
}
/// The maker's .deb as a package of pacman in the folder D.
fn make(p: &Package, d: &str, cache: &str, fetch: Fetch) -> Res<String> {
    let odd = || Trouble::new("failed", "that is no browser"); let c = p.deb.as_ref().ok_or_else(odd)?; let o = known(c.browser).ok_or_else(odd)?;
    // pacman fetches packages as a user of its own, the rest is nobody's business
    let w = format!("{d}/work"); std::fs::DirBuilder::new().mode(0o700).create(&w)?;
    let (deb, root) = (format!("{w}/deb"), format!("{w}/root"));
    fetch(&format!("{}{}", o.at, c.file), &deb, 3000)?;
    if sum_of(&deb)? != c.sum { return Err(Trouble::new("source", format!("{} is not what was signed", o.title))); }
    std::fs::create_dir(&root)?;
    let inside = ok("bsdtar", &["-tf", &deb])?; let data = inside.lines().find(|n| n.starts_with("data.tar") && !n.contains('/')).ok_or_else(|| Trouble::new("failed", "nothing is in the file"))?;
    ok("bsdtar", &["-xf", &deb, "-C", &w, data])?; ok("bsdtar", &["-xpf", &format!("{w}/{data}"), "-C", &root])?;
    gone(&deb)?; gone(format!("{w}/{data}"))?;
    if o.key == "chrome" {
        let g = format!("{root}/opt/google/chrome");
        // it is a link there, and would be written through
        gone(format!("{root}/usr/bin/google-chrome-stable"))?; put(format!("{root}/usr/bin/google-chrome-stable"), CHROME, 0o755)?;
        for e in std::fs::read_dir(&g)? {
            let e = e?; let n = e.file_name().to_string_lossy().into_owned();
            let Some(size) = n.strip_prefix("product_logo_").and_then(|n| n.strip_suffix(".png")) else { continue };
            if !size.is_empty() && size.bytes().all(|c| c.is_ascii_digit()) {
                let to = format!("{root}/usr/share/icons/hicolor/{size}x{size}/apps"); std::fs::create_dir_all(&to)?; std::fs::copy(e.path(), format!("{to}/google-chrome.png"))?;
            }
            std::fs::remove_file(e.path())?;
        }
        let lic = format!("{g}/WidevineCdm/LICENSE");
        if Path::new(&lic).exists() { let to = format!("{root}/usr/share/licenses/google-chrome-stable"); std::fs::create_dir_all(&to)?; std::fs::copy(lic, to + "/WidevineCdm-LICENSE.txt")?; }
        // Google's own updater is for Debian
        gone(format!("{root}/etc/cron.daily"))?; gone(format!("{g}/cron"))?;
        // Chrome shuts its pages in with it, and does not start when it may not
        std::fs::set_permissions(format!("{g}/chrome-sandbox"), std::fs::Permissions::from_mode(0o4755))?;
        let e = format!("{root}/usr/share/applications/{}", o.entry); put(&e, &chrome_entry(&read(&e)?), 0o644)?;
    } else {
        // the title bar of Argonix over its tabs, as with the other programs. Firefox's own settings can change it
        put(format!("{root}/usr/lib/firefox/defaults/pref/argonix.js"), "pref(\"browser.tabs.inTitlebar\", 0);\n", 0o644)?;
        // mail stays with Mail, and pictures and papers with what opens them, unless somebody chooses otherwise
        let e = format!("{root}/usr/share/applications/{}", o.entry); put(&e, &firefox_entry(&read(&e)?), 0o644)?;
    }
    let _ = std::fs::remove_dir(format!("{root}/etc")); // only goes when it is empty
    let size: u64 = files(Path::new(&root)).iter().map(|f| f.1.len()).sum();
    let mut info = format!("pkgname = {0}\npkgbase = {0}\nxdata = pkgtype=pkg\npkgver = {1}\npkgdesc = {2}, from its maker\nurl = {3}\nbuilddate = {4}\npackager = Argonix\nsize = {size}\narch = x86_64\nlicense = {5}\n", o.package, p.version, o.title, o.url, time(), o.license);
    if o.key == "firefox" { info += "provides = firefox\nconflict = firefox\n"; }
    for x in o.needs.split(' ') { info += &format!("depend = {x}\n"); }
    put(format!("{root}/.PKGINFO"), &info, 0o644)?;
    let mut names = std::fs::read_dir(&root)?.map(|e| e.map(|e| e.file_name().to_string_lossy().into_owned())).collect::<io::Result<Vec<_>>>()?; names.sort();
    let tar = |a: &[&str]| -> Res<String> { worked("bsdtar", tool("bsdtar").dir(&root).args(a).args(&names).done()?) };
    tar(&["-czf", ".MTREE", "--format=mtree", "--options=!all,use-set,type,uid,gid,mode,time,size,sha256,link"])?;
    // little squeezing: it is unpacked again right away
    let pkg = format!("{d}/{}-{}-x86_64.pkg.tar.zst", o.package, p.version);
    tar(&["--uid", "0", "--gid", "0", "--zstd", "--options", "zstd:compression-level=1", "-cf", &pkg, ".MTREE"])?;
    gone(&w)?; std::fs::set_permissions(&pkg, std::fs::Permissions::from_mode(0o644))?;
    // one made at an earlier try is not the same to the byte, pacman would take it for a broken one
    for e in std::fs::read_dir(cache).into_iter().flatten().flatten() { if e.file_name().to_string_lossy().starts_with(&format!("{}-", o.package)) { gone(e.path())?; } }
    Ok(pkg)
}
/// New browsers as a repository of their own, for the one update. Gives back those that could not be had.
pub fn make_ready(what: &[Package]) -> Res<Vec<Package>> {
    let d = format!("{HERE}/browsers"); gone(&d)?; std::fs::create_dir_all(&d)?;
    let (mut made, mut lost) = (vec![], vec![]);
    for p in what.iter().filter(|p| p.deb.is_some()) {
        match make(p, &d, CACHE, &fetch) { Ok(f) => made.push(f), Err(e) => { let _ = writeln!(io::stderr(), "{}: {e}", p.name); lost.push(p.clone()); gone(format!("{d}/work"))?; } }
    }
    if !made.is_empty() {
        let db = format!("{d}/browsers.db.tar.zst"); let mut a = vec!["-q", &db]; a.extend(made.iter().map(String::as_str)); ok("repo-add", &a)?;
        std::fs::copy(&db, format!("{HERE}/db/sync/browsers.db"))?;
        let c = format!("{HERE}/pacman.conf"); let t = read(&c)?;
        put(&c, &format!("{t}\n[browsers]\nSigLevel = Optional TrustAll\nServer = file://{d}\n"), 0o644)?;
    }
    Ok(lost)
}

// somebody chose one that is not there yet, because there was no internet when Argonix was installed
const WANTED: &str = "/etc/argonix/browser-wanted";
const DOCK: &str = "/etc/argonix/dock";
const DEFAULTS: &str = "/etc/xdg/mimeapps.list";
/// The settings of pacman for a package that was made here: its own signature was the maker's.
fn unsigned(conf: &str) -> String {
    conf.split_inclusive('\n').filter(|l| !l.trim_start().starts_with("LocalFileSigLevel")).collect::<String>().replacen("[options]\n", "[options]\nLocalFileSigLevel = Optional\n", 1)
}
fn opens_links(had: &str, entry: &str) -> Option<String> {
    if had.contains("x-scheme-handler/http=") { return None; }
    let head = "[Default Applications]\n"; let lines: String = ["x-scheme-handler/http", "x-scheme-handler/https", "text/html", "application/xhtml+xml"].iter().map(|t| format!("{t}={entry}\n")).collect();
    Some(if had.contains(head) { had.replacen(head, &(head.to_string() + &lines), 1) } else {
        let gap = if had.is_empty() || had.ends_with('\n') { "" } else { "\n" }; format!("{had}{gap}{head}{lines}")
    })
}
fn without(had: &str, entry: &str) -> String {
    had.split_inclusive('\n').filter(|l| !l.trim_end_matches('\n').split_once('=').is_some_and(|(k, v)| !k.is_empty() && v.strip_suffix(';').unwrap_or(v) == entry)).collect()
}
fn put_on(b: &Browser) -> Res<()> {
    let d = format!("{HERE}/browser"); gone(&d)?; std::fs::create_dir_all(&d)?;
    let go = || -> Res<()> {
        let new = newest(b, None, HERE, &fetch)?.ok_or_else(|| Trouble::new("source", "there is none"))?; let pkg = make(&new, &d, CACHE, &fetch)?;
        let c = format!("{d}/pacman.conf"); put(&c, &unsigned(&read("/etc/pacman.conf")?), 0o644)?;
        // a new system has no lists yet, and a browser may need what is not there. Where there are some they stay, see packages::check
        if !std::fs::read_dir("/var/lib/pacman/sync").is_ok_and(|d| d.flatten().any(|e| e.path().extension().is_some_and(|x| x == "db"))) {
            let s = run("pacman", &["--config", &c, "-Sy", "--noconfirm", "--noprogressbar"])?;
            if !s.ok() { return Err(why(&s.error())); }
        }
        let s = run("pacman", &["--config", &c, "-U", "--noconfirm", "--noprogressbar", &pkg])?;
        if s.ok() { Ok(()) } else { Err(why(&if s.err.is_empty() { s.text() } else { s.error() })) }
    };
    let r = go(); let _ = gone(&d); r
}
fn add(b: &Browser) -> Res<()> {
    let at = |b: &Browser| format!("/usr/share/applications/{}", b.entry); let entry = at(b);
    if installed(b)?.is_none() && !Path::new(&entry).exists() { put_on(b)?; }
    // the first one goes to the Dock of everybody who has not arranged theirs, and opens links
    let dock = read(DOCK).unwrap_or_default(); let mut lines: Vec<&str> = dock.lines().collect();
    if !BROWSERS.iter().any(|b| lines.contains(&at(b).as_str())) { lines.push(&entry); put(DOCK, &(lines.join("\n") + "\n"), 0o644)?; }
    if let Some(t) = opens_links(&read(DEFAULTS).unwrap_or_default(), b.entry) { put(DEFAULTS, &t, 0o644)?; }
    // all of it is on the disk before the wish is forgotten
    // SAFETY: takes nothing and cannot fail
    unsafe { libc::sync() };
    Ok(gone(WANTED)?)
}
/// add, remove or wanted. Gives back the exit status.
pub fn browser(what: &str, key: &str) -> i32 {
    let said = |e: Trouble| { let _ = writeln!(io::stderr(), "{e}"); 1 };
    let wish; let key = if what == "wanted" {
        let Ok(w) = read(WANTED) else { return 0 }; wish = w;
        if known(wish.trim()).is_none() { let _ = gone(WANTED); return 0; }
        wish.trim()
    } else { key };
    let Some(b) = known(key) else { let _ = writeln!(io::stderr(), "no such browser"); return 2 };
    if what != "remove" { return add(b).map_or_else(said, |()| 0); }
    match run("pacman", &["-R", "--noconfirm", b.package]) {
        Ok(s) if s.ok() => { if let Ok(had) = read(DEFAULTS) { let _ = put(DEFAULTS, &without(&had, b.entry), 0o644); } 0 }
        Ok(s) => { let _ = writeln!(io::stderr(), "{}", s.error()); 1 }
        Err(e) => said(e),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn lists() {
        let s = "a".repeat(64);
        assert_eq!(signed_sum(&format!("x\nMD5Sum:\n b 1 main/binary-amd64/Packages\nSHA256:\n {s}  12 main/binary-amd64/Packages\n")), Some(s.as_str()));
        assert_eq!(signed_sum(&format!("x\n {s} 12 main/binary-amd64/Packages\n")), None);
        let e = |v: &str, f: &str| format!("Package: firefox\nArchitecture: amd64\nVersion: {v}\nFilename: {f}\nSize: 5\nSHA256: {s}\nDescription: a\n more: b\n\n");
        let l = e("162.0.2~build1", "pool/f_1.deb") + &e("1;x", "pool/f.deb") + &e("1-1", "pool/../f.deb") + &e("1-1", "/etc/f.deb") + &e("1-1", "pool/f.deb").replace("amd64", "arm64") + &e("1-1", "pool/f.deb").replace("firefox", "firefox-l10n");
        assert_eq!(offered(&l, "firefox"), [("162.0.2-1".into(), "pool/f_1.deb".into(), 5, s)]);
    }
    #[test]
    fn entries() {
        assert_eq!(chrome_entry("[D]\nExec=a\nMimeType=text/html;x-scheme-handler/ftp;x-scheme-handler/http;\n"), "[D]\nStartupWMClass=Google-chrome\nExec=a\nMimeType=text/html;x-scheme-handler/http;\n");
        assert!(!firefox_entry("[D]\nMimeType=x-scheme-handler/mailto;\nIcon=f\n").contains("mailto"));
        let one = opens_links("", "a.desktop").unwrap(); assert!(one.starts_with("[Default Applications]\nx-scheme-handler/http=a.desktop\n") && opens_links(&one, "b").is_none());
        assert_eq!(without(&(one + "image/png=a.desktop;\nimage/gif=b\n"), "a.desktop"), "[Default Applications]\nimage/gif=b\n");
        assert_eq!(unsigned("[options]\n  LocalFileSigLevel = Never\nA\n"), "[options]\nLocalFileSigLevel = Optional\nA\n");
    }

    // --- with the internet: cargo test -- --ignored. What is accepted as Chrome and Firefox: their makers' lists as they are, and nothing that was changed on the way
    fn ask(b: &Browser, had: Option<&str>, spoil: Option<(&str, &str, &str)>) -> &'static str {
        let got = |url: &str, to: &str, s: u32| { fetch(url, to, s)?; if let Some((file, a, b)) = spoil && url.ends_with(file) { let t = std::fs::read(to)?; let t = String::from_utf8(t).unwrap(); assert!(t.contains(a), "{a}"); std::fs::write(to, t.replace(a, b))?; } Ok(()) };
        match newest(b, had, "/var/tmp", &got) { Ok(Some(_)) => "new", Ok(None) => "nothing", Err(e) if e.kind == "source" => "refused", Err(e) => panic!("{e}") }
    }
    fn refuses(key: &str) {
        let b = known(key).unwrap(); let file = if key == "chrome" { "google-chrome-stable_" } else { "firefox_" }; let line = "main/binary-amd64/Packages\n";
        assert_eq!(ask(b, None, None), "new"); assert_eq!(ask(b, Some("1.0-1"), None), "new"); assert_eq!(ask(b, Some("999.0-1"), None), "nothing");
        assert_eq!(ask(&Browser { signer: "AAAA1BFD4F042F6DDDCCEC917721F63BD38B4796", ..b.clone() }, None, None), "refused");
        assert_eq!(ask(b, None, Some(("/Packages", file, "x_"))), "refused");
        assert_eq!(ask(b, None, Some(("/InRelease", line, "main/binary-amd64/Packager\n"))), "refused");
        let before = format!("SHA256:\n {} 1 {line}-----BEGIN PGP SIGNED", "0".repeat(64));
        assert_eq!(ask(b, None, Some(("/InRelease", "-----BEGIN PGP SIGNED", &before))), "new");
    }
    #[test] #[ignore] fn chrome_as_signed() { refuses("chrome") }
    #[test] #[ignore] fn firefox_as_signed() { refuses("firefox") }
    fn makes(key: &str) {
        let b = known(key).unwrap(); let t = Folder::new("/var/tmp").unwrap(); let p = newest(b, None, &t.at(""), &fetch).unwrap().unwrap();
        let (one, two, keep) = (t.at("one"), t.at("two"), t.at("deb")); std::fs::create_dir(&one).unwrap(); std::fs::create_dir(&two).unwrap();
        let f = make(&p, &one, &t.at("none"), &|u, to, s| { fetch(u, to, s)?; std::fs::copy(to, &keep)?; Ok(()) }).unwrap();
        let l = ok("bsdtar", &["-tvf", &f]).unwrap(); assert!(l.lines().count() > 20);
        assert!(l.lines().all(|l| { let w: Vec<&str> = l.split_whitespace().collect(); w[2..4] == ["0", "0"] || w[2..4] == ["root", "root"] }));
        if key == "chrome" { assert!(l.lines().any(|l| l.starts_with("-rwsr-xr-x") && l.ends_with("chrome-sandbox"))); assert!(!l.contains("cron")); }
        else { assert!(l.contains("usr/bin/firefox")); assert!(!ok("bsdtar", &["-xOf", &f, "usr/share/applications/firefox.desktop"]).unwrap().contains("mailto")); }
        assert_eq!(ok("pacman", &["-Qpi", &f]).unwrap().lines().next().unwrap().split_whitespace().last(), Some(b.package));
        let mut bad = p; bad.deb.as_mut().unwrap().sum = "0".repeat(64);
        assert_eq!(make(&bad, &two, &t.at("none"), &|_, to, _| { std::fs::copy(&keep, to)?; Ok(()) }).unwrap_err().kind, "source");
        println!("{} {l}", p_name(&f));
    }
    fn p_name(f: &str) -> &str { name(f) }
    #[test] #[ignore] fn chrome_as_a_package() { makes("chrome") }
    #[test] #[ignore] fn firefox_as_a_package() { makes("firefox") }
}
