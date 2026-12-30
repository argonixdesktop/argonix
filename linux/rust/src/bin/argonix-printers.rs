// argonix-printers - the printers of this computer and those nearby, for Settings and the print window
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::{Run, arguments, fail, is_root, say, tail};
use serde_json::{Value, json};
use std::collections::HashSet;
use std::net::{IpAddr, ToSocketAddrs};
use std::fs;

const USAGE: &str = "argonix-printers - the printers of this computer and those nearby
usage: argonix-printers list                 those that were added, as JSON
       argonix-printers ready                what can be printed on right now: those, and nearby ones that need no adding
       argonix-printers jobs                 what waits to be printed and what prints now, as JSON
       argonix-printers hold|release|cancel JOB   one of them, by its number
       argonix-printers nearby               those on the network and on USB that were not added, as JSON. Takes 3 seconds
   as root:
       argonix-printers add ADDRESS NAME     one that prints without a driver, as nearly all do since 2013: ipp://...
       argonix-printers older NAME           an older one on USB. Fetches the drivers first when they are not there
       argonix-printers remove|default|pause|resume|clear QUEUE   clear takes back everything that waits";
/// Drivers for what is older than printing without one
const DRIVERS: [&str; 5] = ["gutenprint", "foomatic-db-engine", "foomatic-db", "foomatic-db-ppds", "hplip"];

type Answer<T> = Result<T, String>;

fn run(program: &str, args: &[&str], seconds: u64) -> Answer<String> {
    let s = Run::new(program).env("LC_ALL", "C").args(args).seconds(seconds).done().map_err(|e| format!("{program}: {e}"))?;
    if s.ok() { Ok(s.text()) } else { Err(tail(&s.error(), 400).to_string()) }
}
/// What it says, also when it is not content: lpstat is not when there is no printer
fn hear(program: &str, args: &[&str], seconds: u64) -> String {
    Run::new(program).env("LC_ALL", "C").args(args).seconds(seconds).done().map(|s| s.text()).unwrap_or_default()
}

#[derive(Debug, PartialEq, Default)]
struct Queue { name: String, info: String, uri: String, state: &'static str, why: String, jobs: usize, usual: bool }

/// From lpstat -l -p, -v, -d and -o
fn queues(long: &str, devices: &str, usual: &str, jobs: &str) -> Vec<Queue> {
    let mut all: Vec<Queue> = vec![];
    for l in long.lines() {
        if let Some(rest) = l.strip_prefix("printer ") {
            let (name, state) = rest.split_once(' ').unwrap_or((rest, ""));
            let state = if state.starts_with("disabled") { "stopped" } else if state.starts_with("now printing") { "printing" } else { "ready" };
            all.push(Queue { name: name.into(), info: name.replace('_', " "), state, ..Queue::default() });
        } else if let Some(q) = all.last_mut() {
            let t = l.trim();
            if let Some(d) = t.strip_prefix("Description: ") { q.info = d.into(); }
            else if let Some(a) = t.strip_prefix("Alerts: ") { if a != "none" { q.why = a.into(); } }
        }
    }
    for q in &mut all {
        q.uri = devices.lines().find_map(|l| l.strip_prefix(&format!("device for {}: ", q.name))).unwrap_or("").into();
        q.usual = usual.trim().strip_prefix("system default destination: ") == Some(q.name.as_str());
        // a job is QUEUE-NUMBER
        q.jobs = jobs.lines().filter(|l| l.split(' ').next().and_then(|j| j.rsplit_once('-')).is_some_and(|(n, _)| n == q.name)).count();
    }
    all
}
/// Each of them takes up to a second, for it looks around in the network too: all at once
fn at_once<const N: usize>(asked: [&'static [&'static str]; N]) -> [String; N] {
    asked.map(|a| std::thread::spawn(move || hear("lpstat", a, 10))).map(|t| t.join().unwrap_or_default())
}
fn added() -> Vec<Queue> { let [long, devices, usual, jobs] = at_once([&["-l", "-p"], &["-v"], &["-d"], &["-o"]]); queues(&long, &devices, &usual, &jobs) }
fn as_json(q: &Queue) -> Value { json!({ "queue": q.name, "name": q.info, "address": q.uri, "state": q.state, "why": q.why, "jobs": q.jobs, "default": q.usual }) }

