// argonix-scan - the scanners nearby and what they see, for Settings. SANE does the work, nothing runs while nobody scans
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::{Run, arguments, fail, say, tail};
use serde_json::{Value, json};
use std::fs;
use std::io::Write;
use std::os::unix::fs::{DirBuilderExt, OpenOptionsExt};
use std::os::unix::process::CommandExt;
use std::path::{Path, PathBuf};

const USAGE: &str = "argonix-scan - the scanners nearby and what they see
usage: argonix-scan list                     those on the network and on USB, as JSON. Takes 3 seconds
       argonix-scan about ADDRESS...         what it can do, by the first of its addresses that answers, as JSON
       argonix-scan scan DIR ADDRESS SOURCE MODE DPI WIDTH HEIGHT one|all
                                             pages into DIR as page-001.jpg and on. - for what it does not let one choose
       argonix-scan preview PAGE DPI OUT     a small picture of a page
       argonix-scan turn PAGE                a quarter to the right
       argonix-scan save pdf|text|jpg DPI FOLDER NAME PAGE...   says what it wrote, never over something that is there";
/// Those of SANE's drivers that are no scanner on USB: they search the network for seconds, or take every camera for a scanner
const NOT_USB: [&str; 9] = ["net", "escl", "v4l", "airscan", "test", "gphoto2", "dell1600n_net", "qcam", "pint"];

type Answer<T> = Result<T, String>;

/// SANE's settings, for this one time only
struct Settings(PathBuf);
impl Settings {
    fn new() -> Answer<Settings> {
        let base = std::env::var_os("XDG_RUNTIME_DIR").map_or_else(std::env::temp_dir, PathBuf::from);
        let id: [u8; 8] = argonix::random().map_err(|e| e.to_string())?;
        let d = base.join(format!("argonix-scan-{:016x}", u64::from_ne_bytes(id)));
        fs::DirBuilder::new().mode(0o700).create(&d).map_err(|e| e.to_string())?; Ok(Settings(d))
    }
}
impl Drop for Settings { fn drop(&mut self) { let _ = fs::remove_dir_all(&self.0); } }

/// An address is one of the network, http://192.0.2.4:80/eSCL/ or wsd+http://..., or sane:NAME for a driver of SANE
fn network(address: &str) -> Option<(&str, &str)> {
    let (kind, url) = address.strip_prefix("wsd+").map_or(("eSCL", address), |u| ("WSD", u));
    let rest = url.strip_prefix("http://").or(url.strip_prefix("https://"))?;
    (!rest.is_empty() && url.len() < 400 && url.chars().all(|c| c.is_ascii_graphic() && !",\"'#\\<>`".contains(c))).then_some((kind, url))
}
/// Writes the settings to DIR and says the device's name in them, and where they are
fn settle(address: &str, dir: &Path) -> Answer<(String, String)> {
    let put = |n: &str, t: &str| fs::write(dir.join(n), t).map_err(|e| e.to_string());
    let here = dir.to_str().ok_or("That folder has a strange name.")?;
    if let Some((kind, url)) = network(address) {
        put("dll.conf", "airscan\n")?; put("airscan.conf", &format!("[devices]\n\"Scanner\" = {url}, {kind}\n[options]\ndiscovery = disable\n"))?;
        return Ok((format!("airscan:{}0:Scanner", if kind == "WSD" { "w" } else { "e" }), here.into()));
    }
    let name = address.strip_prefix("sane:").filter(|n| !n.is_empty() && n.len() < 300 && !n.chars().any(char::is_control)).ok_or("That is not a scanner.")?;
    let driver = name.split(':').next().unwrap_or(""); if !driver.chars().all(|c| c.is_ascii_alphanumeric() || c == '_') { return Err("That is not a scanner.".into()); }
    put("dll.conf", &format!("{driver}\n"))?; Ok((name.into(), format!("{here}:/etc/sane.d")))
}

fn plain(s: &str) -> String { s.to_lowercase().chars().filter(char::is_ascii_alphanumeric).collect() }

