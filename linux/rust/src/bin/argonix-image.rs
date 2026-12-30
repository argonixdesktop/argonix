// argonix-image - copies a drive to an image and an image to a drive, the part of argonix-disks that needs an administrator
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use argonix::{arguments, fail, is_root};
use std::fs::{self, File, OpenOptions};
use std::io::{ErrorKind, Seek, SeekFrom, Write};
use std::mem::ManuallyDrop;
use std::os::fd::{AsRawFd, FromRawFd};
use std::os::unix::fs::{FileExt, FileTypeExt, OpenOptionsExt};
use std::time::{Duration, Instant};

const USAGE: &str = "argonix-image - copies a drive to an image and back. argonix-disks runs it as root
usage: argonix-image read DEVICE all|iso > IMAGE   iso stops where the disc on the drive ends
       argonix-image write DEVICE < IMAGE          and compares both afterwards
The image comes as an open file, no name of a file is ever looked at here. How far it is goes to standard error: what it does, bytes, all bytes.
When nobody reads that any more it stops";
const PIECE: usize = 4 << 20;
const MIB: u64 = 1 << 20;

type Answer<T> = Result<T, String>;

/// Memory at the start of a page, as reading and writing past the cache want it
struct Buffer { memory: Vec<u8>, from: usize }
impl Buffer {
    fn new() -> Self { let memory = vec![0; PIECE + 4096]; let from = memory.as_ptr().align_offset(4096); Buffer { memory, from } }
    fn all(&mut self) -> &mut [u8] { &mut self.memory[self.from..self.from + PIECE] }
}

/// Says how far it is, a few times a second. Whoever asked for the copy closes the other end to stop it.
struct Progress { all: u64, last: Option<Instant> }
impl Progress {
    fn at(&mut self, what: &str, n: u64) -> Answer<()> {
        if n < self.all && self.last.is_some_and(|l| l.elapsed() < Duration::from_millis(250)) { return Ok(()); }
        self.last = Some(Instant::now());
        writeln!(std::io::stderr(), "{what} {n} {}", self.all).map_err(|_| "Stopped.".to_string())
    }
}

fn trouble(e: std::io::Error) -> String {
    match e.raw_os_error() {
        Some(libc::EBUSY) => "It is in use. Close what uses it, then try again.".into(),
        Some(libc::ENOSPC) => "There is not enough room for the image.".into(),
        Some(libc::EFBIG) => "The place for the image does not take files this large. FAT32 stops at 4 GB.".into(),
        Some(libc::EIO) => "The drive has a damaged place, or it was taken out.".into(),
        Some(libc::EROFS | libc::EACCES | libc::EPERM) => "It is write-protected.".into(),
        Some(libc::ENXIO | libc::ENODEV | libc::ENOMEDIUM) => "The drive is not there any more.".into(),
        _ => e.to_string(),
    }
}

/// The drive, for this program alone: it cannot be opened so while anything on it is mounted or unlocked
fn drive(name: &str, write: bool) -> Answer<(File, u64)> {
    if name.is_empty() || !name.chars().all(|c| c.is_ascii_alphanumeric() || c == '-' || c == '_') { return Err("That is not a drive.".into()); }
    let f = OpenOptions::new().read(true).write(write).custom_flags(libc::O_EXCL | libc::O_DIRECT | libc::O_NOFOLLOW).open(format!("/dev/{name}")).map_err(trouble)?;
    if !f.metadata().map_err(trouble)?.file_type().is_block_device() { return Err("That is not a drive.".into()); }
    if write && fs::read_to_string(format!("/sys/class/block/{name}/ro")).is_ok_and(|s| s.trim() != "0") { return Err("It is write-protected.".into()); }
    let size = (&f).seek(SeekFrom::End(0)).map_err(trouble)?;
    if size == 0 { return Err("There is nothing in the drive.".into()); }
    Ok((f, size))
}
/// Standard input or output, which has to be a real file
fn image(fd: i32) -> Answer<ManuallyDrop<File>> {
    // SAFETY: both are open from the start to the end, and ManuallyDrop leaves them so
    let f = ManuallyDrop::new(unsafe { File::from_raw_fd(fd) });
    if f.metadata().map_err(trouble)?.is_file() { Ok(f) } else { Err("The image is not a file.".into()) }
}
/// Fills as much as there is before the end
fn fill(f: &File, to: &mut [u8], at: u64) -> Answer<usize> {
    let mut n = 0;
    while n < to.len() {
        match f.read_at(&mut to[n..], at + n as u64) {
            Ok(0) => break, Ok(k) => { n += k; if k % 512 != 0 { break; } } Err(e) if e.kind() == ErrorKind::Interrupted => {} Err(e) => return Err(trouble(e)),
        }
    }
    Ok(n)
}

/// Where the disc on a drive ends: its own word for it, or the end of the last partition, for discs that start from a stick have some behind it
fn disc(start: &[u8], drive: u64) -> Option<u64> {
    let d = start.get(32768..32768 + 2048)?; if &d[..6] != b"\x01CD001" { return None; }
    let four = |b: &[u8], i: usize| u64::from(u32::from_le_bytes([b[i], b[i + 1], b[i + 2], b[i + 3]]));
    let mut end = four(d, 80) * u64::from(u16::from_le_bytes([d[128], d[129]]));
    if start[510..512] == [0x55, 0xaa] { for p in start[446..510].chunks(16) { if p[4] != 0 { end = end.max((four(p, 8) + four(p, 12)) * 512); } } }
    (end > 32768 + 2048).then(|| end.min(drive))
}