/// The computer in ipp://NAME:631/ipp/print
fn host(uri: &str) -> &str {
    let rest = uri.split_once("://").map_or("", |(_, r)| r); let rest = rest.split('/').next().unwrap_or("");
    if let Some(six) = rest.strip_prefix('[') { return six.split(']').next().unwrap_or(""); }
    rest.split(':').next().unwrap_or("")
}
fn addresses(host: &str) -> HashSet<IpAddr> { (host, 631).to_socket_addrs().map(|a| a.map(|s| s.ip()).collect()).unwrap_or_default() }

/// Each printer once, without encryption only where there is no other way: from lines ADDRESS, NAME, MODEL
fn found(said: &str) -> Vec<(String, String)> {
    let mut all: Vec<(String, String)> = vec![];
    for l in said.lines() {
        let mut f = l.split('\t'); let (Some(uri), Some(name)) = (f.next(), f.next()) else { continue };
        if good_uri(uri).is_err() || name.is_empty() { continue; }
        match all.iter_mut().find(|(_, n)| n == name) {
            Some(had) => if uri.starts_with("ipps:") && !had.0.starts_with("ipps:") { had.0 = uri.into(); },
            None => all.push((uri.into(), name.chars().filter(|c| !c.is_control()).take(80).collect())),
        }
    }
    all
}

/// Printers on USB that do not speak IPP, by what the kernel says of them
fn older() -> Vec<String> {
    let read = |p: std::path::PathBuf| fs::read_to_string(p).unwrap_or_default().trim().to_string();
    let mut speaks: Vec<(String, bool)> = vec![];
    for e in fs::read_dir("/sys/bus/usb/devices").into_iter().flatten().flatten() {
        let p = e.path(); let n = e.file_name().to_string_lossy().into_owned();
        let Some((device, _)) = n.split_once(':') else { continue };
        if read(p.join("bInterfaceClass")) != "07" { continue; }
        let ipp = read(p.join("bInterfaceProtocol")) == "04"; let d = std::path::Path::new("/sys/bus/usb/devices").join(device);
        let (maker, product) = (read(d.join("manufacturer")), read(d.join("product")));
        let name = if product.to_lowercase().starts_with(&maker.to_lowercase()) { product } else { format!("{maker} {product}") };
        match speaks.iter_mut().find(|(n, _)| *n == name) { Some(s) => s.1 |= ipp, None => speaks.push((name, ipp)) }
    }
    speaks.into_iter().filter(|(n, ipp)| !ipp && !n.trim().is_empty()).map(|(n, _)| n).collect()
}

fn nearby() -> Vec<Value> {
    let said = hear("ippfind", &["-T", "3", "_ipp._tcp", "_ipps._tcp", "-x", "printf", "%s\\t%s\\t%s\\n", "{service_uri}", "{service_name}", "{txt_ty}", ";"], 12);
    let have = added(); let names: HashSet<&str> = have.iter().map(|q| q.info.as_str()).collect();
    let hosts: HashSet<&str> = have.iter().map(|q| host(&q.uri)).collect(); let there: HashSet<IpAddr> = hosts.iter().filter(|h| !h.is_empty()).flat_map(|h| addresses(h)).collect();
    let mut all: Vec<Value> = found(&said).into_iter().filter(|(uri, name)| !names.contains(name.as_str()) && !hosts.contains(host(uri)) && addresses(host(uri)).is_disjoint(&there))
        .map(|(uri, name)| json!({ "name": name, "address": uri })).collect();
    all.extend(older().into_iter().filter(|n| !have.iter().any(|q| q.uri.starts_with("usb:") && q.info == *n)).map(|n| json!({ "name": n, "older": true })));
    all
}