/// From airscan-discover: each once by its name, with its addresses, the best first
fn on_network(said: &str) -> Vec<(String, Vec<String>)> {
    let mut all: Vec<(String, Vec<String>)> = vec![];
    for l in said.lines() {
        let Some((name, rest)) = l.trim().rsplit_once(" = ") else { continue }; let Some((url, kind)) = rest.rsplit_once(", ") else { continue };
        let address = if kind == "WSD" { format!("wsd+{url}") } else { url.to_string() }; let name: String = name.trim_matches('"').chars().filter(|c| !c.is_control()).take(80).collect();
        if network(&address).is_none() || name.is_empty() { continue; }
        match all.iter_mut().find(|(n, _)| *n == name) { Some(had) => had.1.push(address), None => all.push((name, vec![address])) }
    }
    // encrypted where it can, numbers of the older kind, and the newer way of the two to scan
    for (_, a) in &mut all { a.sort_by_key(|a| (a.starts_with("wsd+"), a.contains('['), !a.contains("https://"))); }
    all
}
/// From scanimage -f: driver's name, maker, model
fn by_driver(said: &str) -> Vec<(String, String)> {
    said.lines().filter_map(|l| {
        let mut f = l.split('\t'); let (device, maker, model) = (f.next()?, f.next()?.trim(), f.next()?.trim());
        if !device.contains(':') || NOT_USB.contains(&device.split(':').next()?) { return None; }
        Some((if plain(model).starts_with(&plain(maker)) || maker == "Noname" { model.to_string() } else { format!("{maker} {model}") }, format!("sane:{device}")))
    }).collect()
}
/// Whether something is plugged in that SANE has a driver for: udev marks it. Asking all the drivers takes a while
fn usb_scanner() -> bool {
    fs::read_dir("/run/udev/data").into_iter().flatten().flatten().filter(|e| e.file_name().to_string_lossy().starts_with("c189:"))
        .any(|e| fs::read_to_string(e.path()).is_ok_and(|t| t.lines().any(|l| l == "E:libsane_matched=yes")))
}
fn older() -> Vec<(String, String)> {
    if !usb_scanner() { return vec![]; }
    let Ok(s) = Settings::new() else { return vec![] };
    let drivers: String = fs::read_to_string("/etc/sane.d/dll.conf").unwrap_or_default().lines().map(str::trim).filter(|l| !l.is_empty() && !l.starts_with('#') && !NOT_USB.contains(l)).map(|l| format!("{l}\n")).collect();
    if fs::write(s.0.join("dll.conf"), drivers).is_err() { return vec![]; }
    Run::new("scanimage").env("SANE_CONFIG_DIR", &format!("{}:/etc/sane.d", s.0.display())).args(["-f", "%d%t%v%t%m%n".replace("%t", "\t").as_str()]).seconds(40).done().map(|s| by_driver(&s.text())).unwrap_or_default()
}
fn list() -> Vec<Value> {
    let usb = std::thread::spawn(older);
    let near = Run::new("airscan-discover").seconds(15).done().map(|s| on_network(&s.text())).unwrap_or_default();
    let mut all: Vec<Value> = near.iter().map(|(n, a)| json!({ "name": n, "addresses": a, "usb": a.iter().any(|a| a.contains("//127.0.0.1") || a.contains("//localhost") || a.contains("//[::1]")) })).collect();
    all.extend(usb.join().unwrap_or_default().into_iter().filter(|(n, _)| !near.iter().any(|(o, _)| plain(o) == plain(n))).map(|(n, a)| json!({ "name": n, "addresses": [a], "usb": true })));
    all
}

