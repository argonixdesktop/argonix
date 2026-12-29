// argonix-disk - the password and the recovery key of the encrypted disk
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::{Run, Said, arguments, fail, is_root, random, say, secret, tail};
use serde_json::{Value, json};
use std::collections::{BTreeMap, BTreeSet};
use std::io::BufRead;
use std::os::fd::AsRawFd;

const USAGE: &str = "argonix-disk - the password and the recovery key of the encrypted disk. Settings and the installer run it as root
usage: argonix-disk state           encrypted or open
       argonix-disk password        two lines come on standard input: the password or the recovery key, and the new password
       argonix-disk recovery        one line comes: the password. Says a new recovery key, the one before stops working
ARGONIX_DISK=DEVICE is the encrypted partition, without it the one the system is on";
const LETTERS: &[u8; 32] = b"ABCDEFGHJKLMNPQRSTUVWXYZ23456789"; // without those that look alike
const KIND: &str = "argonix-recovery";

/// Runs cryptsetup. KEY goes in by standard input, NEW by a file in memory: arguments can be read by everybody.
fn cryptsetup(args: &[&str], key: &[u8], new: Option<&[u8]>) -> Said {
    let file = new.map(|n| secret(n).unwrap_or_else(|e| fail(&format!("The disk could not be changed: {e}"), 1)));
    let mut r = Run::new("cryptsetup").env("LC_ALL", "C").args(args).input(key);
    if let Some(f) = &file { r = r.args([format!("/dev/fd/{}", f.as_raw_fd())]).pass(f); }
    r.done().unwrap_or_else(|e| fail(&format!("The disk could not be changed: {e}"), 1))
}
fn must(args: &[&str], key: &[u8], new: Option<&[u8]>) -> Said {
    let s = cryptsetup(args, key, new);
    if !s.ok() { fail(&format!("The disk could not be changed: {}", tail(&s.error(), 200)), 1); }
    s
}

fn device() -> Option<String> {
    if let Some(d) = std::env::var_os("ARGONIX_DISK").filter(|d| !d.is_empty()) {
        return Some(d.into_string().unwrap_or_else(|_| fail(USAGE, 2)));
    }
    let ask = |program: &str, args: &[&str]| Run::new(program).env("LC_ALL", "C").args(args).done()
        .unwrap_or_else(|e| fail(&format!("The disk could not be found: {program}: {e}"), 1)).text();
    let on = |place: &str| ask("findmnt", &["-nro", "SOURCE", place]).trim().split('[').next().unwrap_or("").to_string();
    let mut root = on("/");
    // started from a snapshot, / is a layer over it. The files of the people are on the same disk
    if !root.starts_with('/') { root = on("/home"); }
    ask("lsblk", &["-nsro", "PATH,FSTYPE", &root]).lines().filter_map(|l| l.split_once(' ')).find(|(_, kind)| *kind == "crypto_LUKS").map(|(path, _)| path.to_string())
}

/// What the header of the disk says about its keys.
struct Header { slots: BTreeSet<u32>, recovery: BTreeMap<String, Vec<u32>> }
fn header(json: &[u8]) -> Option<Header> {
    let v: Value = serde_json::from_slice(json).ok()?;
    let slots = v["keyslots"].as_object()?.keys().map(|k| k.parse().ok()).collect::<Option<_>>()?;
    let mut recovery = BTreeMap::new();
    for (id, t) in v["tokens"].as_object()? {
        if t["type"] != KIND { continue; }
        recovery.insert(id.clone(), t["keyslots"].as_array()?.iter().map(|s| s.as_str()?.parse().ok()).collect::<Option<_>>()?);
    }
    Some(Header { slots, recovery })
}
fn about(dev: &str) -> Header {
    header(&must(&["luksDump", "--dump-json-metadata", dev], b"", None).out).unwrap_or_else(|| fail("The disk could not be changed: its header is not understood", 1))
}