fn read(name: &str, only: &str) -> Answer<()> {
    let to = image(1)?; let (from, mut size) = drive(name, false)?; let mut b = Buffer::new(); let b = b.all();
    if only == "iso" { let n = fill(&from, &mut b[..65536], 0)?; size = disc(&b[..n], size).ok_or("There is no disc on this drive.")?; }
    let mut p = Progress { all: size, last: None }; p.at("read", 0)?; let mut at = 0;
    while at < size {
        // whole blocks from the drive, the image gets no more than belongs to it
        let n = (size - at).min(PIECE as u64) as usize; let k = fill(&from, &mut b[..n.next_multiple_of(4096)], at)?;
        if k < n { return Err("The drive ended too soon.".into()); }
        // what is empty takes no room in the image
        for (i, c) in b[..n].chunks(65536).enumerate() { if c.iter().any(|&x| x != 0) { to.write_all_at(c, at + i as u64 * 65536).map_err(trouble)?; } }
        at += n as u64; p.at("read", at)?;
    }
    to.set_len(size).map_err(trouble)?; to.sync_all().map_err(trouble)
}

fn write(name: &str) -> Answer<()> {
    let from = image(0)?; let size = from.metadata().map_err(trouble)?.len();
    let mut p = Progress { all: size * 2, last: None }; p.at("write", 0)?;
    let (to, room) = drive(name, true)?; let (mut b, mut c) = (Buffer::new(), Buffer::new()); let (b, c) = (b.all(), c.all());
    if size == 0 { return Err("The image is empty.".into()); }
    if size > room { return Err(format!("The image needs {:.1} GB, the drive has {:.1} GB.", size as f64 / 1e9, room as f64 / 1e9)); }
    let whole = |n: usize, at: u64| { let w = n.next_multiple_of(4096); if at + w as u64 <= room { w } else { n.next_multiple_of(512) } };
    let mut at = 0;
    while at < size {
        let n = (size - at).min(PIECE as u64) as usize; if fill(&from, &mut b[..n], at)? < n { return Err("The image ended too soon.".into()); }
        let w = whole(n, at); b[n..w].fill(0); to.write_all_at(&b[..w], at).map_err(trouble)?; at += n as u64; p.at("write", at)?;
    }
    // the end of the drive has a second copy of the partition map that was there before
    let end = room / MIB * MIB; if end >= size.next_multiple_of(MIB) + MIB { b[..MIB as usize].fill(0); to.write_all_at(&b[..MIB as usize], end - MIB).map_err(trouble)?; if room > end { let n = (room - end) as usize; to.write_all_at(&b[..n], end).map_err(trouble)?; } }
    to.sync_all().map_err(trouble)?;
    // cheap sticks take everything and keep only a part of it
    at = 0;
    while at < size {
        let n = (size - at).min(PIECE as u64) as usize; let w = whole(n, at);
        if fill(&from, &mut b[..n], at)? < n || fill(&to, &mut c[..w], at)? < n || b[..n] != c[..n] { return Err("What is on the drive is not what was written to it. The drive is probably damaged.".into()); }
        at += n as u64; p.at("check", size + at)?;
    }
    // SAFETY: BLKRRPART has no argument. A partition has none of its own and refuses, that is fine
    unsafe { libc::ioctl(to.as_raw_fd(), 0x125f, 0) };
    Ok(())
}

fn main() {
    let a = arguments(USAGE); let a: Vec<&str> = a.iter().map(String::as_str).collect();
    if !is_root() { fail("Only an administrator can do that.", 1); }
    let r = match a[..] { ["read", d, only @ ("all" | "iso")] => read(d, only), ["write", d] => write(d), _ => fail(USAGE, 2) };
    // the pipe may be gone, then nobody wants to know
    if let Err(e) = r { let _ = writeln!(std::io::stderr(), "{e}"); std::process::exit(1); }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn made(blocks: u32) -> Vec<u8> { let mut d = vec![0; 65536]; d[32768..32774].copy_from_slice(b"\x01CD001"); d[32848..32852].copy_from_slice(&blocks.to_le_bytes()); d[32896..32898].copy_from_slice(&2048u16.to_le_bytes()); d }
    #[test] fn finds_the_end_of_a_disc() {
        let mut d = made(1000); assert_eq!((disc(&d, 1 << 30), disc(&d, 1 << 20)), (Some(2_048_000), Some(1 << 20)));
        d[510] = 0x55; d[511] = 0xaa; d[450] = 0xee; d[454..458].copy_from_slice(&1u32.to_le_bytes()); d[458..462].copy_from_slice(&9999u32.to_le_bytes()); assert_eq!(disc(&d, 1 << 30), Some(5_120_000));
        assert!(disc(&[0; 65536], 1 << 30).is_none() && disc(&[], 0).is_none() && disc(&made(0), 1 << 30).is_none());
    }
    #[test] fn takes_only_drives() { for n in ["", "../etc/passwd", "sda/x", "null", "a b"] { assert!(drive(n, false).is_err(), "{n}"); } }
    #[test] fn buffers_start_at_a_page() { let mut b = Buffer::new(); assert_eq!((b.all().as_ptr() as usize % 4096, b.all().len()), (0, PIECE)); }
}