/// What an option can be, from a line of scanimage -A such as "--mode Color|Gray [Color]"
fn choices<'a>(said: &'a str, option: &str) -> Vec<&'a str> {
    said.lines().find_map(|l| l.trim().strip_prefix(option)?.strip_prefix(' ')).filter(|l| !l.ends_with("[inactive]"))
        .map(|l| l.rsplit_once(" [").map_or(l, |(v, _)| v).split('|').map(str::trim).filter(|v| !v.is_empty()).collect()).unwrap_or_default()
}
/// The one of the choices that is meant by one of the words, the earlier word first
fn meant<'a>(all: &[&'a str], words: &[&str], not: &[&str]) -> Option<&'a str> {
    words.iter().find_map(|w| all.iter().find(|c| { let c = c.to_lowercase(); c.contains(w) && !not.iter().any(|n| c.contains(n)) })).copied()
}
/// 150, 300 and 600 or what comes closest: a list such as 75|300dpi or a range such as 50..1200dpi (in steps of 1)
fn resolutions(all: &[&str]) -> Vec<u32> {
    let number = |s: &str| s.trim().chars().take_while(|c| c.is_ascii_digit() || *c == '.').collect::<String>().parse::<f64>().ok().map(|n| n as u32).filter(|n| *n > 0);
    let mut r: Vec<u32> = if let [one] = all && let Some((low, high)) = one.split_once("..") {
        let (Some(low), Some(high)) = (number(low), number(high)) else { return vec![] }; [150, 300, 600].map(|n: u32| n.max(low).min(high.max(low))).into()
    } else {
        let have: Vec<u32> = all.iter().filter_map(|s| number(s)).collect(); [150u32, 300, 600].iter().filter_map(|n| have.iter().min_by_key(|h| (h.abs_diff(*n), u32::MAX - **h)).copied()).collect()
    };
    r.dedup(); r
}
fn described(said: &str, address: &str) -> Value {
    let (sources, modes) = (choices(said, "--source"), choices(said, "--mode"));
    let feeder = ["adf", "feeder", "document"]; let both = ["duplex", "both"];
    json!({ "address": address, "dpi": resolutions(&choices(said, "--resolution")),
        "glass": meant(&sources, &["flatbed", "platen", "glass", "normal"], &[]), "feeder": meant(&sources, &feeder, &["duplex", "both", "back"]), "both": meant(&sources, &both, &[]),
        "color": meant(&modes, &["color", "colour"], &[]), "gray": meant(&modes, &["gray", "grey"], &[]), "size": !choices(said, "-x").is_empty() && !choices(said, "-y").is_empty() })
}
fn about(addresses: &[&str]) -> Answer<Value> {
    let mut why = String::from("The scanner does not answer.");
    for a in addresses {
        let s = Settings::new()?; let (device, conf) = match settle(a, &s.0) { Ok(d) => d, Err(e) => { why = e; continue } };
        match Run::new("scanimage").env("SANE_CONFIG_DIR", &conf).args(["-d", &device, "-A"]).seconds(25).done() {
            Ok(r) if r.ok() && r.text().contains("--") => return Ok(described(&r.text(), a)),
            Ok(r) => why = tail(&r.error(), 300).into(), Err(e) => why = e.to_string(),
        }
    }
    Err(why)
}

/// scanimage takes the place of this program: whoever stops it stops the scanner
fn scan(a: &[&str]) -> Answer<()> {
    let [dir, address, source, mode, dpi, width, height, many] = a else { fail(USAGE, 2) };
    let number = |s: &str| s == "-" || s.parse::<f64>().is_ok_and(|n| n > 0.0 && n < 10000.0);
    if ![dpi, width, height].iter().all(|n| number(n)) || !["one", "all"].contains(many) { fail(USAGE, 2); }
    let dir = Path::new(dir); let conf = dir.join("sane"); fs::create_dir_all(&conf).map_err(|e| e.to_string())?; let (device, conf) = settle(address, &conf)?;
    let first = 1 + pages(dir)?.last().copied().unwrap_or(0); let into = dir.join("page-%03d.jpg"); let into = into.to_str().filter(|p| p.matches('%').count() == 1).ok_or("That folder has a strange name.")?;
    let mut c = Run::new("scanimage").env("SANE_CONFIG_DIR", &conf).args(["-d", &device, "--format=jpeg", &format!("--batch={into}"), &format!("--batch-start={first}")]);
    if *many == "one" { c = c.args(["--batch-count=1"]); }
    // the source comes first, what else there is depends on it
    for (o, v) in [("--source", source), ("--mode", mode), ("--resolution", dpi), ("-x", width), ("-y", height)] { if *v != "-" { c = c.args([o, v]); } }
    Err(c.command().exec().to_string())
}
fn pages(dir: &Path) -> Answer<Vec<u32>> {
    let mut n: Vec<u32> = fs::read_dir(dir).map_err(|e| e.to_string())?.flatten().filter_map(|e| e.file_name().to_str()?.strip_prefix("page-")?.strip_suffix(".jpg")?.parse().ok()).collect();
    n.sort_unstable(); Ok(n)
}

