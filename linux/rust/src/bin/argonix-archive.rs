// argonix-archive - takes archives apart and makes ZIPs, for Finder
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// libarchive's bsdtar does the work: it follows no links and never leaves the folder. The path of each thing that was made is written, ended by
// a zero, once all of it is there. What could not be finished leaves nothing behind.
use argonix::{Run, fail};
use std::collections::HashSet;
use std::ffi::{CString, OsStr, OsString};
use std::fs::{self, DirBuilder, File};
use std::io::{self, ErrorKind, Read, Seek, SeekFrom, Write};
use std::os::unix::ffi::{OsStrExt, OsStringExt};
use std::os::unix::fs::DirBuilderExt;
use std::path::{Path, PathBuf};

const USAGE: &str = "argonix-archive - takes archives apart and makes ZIPs, for Finder
usage: argonix-archive extract FILE...    each into a new folder beside it
       argonix-archive zip FILE...        all into one new ZIP beside the first";

/// Whether it is what its name says. libarchive would open anything it knows, lists that name other files among it.
fn is_archive(p: &Path) -> io::Result<bool> {
    let mut f = File::open(p)?; let size = f.metadata()?.len(); let mut head = vec![]; Read::by_ref(&mut f).take(512).read_to_end(&mut head)?;
    if p.extension().is_some_and(|e| e.eq_ignore_ascii_case("zip")) {
        // the list of files every ZIP ends with, a note may follow it
        let mut end = vec![]; f.seek(SeekFrom::Start(size.saturating_sub(65_557)))?; f.take(65_557).read_to_end(&mut end)?;
        return Ok(end.len() >= 22 && end[..end.len() - 18].windows(4).any(|w| w == b"PK\x05\x06"));
    }
    let packed: [&[u8]; 6] = [b"\x1f\x8b", b"BZh", b"\xfd7zXZ\0", b"\x28\xb5\x2f\xfd", b"7z\xbc\xaf\x27\x1c", b"Rar!\x1a\x07"];
    Ok(packed.iter().any(|m| head.starts_with(m)) || head.get(257..262) == Some(b"ustar"))
}

/// The name without what says that it is an archive.
fn stem(p: &Path) -> OsString {
    let s = p.file_stem().unwrap_or("Archive".as_ref()); let t = Path::new(s);
    if t.extension().is_some_and(|e| e.eq_ignore_ascii_case("tar")) { t.file_stem().unwrap_or(s).into() } else { s.into() }
}
/// "name", then "name 2" and on.
fn numbered(name: &OsStr, n: u32, end: &str) -> OsString { let mut o = name.to_os_string(); if n > 1 { o.push(format!(" {n}")); } o.push(end); o }

fn extract(p: &Path) -> Result<PathBuf, String> {
    let words = |e: io::Error| format!("{}: {e}", p.display());
    if !is_archive(p).map_err(words)? { return Err(format!("{} is no archive.", p.display())); }
    let name = stem(p); let mut n = 1;
    let to = loop {
        let d = p.with_file_name(numbered(&name, n, ""));
        match DirBuilder::new().mode(0o700).create(&d) { Ok(()) => break d, Err(e) if e.kind() == ErrorKind::AlreadyExists => n += 1, Err(e) => return Err(words(e)) }
    };
    let mut c = Run::new("bsdtar").command();
    c.arg("-xkf").arg(p).args(["--no-same-owner", "--no-same-permissions", "--no-acls", "--no-xattrs", "--no-fflags"]).current_dir(&to);
    match Run::from(c).done() { Ok(s) if s.ok() => Ok(to), r => { let _ = fs::remove_dir_all(&to); Err(r.map_or_else(words, |s| s.error())) } }
}

/// Gives a file its name unless something has it already.
fn name_it(from: &Path, to: &Path) -> io::Result<()> {
    let c = |p: &Path| CString::new(p.as_os_str().as_bytes()).map_err(io::Error::other); let (a, b) = (c(from)?, c(to)?);
    // SAFETY: both are texts that end with a zero and live until it is back
    if unsafe { libc::renameat2(libc::AT_FDCWD, a.as_ptr(), libc::AT_FDCWD, b.as_ptr(), libc::RENAME_NOREPLACE) } == 0 { return Ok(()); }
    let e = io::Error::last_os_error();
    // some kinds of disks and servers cannot do both at once
    if !matches!(e.raw_os_error(), Some(libc::EINVAL | libc::ENOSYS | libc::EOPNOTSUPP)) { return Err(e); }
    if to.symlink_metadata().is_ok() { return Err(ErrorKind::AlreadyExists.into()); }
    fs::rename(from, to)
}

fn zip(all: &[PathBuf]) -> Result<PathBuf, String> {
    let parts = |p: &Path| p.parent().zip(p.file_name()).map(|(a, b)| (a.to_path_buf(), b.to_os_string())); let first = parts(&all[0]).ok_or("There is nothing to compress.")?;
    let part = first.0.join(format!(".argonix-{}.zip.part", std::process::id())); let mut names = HashSet::new();
    let mut c = Run::new("bsdtar").command();
    // each is named with ./ before it, else @x or -x would mean something else, and that is taken off again. Links keep where they lead
    c.args(["--format", "zip", "--no-acls", "--no-xattrs", "--no-fflags", "-s", ",^\\./,,S", "-cf"]).arg(&part);
    for p in all {
        let (dir, name) = parts(p).ok_or("There is nothing to compress.")?;
        if !names.insert(name.clone()) { return Err("Two of them have the same name.".into()); }
        let mut n = b"./".to_vec(); n.extend(name.as_bytes()); c.arg("-C").arg(dir).arg(OsString::from_vec(n));
    }
    let end = |e: String| { let _ = fs::remove_file(&part); Err(e) };
    match Run::from(c).done() { Ok(s) if s.ok() => {} r => return end(r.map_or_else(|e| e.to_string(), |s| s.error())) }
    let name = if all.len() == 1 { first.1 } else { "Archive".into() };
    for n in 1.. {
        let to = first.0.join(numbered(&name, n, ".zip"));
        match name_it(&part, &to) { Ok(()) => return Ok(to), Err(e) if e.kind() == ErrorKind::AlreadyExists => {} Err(e) => return end(e.to_string()) }
    }
    unreachable!()
}

fn main() {
    let mut a = std::env::args_os().skip(1); let what = a.next().unwrap_or_default();
    let all: Vec<PathBuf> = a.map(|p| std::path::absolute(p).unwrap_or_else(|e| fail(&e.to_string(), 1))).collect();
    if all.is_empty() { fail(USAGE, 2) }
    // Finder is started with the ends of its children ignored, and that is inherited: bsdtar's would never be known
    // SAFETY: before anything else runs
    unsafe { libc::signal(libc::SIGCHLD, libc::SIG_DFL); }
    let made: Vec<_> = match what.to_str() { Some("extract") => all.iter().map(|p| extract(p)).collect(), Some("zip") => vec![zip(&all)], _ => fail(USAGE, 2) };
    let mut bad = false;
    for m in made {
        match m {
            Ok(p) => { let mut b = p.into_os_string().into_vec(); b.push(0); let mut o = io::stdout(); bad |= o.write_all(&b).and_then(|()| o.flush()).is_err(); }
            Err(e) => { eprintln!("argonix-archive: {}", e.trim()); bad = true; }
        }
    }
    std::process::exit(bad.into());
}
