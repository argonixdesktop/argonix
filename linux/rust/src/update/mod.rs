// What argonix-update is made of
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use crate::{Run, Said, tail};
use serde_json::{Map, json};
pub use serde_json::Value;
use std::io::{self, Write};
use std::os::unix::fs::{DirBuilderExt, OpenOptionsExt, PermissionsExt};
use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

pub mod auto;
pub mod browsers;
pub mod look;
pub mod packages;

pub const HERE: &str = "/var/lib/argonix/update";
pub const NOW: &str = "/run/argonix-update";
pub const CACHE: &str = "/var/cache/pacman/pkg";

/// KIND for Settings, which has the words for people: offline, source, space, wait, conflict, busy, snapshot, hook, failed
#[derive(Debug)]
pub struct Trouble { pub kind: &'static str, pub more: String }
impl Trouble { pub fn new(kind: &'static str, more: impl Into<String>) -> Self { Trouble { kind, more: more.into() } } }
impl From<io::Error> for Trouble { fn from(e: io::Error) -> Self { Trouble::new("failed", e.to_string()) } }
impl std::fmt::Display for Trouble { fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result { write!(f, "{} {}", self.kind, self.more) } }
pub type Res<T> = Result<T, Trouble>;

/// A program, as root's: with root's home, and a quarter of an hour.
pub fn tool(program: &str) -> Run<'static> { Run::new(program).env("HOME", "/root").seconds(900) }
pub fn run(program: &str, args: &[&str]) -> Res<Said> {
    tool(program).args(args).done().map_err(|e| Trouble::new("failed", format!("{program}: {e}")))
}
/// The same for one that has to work.
pub fn ok(program: &str, args: &[&str]) -> Res<String> { worked(program, run(program, args)?) }
pub fn worked(program: &str, s: Said) -> Res<String> {
    if s.ok() { Ok(s.text()) } else { Err(Trouble::new("failed", format!("{program}: {}", tail(&s.error(), 400)))) }
}

pub fn time() -> u64 { SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_secs()) }

/// Reads a text. What is no proper text in it is replaced, never a reason to stop.
pub fn read(path: impl AsRef<Path>) -> io::Result<String> {
    let p = path.as_ref();
    std::fs::read(p).map(|b| String::from_utf8_lossy(&b).into_owned()).map_err(|e| io::Error::new(e.kind(), format!("{}: {e}", p.display())))
}
/// Writes a file with these rights, whatever it had before.
pub fn put(path: impl AsRef<Path>, text: &str, mode: u32) -> io::Result<()> {
    let p = path.as_ref();
    if let Some(d) = p.parent() { std::fs::create_dir_all(d)?; }
    let mut f = std::fs::OpenOptions::new().write(true).create(true).truncate(true).mode(mode).open(p)?;
    f.write_all(text.as_bytes())?;
    f.set_permissions(std::fs::Permissions::from_mode(mode))
}
/// Writes it so that everybody who reads sees the old one or the new one.
pub fn write(path: &str, v: &Value) -> io::Result<()> {
    let new = format!("{path}.new");
    put(&new, &v.to_string(), 0o644)?;
    std::fs::rename(new, path)
}
/// Removes a file or a folder with all in it, or nothing when there is none.
pub fn gone(path: impl AsRef<Path>) -> io::Result<()> {
    let p = path.as_ref();
    let r = match std::fs::symlink_metadata(p) { Ok(m) if m.is_dir() => std::fs::remove_dir_all(p), Ok(_) => std::fs::remove_file(p), Err(e) => Err(e) };
    match r { Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(()), r => r }
}
/// The files below a folder with what is known of them. Links are not followed.
pub fn files(dir: &Path) -> Vec<(PathBuf, std::fs::Metadata)> {
    let (mut out, mut open) = (vec![], vec![dir.to_path_buf()]);
    while let Some(d) = open.pop() {
        for e in std::fs::read_dir(d).into_iter().flatten().flatten() {
            match e.metadata() { Ok(m) if m.is_dir() => open.push(e.path()), Ok(m) => out.push((e.path(), m)), Err(_) => () }
        }
    }
    out
}
pub fn name(p: &str) -> &str { p.rsplit('/').next().unwrap_or(p) }

/// A folder that only root looks into and that goes away with this.
pub struct Folder(PathBuf);
impl Folder {
    pub fn new(below: &str) -> io::Result<Self> {
        let p = Path::new(below).join(format!("tmp-{:016x}", u64::from_ne_bytes(crate::random()?)));
        std::fs::DirBuilder::new().mode(0o700).create(&p)?;
        Ok(Folder(p))
    }
    pub fn at(&self, name: &str) -> String { self.0.join(name).to_string_lossy().into_owned() }
    pub fn path(&self) -> &Path { &self.0 }
}
impl Drop for Folder { fn drop(&mut self) { let _ = std::fs::remove_dir_all(&self.0); } }

/// Tells Settings how far it is.
pub fn step(what: &str, part: Option<f64>, more: Value) -> io::Result<()> {
    let mut m = Map::from_iter([("step".into(), json!(what)), ("part".into(), json!(part)), ("time".into(), json!(time()))]);
    if let Value::Object(o) = more { m.extend(o); }
    write(NOW, &Value::Object(m))
}