fn ready() -> Vec<Value> {
    let [long, devices, usual, jobs, near] = at_once([&["-l", "-p"], &["-v"], &["-d"], &["-o"], &["-e"]]);
    let have = queues(&long, &devices, &usual, &jobs); let mut all: Vec<Value> = have.iter().map(as_json).collect();
    // lpstat -e names what the network has as well. One that was added is there under its own name
    let plain = |s: &str| s.to_lowercase().replace(|c: char| !c.is_ascii_alphanumeric(), "");
    if have.is_empty() { all.extend(near.lines().filter(|l| !l.is_empty()).map(|l| json!({ "queue": l, "name": l.replace('_', " "), "state": "ready", "jobs": 0, "default": false }))); }
    else { all.extend(near.lines().filter(|l| !l.is_empty() && !have.iter().any(|q| q.name == *l || plain(l).contains(&plain(&q.name)) || plain(&q.info) == plain(l))).map(|l| json!({ "queue": l, "name": l.replace('_', " "), "state": "ready", "jobs": 0, "default": false }))); }
    all
}

// --- jobs, asked of CUPS itself: lpstat does not know what they are called

const SOCKET: &str = "/run/cups/cups.sock";
const GET_JOBS: u16 = 0x0a; const CANCEL: u16 = 0x08; const HOLD: u16 = 0x0c; const RELEASE: u16 = 0x0d;