fn full(page: &str) -> Answer<&str> { if page.starts_with('/') && page.ends_with(".jpg") { Ok(page) } else { Err("That is not a page.".into()) } }
fn tool(program: &str, args: &[&str]) -> Answer<()> {
    let s = Run::new(program).args(args).seconds(60).done().map_err(|e| format!("{program}: {e}"))?;
    if s.ok() { Ok(()) } else { Err(tail(&s.error(), 300).into()) }
}
/// About 75 dots an inch. djpeg makes it small as it reads, a page of 600 would take 100 MB
fn preview(page: &str, dpi: u32, out: &str) -> Answer<()> {
    let (page, out) = (full(page)?, full(out)?); let wide = format!("{out}.ppm");
    let r = tool("djpeg", &["-scale", &format!("{}/8", (600 / dpi.max(1)).clamp(1, 8)), "-outfile", &wide, page]).and_then(|()| tool("cjpeg", &["-quality", "85", "-outfile", out, &wide]));
    let _ = fs::remove_file(wide); r
}
fn turn(page: &str) -> Answer<()> {
    let new = format!("{}.turned", full(page)?);
    tool("jpegtran", &["-rotate", "90", "-copy", "all", "-outfile", &new, page]).and_then(|()| fs::rename(&new, page).map_err(|e| e.to_string())).inspect_err(|_| { let _ = fs::remove_file(&new); })
}

