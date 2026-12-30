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
       argonix-printers nearby               those on the network and on USB that were not added, as JSON. Takes 3 seconds
   as root:
       argonix-printers add ADDRESS NAME     one that prints without a driver, as nearly all do since 2013: ipp://...
       argonix-printers older NAME           an older one on USB. Fetches the drivers first when they are not there
       argonix-printers remove|default|resume|clear QUEUE   clear takes back everything that waits";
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
        ["add", ..] | ["older", ..] | ["remove" | "default" | "resume" | "clear", _] if !is_root() => Err("That needs an administrator.".into()),
        ["add", uri, name] => add(uri, name),
        ["older", name] => add_older(name),
        ["remove", q] => known(q).and_then(|()| run("lpadmin", &["-x", q], 20).map(drop)),
        ["default", q] => known(q).and_then(|()| run("lpadmin", &["-d", q], 20).map(drop)),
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