fn request(what: u16, user: &str, job: Option<i32>) -> Vec<u8> {
    fn put(m: &mut Vec<u8>, tag: u8, name: &str, value: &[u8]) { m.push(tag); m.extend((name.len() as u16).to_be_bytes()); m.extend(name.as_bytes()); m.extend((value.len() as u16).to_be_bytes()); m.extend(value); }
    let mut m = vec![2, 0]; m.extend(what.to_be_bytes()); m.extend([0, 0, 0, 1, 1]);
    put(&mut m, 0x47, "attributes-charset", b"utf-8"); put(&mut m, 0x48, "attributes-natural-language", b"en"); put(&mut m, 0x45, "printer-uri", b"ipp://localhost/");
    if let Some(n) = job { put(&mut m, 0x21, "job-id", &n.to_be_bytes()); }
    put(&mut m, 0x42, "requesting-user-name", user.as_bytes());
    if job.is_none() {
        for (i, a) in ["job-id", "job-name", "job-state", "job-state-reasons", "job-printer-uri", "job-originating-user-name", "job-k-octets", "job-impressions-completed", "time-at-creation"].iter().enumerate() {
            put(&mut m, 0x44, if i == 0 { "requested-attributes" } else { "" }, a.as_bytes());
        }
    }
    m.push(3); m
}
/// The body of an answer, whether it comes whole or in pieces
fn body(said: &[u8]) -> Answer<Vec<u8>> {
    let bad = || "The print service gave no answer that is understood.".to_string();
    let at = said.windows(4).position(|w| w == b"\r\n\r\n").ok_or_else(bad)?; let head = String::from_utf8_lossy(&said[..at]).to_lowercase(); let mut rest = &said[at + 4..];
    match head.split(' ').nth(1) { Some("200") => {} Some("401" | "403") => return Err(NOT_YOURS.into()), _ => return Err(bad()) }
    if !head.contains("transfer-encoding: chunked") { return Ok(rest.to_vec()); }
    let mut all = vec![];
    loop {
        let end = rest.windows(2).position(|w| w == b"\r\n").ok_or_else(bad)?;
        let n = usize::from_str_radix(std::str::from_utf8(&rest[..end]).unwrap_or("").split(';').next().unwrap_or("").trim(), 16).map_err(|_| bad())?;
        if n == 0 { return Ok(all); }
        all.extend(rest.get(end + 2..).and_then(|r| r.get(..n)).ok_or_else(bad)?); rest = rest.get(end + 2 + n + 2..).ok_or_else(bad)?;
    }
}
const NOT_YOURS: &str = "This document belongs to somebody else.";
fn cups(what: u16, job: Option<i32>) -> Answer<Vec<u8>> {
    use std::io::{Read, Write};
    let user = hear("id", &["-un"], 5).trim().to_string(); let m = request(what, &user, job); let no = |e: std::io::Error| format!("The print service does not answer: {e}");
    let mut s = std::os::unix::net::UnixStream::connect(SOCKET).map_err(no)?; let wait = Some(std::time::Duration::from_secs(10)); s.set_read_timeout(wait).map_err(no)?; s.set_write_timeout(wait).map_err(no)?;
    s.write_all(format!("POST / HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/ipp\r\nContent-Length: {}\r\nConnection: close\r\n\r\n", m.len()).as_bytes()).map_err(no)?; s.write_all(&m).map_err(no)?;
    let mut said = vec![]; s.take(16 << 20).read_to_end(&mut said).map_err(no)?; let b = body(&said)?;
    match b.get(2..4) {
        Some([0, _]) => Ok(b), Some([4, 1..=3]) => Err(NOT_YOURS.into()), Some([4, 6]) => Err("This document is not waiting any more.".into()),
        Some([4, 4]) => Err("It cannot be changed any more.".into()), Some([a, c]) => Err(format!("The print service refused, {a:02x}{c:02x}.")), _ => Err("The print service gave no answer that is understood.".into()),
    }
}
#[derive(Default)]
struct Job { id: i32, name: String, state: i32, why: Vec<String>, queue: String, user: String, size: i32, pages: i32, at: i32 }
/// Each group of attributes with the tag 2 is a job
fn read_jobs(b: &[u8]) -> Vec<Job> {
    fn piece<'a>(b: &'a [u8], i: &mut usize) -> Option<&'a [u8]> { let n = usize::from(u16::from_be_bytes(b.get(*i..*i + 2)?.try_into().ok()?)); let v = b.get(*i + 2..*i + 2 + n)?; *i += 2 + n; Some(v) }
    let mut all: Vec<Job> = vec![]; let mut i = 8; let mut name = String::new(); let mut inside = false;
    while let Some(&tag) = b.get(i) {
        i += 1;
        if tag < 0x10 { if tag == 3 { break; } inside = tag == 2; if inside { all.push(Job::default()); } continue; }
        let (Some(n), Some(v)) = (piece(b, &mut i), piece(b, &mut i)) else { break };
        if !n.is_empty() { name = String::from_utf8_lossy(n).into_owned(); }
        if !inside { continue; }
        let Some(j) = all.last_mut() else { continue }; let text = || String::from_utf8_lossy(v).chars().filter(|c| !c.is_control()).take(300).collect::<String>(); let number = || v.try_into().map_or(0, i32::from_be_bytes);
        // 0x10 to 0x1f say that there is no value: a name that is kept from others
        if tag < 0x20 { continue; }
        match name.as_str() {
            "job-id" => j.id = number(), "job-name" => j.name = text(), "job-state" => j.state = number(), "job-state-reasons" => j.why.push(text()), "job-printer-uri" => j.queue = text().rsplit('/').next().unwrap_or("").into(),
            "job-originating-user-name" => j.user = text(), "job-k-octets" => j.size = number(), "job-impressions-completed" => j.pages = number(), "time-at-creation" => j.at = number(), _ => {}
        }
    }
    all.retain(|j| j.id > 0); all.sort_by_key(|j| j.id); all
}
fn jobs() -> Answer<Value> {
    Ok(Value::Array(read_jobs(&cups(GET_JOBS, None)?).iter().map(|j| json!({ "job": j.id, "name": j.name, "queue": j.queue, "user": j.user, "size": i64::from(j.size) * 1024, "pages": j.pages, "at": j.at,
        "state": match j.state { 4 => "held", 5 => "printing", 6 => "stopped", _ => "waiting" }, "why": j.why.join(" ") })).collect()))
}

// --- as root