/// Width, height and colors of a JPEG
fn measures(j: &[u8]) -> Option<(u32, u32, u8)> {
    if !j.starts_with(&[0xff, 0xd8]) { return None; }
    let mut i = 2;
    loop {
        while *j.get(i)? == 0xff && *j.get(i + 1)? == 0xff { i += 1; }
        if *j.get(i)? != 0xff { return None; }
        let (kind, n) = (*j.get(i + 1)?, usize::from(u16::from_be_bytes([*j.get(i + 2)?, *j.get(i + 3)?])));
        if (0xc0..=0xcf).contains(&kind) && ![0xc4, 0xc8, 0xcc].contains(&kind) {
            let two = |k: usize| Some(u32::from(u16::from_be_bytes([*j.get(i + k)?, *j.get(i + k + 1)?])));
            return Some((two(7)?, two(5)?, *j.get(i + 9)?)).filter(|m| m.0 > 0 && m.1 > 0);
        }
        if n < 2 { return None; }
        i += 2 + n;
    }
}
/// The pages as they are, one after the other
fn pdf(pages: &[String], read: &[Vec<Word>], dpi: u32, out: &mut impl Write) -> Answer<()> {
    let bad = |e: std::io::Error| e.to_string();
    let mut at = 0; let mut places = vec![]; let mut put = |b: &[u8], object: bool| { if object { places.push(at); } at += b.len(); out.write_all(b) };
    put(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n", false).map_err(bad)?; put(b"1 0 obj\n<</Type/Catalog/Pages 2 0 R>>\nendobj\n", true).map_err(bad)?;
    let kids: Vec<String> = (0..pages.len()).map(|i| format!("{} 0 R", 3 + i * 3)).collect();
    put(format!("2 0 obj\n<</Type/Pages/Count {}/Kids[{}]>>\nendobj\n", pages.len(), kids.join(" ")).as_bytes(), true).map_err(bad)?;
    for (i, p) in pages.iter().enumerate() {
        let n = 3 + i * 3; let j = fs::read(p).map_err(bad)?; let (w, h, colors) = measures(&j).ok_or("A page is damaged.")?;
        let point = |v: u32| f64::from(v) * 72.0 / f64::from(dpi.max(1)); let (pw, ph) = (point(w), point(h)); let space = match colors { 1 => "Gray", 3 => "RGB", _ => return Err("A page is damaged.".into()) };
        put(format!("{n} 0 obj\n<</Type/Page/Parent 2 0 R/MediaBox[0 0 {pw:.2} {ph:.2}]/Resources<</XObject<</P {} 0 R>>/Font<</F<</Type/Font/Subtype/Type1/BaseFont/Courier/Encoding/WinAnsiEncoding>>>>>>/Contents {} 0 R>>\nendobj\n", n + 2, n + 1).as_bytes(), true).map_err(bad)?;
        let mut draw = format!("q {pw:.2} 0 0 {ph:.2} 0 0 cm /P Do Q").into_bytes(); if let Some(w) = read.get(i).filter(|w| !w.is_empty()) { draw.extend(unseen(w, dpi, h)); }
        put(&[format!("{} 0 obj\n<</Length {}>>\nstream\n", n + 1, draw.len()).as_bytes(), &draw, b"\nendstream\nendobj\n"].concat(), true).map_err(bad)?;
        put(format!("{} 0 obj\n<</Type/XObject/Subtype/Image/Width {w}/Height {h}/ColorSpace/Device{space}/BitsPerComponent 8/Filter/DCTDecode/Length {}>>\nstream\n", n + 2, j.len()).as_bytes(), true).map_err(bad)?;
        put(&j, false).map_err(bad)?; put(b"\nendstream\nendobj\n", false).map_err(bad)?;
    }
    let mut end = format!("xref\n0 {}\n0000000000 65535 f \n", places.len() + 1); for p in &places { end += &format!("{p:010} 00000 n \n"); }
    end += &format!("trailer\n<</Size {}/Root 1 0 R>>\nstartxref\n{at}\n%%EOF\n", places.len() + 1); out.write_all(end.as_bytes()).map_err(bad)
}
/// A word that was read, in dots from the top left. The line it stands in says how high and how low
#[derive(Debug, PartialEq)]
struct Word { text: Vec<u8>, left: f64, width: f64, bottom: f64, high: f64 }

/// The letters as the fonts every PDF reader has know them: Windows' Latin alphabet. Others are left out
fn latin(word: &str) -> Vec<u8> {
    const MORE: [(char, u8); 17] = [('€', 128), ('‚', 130), ('„', 132), ('…', 133), ('Š', 138), ('Œ', 140), ('Ž', 142), ('‘', 145), ('’', 146), ('“', 147), ('”', 148), ('•', 149), ('–', 150), ('—', 151), ('š', 154), ('œ', 156), ('ž', 158)];
    let mut b = vec![];
    for c in word.chars() {
        match c { ' '..='~' | '\u{a1}'..='\u{ff}' => b.push(c as u32 as u8), 'ﬁ' => b.extend(b"fi"), 'ﬂ' => b.extend(b"fl"), _ => b.extend(MORE.iter().find(|m| m.0 == c).map(|m| m.1)) }
    }
    b
}
/// From tesseract's table. SCALE when it was given a smaller picture
fn words(table: &str, scale: f64) -> Vec<Word> {
    let mut all = vec![]; let mut line = (0.0, 0.0);
    for l in table.lines().skip(1) {
        let f: Vec<&str> = l.split('\t').collect(); if f.len() < 12 { continue; }
        let n = |i: usize| f[i].parse::<f64>().unwrap_or(0.0) * scale;
        if f[0] == "4" { line = (n(7) + n(9), n(9)); }
        // what it is not at all sure of is a stain or a part of a picture
        if f[0] != "5" || f[10].parse::<f64>().unwrap_or(-1.0) < 25.0 || n(8) <= 0.0 { continue; }
        let text = latin(f[11].trim()); if !text.is_empty() { all.push(Word { text, left: n(6), width: n(8), bottom: line.0, high: line.1 }); }
    }
    all
}
/// The words over the picture that nobody sees, for searching and copying. Courier is as wide for every letter, so each word is stretched to its place
fn unseen(words: &[Word], dpi: u32, high: u32) -> Vec<u8> {
    let point = |v: f64| v * 72.0 / f64::from(dpi.max(1)); let mut t = b"\nBT 3 Tr".to_vec();
    for w in words {
        let size = point(w.high).max(1.0); let wide = point(w.width) / (w.text.len() as f64 * 0.6 * size) * 100.0;
        t.extend(format!("\n/F {size:.2} Tf {wide:.1} Tz 1 0 0 1 {:.2} {:.2} Tm (", point(w.left), point(f64::from(high) - w.bottom + w.high * 0.2)).as_bytes());
        for &c in &w.text { if b"()\\".contains(&c) { t.push(b'\\'); } t.push(c); }
        t.extend(b" ) Tj");
    }
    t.extend(b"\nET"); t
}
/// The languages to read: that of the person when it is there, and English
fn languages() -> String {
    const NAMES: [(&str, &str); 14] = [("de", "deu"), ("fr", "fra"), ("es", "spa"), ("it", "ita"), ("nl", "nld"), ("pt", "por"), ("sv", "swe"), ("da", "dan"), ("nb", "nor"), ("fi", "fin"), ("is", "isl"), ("ca", "cat"), ("ga", "gle"), ("en", "eng")];
    let mine = ["LC_ALL", "LC_MESSAGES", "LANG"].iter().find_map(|v| std::env::var(v).ok().filter(|s| !s.is_empty())).unwrap_or_default();
    let there = Run::new("tesseract").args(["--list-langs"]).done().map(|s| s.text() + &s.error()).unwrap_or_default();
    let mut l: Vec<&str> = NAMES.iter().filter(|(short, _)| mine.starts_with(short)).map(|n| n.1).filter(|n| there.lines().any(|t| t.trim() == *n)).collect();
    if !l.contains(&"eng") { l.push("eng"); }
    l.join("+")
}
fn read_page(page: &str, dpi: u32, languages: &str) -> Answer<Vec<Word>> {
    // more than 300 dots only take longer
    let half = dpi >= 500; let mut small = None;
    if half { let s = Run::new("djpeg").args(["-grayscale", "-scale", "1/2", page]).seconds(60).done().map_err(|e| e.to_string())?; if !s.ok() { return Err("A page is damaged.".into()); } small = Some(s.out); }
    let (from, dots, scale) = if half { ("stdin", dpi / 2, 2.0) } else { (page, dpi, 1.0) };
    // one processor for each page, that is faster than four for one after another
    let s = Run::new("tesseract").env("OMP_THREAD_LIMIT", "1").args([from, "stdout", "-l", languages, "--dpi", &dots.to_string(), "-c", "tessedit_create_tsv=1"]).input(small.as_deref().unwrap_or(b"")).seconds(600).done()
        .map_err(|e| format!("The text cannot be read, tesseract: {e}"))?;
    if s.ok() { Ok(words(&s.text(), scale)) } else { Err(format!("The text could not be read: {}", tail(&s.error(), 300))) }
}
/// Several pages at once, as many as there are processors and memory for
fn read_all(pages: &[String], dpi: u32) -> Answer<Vec<Vec<Word>>> {
    let room = fs::read_to_string("/proc/meminfo").unwrap_or_default().lines().find_map(|l| l.strip_prefix("MemAvailable:")?.trim().split(' ').next()?.parse::<usize>().ok()).unwrap_or(0) / 500_000;
    let many = std::thread::available_parallelism().map_or(1, |n| n.get()).min(room).min(pages.len()).clamp(1, 16); let l = languages(); let next = std::sync::atomic::AtomicUsize::new(0);
    let done: std::sync::Mutex<Vec<Option<Answer<Vec<Word>>>>> = std::sync::Mutex::new(pages.iter().map(|_| None).collect());
    std::thread::scope(|s| for _ in 0..many { s.spawn(|| loop {
        let i = next.fetch_add(1, std::sync::atomic::Ordering::Relaxed); let Some(p) = pages.get(i) else { break }; let r = read_page(p, dpi, &l);
        if let Ok(mut d) = done.lock() { d[i] = Some(r); }
    }); });
    done.into_inner().map_err(|e| e.to_string())?.into_iter().map(|r| r.unwrap_or_else(|| Err("The text could not be read.".into()))).collect()
}
/// A name nobody has yet: Scan, Scan 2, Scan 3
fn fresh(folder: &Path, name: &str, end: &str) -> Answer<(PathBuf, fs::File)> {
    for n in 1..1000 {
        let p = folder.join(if n == 1 { format!("{name}.{end}") } else { format!("{name} {n}.{end}") });
        match fs::OpenOptions::new().write(true).create_new(true).mode(0o600).open(&p) {
            Ok(f) => return Ok((p, f)), Err(e) if e.kind() == std::io::ErrorKind::AlreadyExists => {} Err(e) => return Err(e.to_string()),
        }
    }
    Err("There are too many of that name.".into())
}
fn save(kind: &str, dpi: u32, folder: &str, name: &str, pages: &[&str]) -> Answer<Vec<PathBuf>> {
    let name: String = name.chars().map(|c| if c == '/' || c.is_control() { '-' } else { c }).collect(); let name = name.trim().trim_start_matches('.'); let name = if name.is_empty() { "Scan" } else { name };
    let pages: Vec<String> = pages.iter().map(|p| full(p).map(String::from)).collect::<Answer<_>>()?; let folder = Path::new(folder); let mut wrote = vec![];
    let r = (|| -> Answer<()> {
        let end = |f: fs::File| f.sync_all().map_err(|e| e.to_string());
        if kind != "jpg" { let read = if kind == "text" { read_all(&pages, dpi)? } else { vec![] }; let (p, f) = fresh(folder, name, "pdf")?; wrote.push(p); let mut b = std::io::BufWriter::new(f); pdf(&pages, &read, dpi, &mut b)?; return end(b.into_inner().map_err(|e| e.to_string())?); }
        for from in &pages { let (p, mut f) = fresh(folder, name, "jpg")?; wrote.push(p); std::io::copy(&mut fs::File::open(from).map_err(|e| e.to_string())?, &mut f).map_err(|e| e.to_string())?; end(f)?; }
        Ok(())
    })();
    // half a document looks like a whole one
    if let Err(e) = r { for p in &wrote { let _ = fs::remove_file(p); } return Err(e); }
    Ok(wrote)
}

fn main() {
    let a = arguments(USAGE); let a: Vec<&str> = a.iter().map(String::as_str).collect(); let dots = |s: &str| s.parse::<u32>().ok().filter(|n| (1..10000).contains(n)).unwrap_or_else(|| fail(USAGE, 2));
    let r = match &a[..] {
        ["list"] => { say(&Value::Array(list()).to_string()); Ok(()) }
        ["about", addresses @ ..] if !addresses.is_empty() => about(addresses).map(|v| say(&v.to_string())),
        ["scan", rest @ ..] => scan(rest),
        ["preview", page, dpi, out] => preview(page, dots(dpi), out),
        ["turn", page] => turn(page),
        ["save", kind @ ("pdf" | "text" | "jpg"), dpi, folder, name, pages @ ..] if !pages.is_empty() => save(kind, dots(dpi), folder, name, pages).map(|w| say(&json!(w).to_string())),
        _ => fail(USAGE, 2),
    };
    if let Err(e) = r { fail(&e, 1) }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn finds_each_once() {
        let f = on_network("[devices]\n  Example DCP = http://192.0.2.9:80/eSCL/, eSCL\n  Example DCP = https://192.0.2.9:443/eSCL/, eSCL\n  Example DCP = http://192.0.2.9:80/WebServices/ScannerService, WSD\n  Example DCP = https://[fe80::1%252]:443/eSCL/, eSCL\n  Evil = file:///etc/passwd, eSCL\n");
        assert_eq!(f, [("Example DCP".to_string(), ["https://192.0.2.9:443/eSCL/", "http://192.0.2.9:80/eSCL/", "https://[fe80::1%252]:443/eSCL/", "wsd+http://192.0.2.9:80/WebServices/ScannerService"].map(String::from).to_vec())]);
        let d = by_driver("v4l:/dev/video0\tNoname\tCam\nepson2:libusb:001:004\tEpson\tPerfection V300\n<html>\nplustek:libusb:001:005\tCanon\tCanon LiDE 25\n");
        assert_eq!(d, [("Epson Perfection V300".to_string(), "sane:epson2:libusb:001:004".to_string()), ("Canon LiDE 25".into(), "sane:plustek:libusb:001:005".into())]);
    }
    #[test]
    fn takes_only_scanners() {
        for bad in ["", "ftp://x/", "http://", "http://a, eSCL\n[x]", "http://a\"b", "sane:", "sane:../x:1", "sane:a\nb:1"] { let s = Settings::new().unwrap(); assert!(settle(bad, &s.0).is_err(), "{bad}"); }
        let s = Settings::new().unwrap(); assert_eq!(settle("wsd+http://192.0.2.9/x", &s.0).unwrap().0, "airscan:w0:Scanner"); assert_eq!(settle("sane:epson2:libusb:001:004", &s.0).unwrap().0, "epson2:libusb:001:004");
    }
    #[test]
    fn knows_what_it_can() {
        let new = "    --resolution 100|200|300|600dpi [300]\n    --mode Color|Gray [Color]\n    --source Flatbed|ADF [Flatbed]\n    -x 0..215.9mm [215.9]\n    -y 0..296.926mm [296.926]\n";
        assert_eq!(described(new, "a").to_string(), r#"{"address":"a","dpi":[200,300,600],"glass":"Flatbed","feeder":"ADF","both":null,"color":"Color","gray":"Gray","size":true}"#);
        let old = "    --mode Lineart|Halftone|24bit Color [Lineart]\n    --resolution 50..400dpi (in steps of 1) [50]\n    --source Automatic Document Feeder|ADF Duplex [inactive]\n";
        assert_eq!(described(old, "a").to_string(), r#"{"address":"a","dpi":[150,300,400],"glass":null,"feeder":null,"both":null,"color":"24bit Color","gray":null,"size":false}"#);
        assert_eq!(meant(&["ADF Duplex", "ADF Front"], &["adf"], &["duplex"]), Some("ADF Front")); assert_eq!(resolutions(&["300dpi"]), [300]);
    }
    #[test]
    fn reads_words() {
        let w = words("level\tx\n4\t1\t1\t1\t1\t0\t10\t20\t300\t40\t-1\t\n5\t1\t1\t1\t1\t1\t10\t25\t100\t30\t96.5\tÄ(b\n5\t1\t1\t1\t1\t2\t10\t25\t100\t30\t3.1\tstain\n5\t1\t1\t1\t1\t3\t10\t25\t100\t30\t90\t \n", 2.0);
        assert_eq!(w, [Word { text: b"\xc4(b".to_vec(), left: 20.0, width: 200.0, bottom: 120.0, high: 80.0 }]);
        let t = unseen(&w, 72, 1000); assert!(t.windows(6).any(|x| x == b"\xc4\\(b )") && String::from_utf8_lossy(&t).contains("/F 80.00 Tf 138.9 Tz 1 0 0 1 20.00 896.00 Tm"));
        assert_eq!(latin("“ﬁx” 5€ да"), b"\x93fix\x94 5\x80 ");
    }
    #[test]
    fn saves_a_document() {
        let s = Settings::new().unwrap(); let page = |n: &str, c: u8| { let p = s.0.join(n); fs::write(&p, [&[0xff, 0xd8, 0xff, 0xe0, 0, 4, 0, 0, 0xff, 0xc0, 0, 11, 8, 0, 200, 0, 100, c][..], &[0; 9]].concat()).unwrap(); p.to_str().unwrap().to_string() };
        let (a, b) = (page("a.jpg", 1), page("b.jpg", 3)); let d = s.0.to_str().unwrap();
        let w = save("pdf", 100, d, "../x/y", &[&a, &b]).unwrap(); assert_eq!(w, [s.0.join("-x-y.pdf")]);
        let t = fs::read(&w[0]).unwrap(); let text = String::from_utf8_lossy(&t); assert!(text.contains("/Count 2/Kids[3 0 R 6 0 R]") && text.contains("MediaBox[0 0 72.00 144.00]") && text.contains("DeviceGray") && text.contains("DeviceRGB"));
        // every object is where the table says
        let table = text.rfind("xref\n0 ").unwrap(); let _ = table; let start: usize = text.lines().rev().nth(1).unwrap().parse().unwrap(); let rows = String::from_utf8_lossy(&t[start..]).into_owned();
        for (i, r) in rows.lines().skip(3).take(8).enumerate() { let at: usize = r[..10].parse().unwrap(); assert!(t[at..].starts_with(format!("{} 0 obj", i + 1).as_bytes()), "{r}"); }
        assert_eq!(save("jpg", 100, d, "Scan", &[&a, &b]).unwrap(), [s.0.join("Scan.jpg"), s.0.join("Scan 2.jpg")]);
        fs::write(&a, b"nothing").unwrap(); assert!(save("pdf", 100, d, "Bad", &[&a]).is_err()); assert!(!s.0.join("Bad.pdf").exists());
    }
}