/// A recovery key as it was shown, from one typed in small letters, without its hyphens or with spaces.
fn tidy(key: &[u8]) -> Option<Vec<u8>> {
    let plain: Vec<u8> = key.iter().filter(|c| !b" -".contains(c)).map(u8::to_ascii_uppercase).collect();
    (plain.len() == 24 && plain.iter().all(|c| LETTERS.contains(c))).then(|| plain.chunks(4).collect::<Vec<_>>().join(&b'-'))
}
/// The key as it works and the slot it opens, nothing for a wrong one.
fn opens(dev: &str, key: &[u8]) -> Option<(Vec<u8>, u32)> {
    // an empty one is never right
    if key.is_empty() { return None; }
    [Some(key.to_vec()), tidy(key)].into_iter().flatten().find_map(|k| {
        let s = cryptsetup(&["open", "--test-passphrase", "-v", "--tries", "1", "--key-file=-", dev], &k, None);
        let said = s.text(); let slot = said.split_once("Key slot ")?.1.split_once(" unlocked")?.0.parse().ok()?;
        s.ok().then_some((k, slot))
    })
}
fn add(dev: &str, key: &[u8], new: &[u8], more: &[&str]) -> u32 {
    let before = about(dev).slots;
    must(&[&["luksAddKey", "--batch-mode", "--key-file=-"], more, &[dev]].concat(), key, Some(new));
    let after = about(dev).slots; let mut fresh = after.difference(&before);
    match (fresh.next(), fresh.next()) {
        (Some(&s), None) => s,
        // somebody else changes it at the same time. Nothing is taken away then
        _ => fail("The disk could not be changed: its keys changed meanwhile", 1),
    }
}
fn remove(dev: &str, slot: u32) { must(&["luksKillSlot", "--batch-mode", dev, &slot.to_string()], b"", None); }

fn password(dev: &str, old: &[u8], new: &[u8]) {
    if new.is_empty() { fail("Choose a password.", 1); }
    if new.len() > 500 { fail("That password is too long.", 1); }
    let Some((key, _)) = opens(dev, old) else { fail("That is neither the password nor the recovery key.", 3) };
    // the new one works before the old one goes, a power cut in between leaves both
    let fresh = add(dev, &key, new, &[]); let now = about(dev);
    for s in now.slots { if s != fresh && !now.recovery.values().flatten().any(|r| *r == s) { remove(dev, s); } }
}

fn recovery(dev: &str, key: &[u8]) {
    let Some((key, slot)) = opens(dev, key) else { fail("That password is not right.", 3) };
    let before = about(dev); let old: BTreeSet<u32> = before.recovery.values().flatten().copied().collect();
    if old.contains(&slot) && before.slots.is_subset(&old) { fail("Set a password first.", 1); }
    // 32 letters: five bits of each byte choose one, all equally often
    let bits: [u8; 24] = random().unwrap_or_else(|e| fail(&format!("There is no recovery key: {e}"), 1));
    let new = bits.map(|b| LETTERS[usize::from(b & 31)]).chunks(4).collect::<Vec<_>>().join(&b'-');
    // 120 random bits need no slow function to protect them, and a wrong password is told sooner
    let fresh = add(dev, &key, &new, &["--pbkdf", "pbkdf2", "--pbkdf-force-iterations", "1000"]);
    must(&["token", "import", dev], json!({ "type": KIND, "keyslots": [fresh.to_string()] }).to_string().as_bytes(), None);
    for token in before.recovery.keys() { must(&["token", "remove", "--token-id", token, dev], b"", None); }
    for s in old { if before.slots.contains(&s) { remove(dev, s); } }
    say(&String::from_utf8_lossy(&new));
}

fn main() {
    let args = arguments(USAGE);
    let verb = match &args[..] { [v] if ["state", "password", "recovery"].contains(&v.as_str()) => v.as_str(), _ => fail(USAGE, 2) };
    let dev = device();
    if verb == "state" { return say(if dev.is_some() { "encrypted" } else { "open" }); }
    if !is_root() { fail("Only an administrator can do that.", 1); }
    let Some(dev) = dev else { fail("This disk is not encrypted.", 1) };
    let mut lines = std::io::stdin().lock().split(b'\n').map(|l| l.unwrap_or_else(|e| fail(&format!("The password could not be read: {e}"), 1)));
    let mut line = || lines.next().unwrap_or_default();
    let first = line();
    if verb == "password" { password(&dev, &first, &line()) } else { recovery(&dev, &first) }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn recovery_keys_as_people_type_them() {
        let k = b"ABCD-EFGH-JKLM-NPQR-STUV-2345".to_vec();
        for t in ["abcd-efgh-jklm-npqr-stuv-2345", "ABCDEFGHJKLMNPQRSTUV2345", "abcd efgh jklm npqr stuv 2345"] { assert_eq!(tidy(t.as_bytes()), Some(k.clone())); }
        for t in ["", "ABCDEFGHJKLMNPQRSTUV234", "ABCDEFGHJKLMNPQRSTUV2340", "zweites ä"] { assert_eq!(tidy(t.as_bytes()), None); }
    }
    #[test]
    fn headers() {
        let h = header(br#"{"keyslots":{"0":{},"10":{}},"tokens":{"1":{"type":"argonix-recovery","keyslots":["10"]},"2":{"type":"other","keyslots":["0"]}}}"#).unwrap();
        assert_eq!((h.slots, h.recovery), ([0, 10].into(), [("1".to_string(), vec![10])].into()));
        assert!(header(b"{}").is_none() && header(b"").is_none());
    }
}