fn good_uri(u: &str) -> Answer<&str> {
    let h = host(u); let rest = u.split_once("://").map_or("", |(_, r)| r);
    if (u.starts_with("ipp://") || u.starts_with("ipps://")) && !h.is_empty() && !h.starts_with('-') && u.len() < 400
        && h.chars().all(|c| c.is_ascii_alphanumeric() || "-._:%".contains(c)) && rest.chars().all(|c| c.is_ascii_graphic() && !"@\"'\\<>`".contains(c)) { Ok(u) }
    else { Err("That is not the address of a printer.".into()) }
}
/// A queue's name has no spaces and nothing CUPS or a shell reads as something else
fn queue_name(name: &str) -> String {
    let mut n = String::new();
    for c in name.chars().map(|c| if c.is_ascii_alphanumeric() || c == '-' { c } else { '_' }) { if !(c == '_' && n.ends_with('_')) { n.push(c); } }
    let n: String = n.trim_matches(|c| c == '_' || c == '-').chars().take(60).collect();
    if n.is_empty() { "Printer".into() } else { n }
}
fn known(queue: &str) -> Answer<()> { if added().iter().any(|q| q.name == queue) { Ok(()) } else { Err("There is no such printer.".into()) } }

fn put(uri: &str, name: &str, model: &[&str]) -> Answer<()> {
    let have = added(); let base = queue_name(name); let mut queue = base.clone(); let mut n = 2;
    while have.iter().any(|q| q.name.eq_ignore_ascii_case(&queue)) { queue = format!("{base}-{n}"); n += 1; }
    let mut a = vec!["-p", &queue, "-v", uri, "-D", name, "-o", "printer-is-shared=false"]; a.extend(model); a.push("-E");
    if let Err(e) = run("lpadmin", &a, 25) { let _ = run("lpadmin", &["-x", &queue], 10); return Err(e); }
    if !have.iter().any(|q| q.usual) { run("lpadmin", &["-d", &queue], 10)?; }
    Ok(())
}
fn add(uri: &str, name: &str) -> Answer<()> {
    let uri = good_uri(uri)?; let name: String = name.chars().filter(|c| !c.is_control()).take(80).collect(); let _ = run("systemctl", &["start", "cups.socket"], 20);
    // some offer encryption and then do not manage it
    put(uri, &name, &["-m", "everywhere"]).or_else(|e| if uri.starts_with("ipps://") { put(&uri.replacen("ipps://", "ipp://", 1).replacen(":443/", ":631/", 1), &name, &["-m", "everywhere"]) } else { Err(e) })
}

/// The model for a device from lpinfo --device-id ... -m, which has the best ones first. What needs nothing else before the rest
fn best_model(said: &str) -> Option<&str> {
    let all: Vec<&str> = said.lines().filter_map(|l| l.split(' ').next()).filter(|m| !m.is_empty() && *m != "everywhere" && *m != "raw").collect();
    all.iter().find(|m| m.contains("gutenprint") || m.starts_with("drv:///hp")).or(all.first()).copied()
}
/// Address and device ID of the printers on USB, from lpinfo -l -v
fn on_usb(said: &str) -> Vec<(String, String, String)> {
    said.split("Device: ").skip(1).filter_map(|d| {
        let get = |k: &str| d.lines().find_map(|l| l.trim().strip_prefix(k).and_then(|r| r.trim().strip_prefix("= "))).unwrap_or("").to_string();
        let uri = d.lines().next()?.trim().strip_prefix("uri = ")?.to_string();
        uri.starts_with("usb://").then(|| (uri, get("make-and-model"), get("device-id")))
    }).collect()
}
fn add_older(name: &str) -> Answer<()> {
    let _ = run("systemctl", &["start", "cups.socket"], 20);
    if Run::new("pacman").args(["-Q"]).args(DRIVERS).seconds(20).done().is_ok_and(|s| !s.ok()) {
        let mut a = vec!["-S", "--noconfirm", "--needed"]; a.extend(DRIVERS); run("pacman", &a, 1800).map_err(|e| format!("The drivers could not be fetched. {e}"))?;
    }
    let devices = on_usb(&run("lpinfo", &["-l", "--include-schemes", "usb", "-v"], 60)?);
    let same = |a: &str| { let a = a.to_lowercase(); name.to_lowercase().split(' ').filter(|w| w.len() > 1).all(|w| a.contains(w)) };
    let (uri, model, id) = devices.iter().find(|d| same(&d.1)).or(if devices.len() == 1 { devices.first() } else { None }).ok_or("The printer does not answer. Is it switched on?")?;
    let models = if id.is_empty() { run("lpinfo", &["--make-and-model", model, "-m"], 120)? } else { run("lpinfo", &["--device-id", id, "-m"], 120)? };
    put(uri, name, &["-m", best_model(&models).ok_or("There is no driver for this printer.")?])
}

fn main() {
    let a = arguments(USAGE); let a: Vec<&str> = a.iter().map(String::as_str).collect();
    let r = match a[..] {
        ["list"] => { say(&Value::Array(added().iter().map(as_json).collect()).to_string()); Ok(()) }
        ["ready"] => { say(&Value::Array(ready()).to_string()); Ok(()) }
        ["nearby"] => { say(&Value::Array(nearby()).to_string()); Ok(()) }
        ["jobs"] => jobs().map(|j| say(&j.to_string())),
        [what @ ("hold" | "release" | "cancel"), job] => match job.parse() { Ok(n) if n > 0 => cups(match what { "hold" => HOLD, "release" => RELEASE, _ => CANCEL }, Some(n)).map(drop), _ => fail(USAGE, 2) },
        ["add", ..] | ["older", ..] | ["remove" | "default" | "pause" | "resume" | "clear", _] if !is_root() => Err("That needs an administrator.".into()),
        ["add", uri, name] => add(uri, name),
        ["older", name] => add_older(name),
        ["remove", q] => known(q).and_then(|()| run("lpadmin", &["-x", q], 20).map(drop)),
        ["default", q] => known(q).and_then(|()| run("lpadmin", &["-d", q], 20).map(drop)),
        ["pause", q] => known(q).and_then(|()| run("cupsdisable", &[q], 20).map(drop)),
        ["resume", q] => known(q).and_then(|()| run("cupsenable", &[q], 20)).and_then(|_| run("cupsaccept", &[q], 20).map(drop)),
        ["clear", q] => known(q).and_then(|()| run("cancel", &["-a", q], 20).map(drop)),
        _ => fail(USAGE, 2),
    };
    if let Err(e) = r { fail(&e, 1) }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn reads_what_lpstat_says() {
        let long = "printer Brother is idle.  enabled since Mon\n\tDescription: Example DCP\n\tAlerts: none\nprinter HP_2 disabled since Tue -\n\tpaused\n\tDescription: Office\n\tAlerts: media-empty-error\nprinter HP now printing HP-7.  enabled since\n";
        let q = queues(long, "device for Brother: ipp://a.local/ipp/print\ndevice for HP_2: usb://HP/x\n", "system default destination: HP_2\n", "HP_2-3 me 1024 Mon\nHP-7 me 1 Mon\nHP_2-4 me 1 Mon\n");
        assert_eq!(q.iter().map(|q| (q.name.as_str(), q.info.as_str(), q.state, q.jobs, q.usual)).collect::<Vec<_>>(),
            [("Brother", "Example DCP", "ready", 0, false), ("HP_2", "Office", "stopped", 2, true), ("HP", "HP", "printing", 1, false)]);
        assert_eq!((q[0].uri.as_str(), q[1].why.as_str()), ("ipp://a.local/ipp/print", "media-empty-error"));
        assert!(queues("", "", "no system default destination\n", "").is_empty());
    }
    #[test]
    fn reads_jobs() {
        let mut m = vec![2, 0, 0, 0, 0, 0, 0, 1]; let put = |m: &mut Vec<u8>, tag: u8, n: &str, v: &[u8]| { m.push(tag); m.extend((n.len() as u16).to_be_bytes()); m.extend(n.as_bytes()); m.extend((v.len() as u16).to_be_bytes()); m.extend(v); };
        m.push(1); put(&mut m, 0x47, "attributes-charset", b"utf-8");
        for (id, name, state) in [(9, "Letter ä", 4), (7, "", 5)] {
            m.push(2); put(&mut m, 0x21, "job-id", &i32::to_be_bytes(id)); if name.is_empty() { put(&mut m, 0x12, "job-name", b""); } else { put(&mut m, 0x42, "job-name", name.as_bytes()); }
            put(&mut m, 0x23, "job-state", &i32::to_be_bytes(state)); put(&mut m, 0x44, "job-state-reasons", b"a"); put(&mut m, 0x44, "", b"b"); put(&mut m, 0x45, "job-printer-uri", b"ipp://localhost/printers/HP");
        }
        m.push(3); let j = read_jobs(&m);
        assert_eq!(j.iter().map(|j| (j.id, j.name.as_str(), j.state, j.why.join(" "), j.queue.as_str())).collect::<Vec<_>>(), [(7, "", 5, "a b".to_string(), "HP"), (9, "Letter ä", 4, "a b".into(), "HP")]);
        // cut short anywhere it does not fall over
        for n in 0..m.len() { read_jobs(&m[..n]); }
        assert_eq!(body(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n2\r\nde\r\n0\r\n\r\n").unwrap(), b"abcde"); assert_eq!(body(b"HTTP/1.1 200 OK\r\n\r\nabc").unwrap(), b"abc");
        assert_eq!(body(b"HTTP/1.1 401 No\r\n\r\n").unwrap_err(), NOT_YOURS); assert!(body(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nff\r\nabc").is_err());
    }
    #[test]
    fn finds_each_once() {
        let f = found("ipp://B.local:631/ipp/print\tBrother\tx\nipps://B.local:443/ipp/print\tBrother\tx\nfile:///etc/passwd\tEvil\tx\nipp://-o/x\tEvil\tx\nipp://c.local/p\tCanon\t\n\n");
        assert_eq!(f, [("ipps://B.local:443/ipp/print".to_string(), "Brother".to_string()), ("ipp://c.local/p".into(), "Canon".into())]);
    }
    #[test]
    fn takes_only_printers() {
        for good in ["ipp://192.0.2.9/ipp/print", "ipps://x.local:443/ipp/print", "ipp://[fe80::1]/ipp/print"] { assert!(good_uri(good).is_ok(), "{good}"); }
        for bad in ["", "usb://x", "http://x/", "ipp:///x", "ipp://a b/", "ipp://me@host/", "ipp://x/'y", "ipp://x/\n"] { assert!(good_uri(bad).is_err(), "{bad}"); }
        assert_eq!((host("ipp://a.local:631/x"), host("ipp://[fe80::1]:631/x"), host("nothing")), ("a.local", "fe80::1", ""));
        assert_eq!((queue_name("Example Laser-L20").as_str(), queue_name("-x / é").as_str(), queue_name("é").as_str()), ("Example_Laser-L20", "x", "Printer"));
    }
    #[test]
    fn picks_a_driver() {
        assert_eq!(best_model("everywhere IPP\nfoo.ppd Foo\ngutenprint.5.3://x/expert Canon\n"), Some("gutenprint.5.3://x/expert"));
        assert_eq!((best_model("a.ppd A\nb.ppd B"), best_model("raw Raw\n")), (Some("a.ppd"), None));
        let d = on_usb("Device: uri = usb://Canon/iP2700?serial=1\n        class = direct\n        info = Canon iP2700\n        make-and-model = Canon iP2700 series\n        device-id = MFG:Canon;MDL:iP2700;\nDevice: uri = usb\n        class = direct\n");
        assert_eq!(d, [("usb://Canon/iP2700?serial=1".to_string(), "Canon iP2700 series".to_string(), "MFG:Canon;MDL:iP2700;".to_string())]);
    }
}
