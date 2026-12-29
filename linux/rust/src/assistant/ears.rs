// Fetches what argonix-voice hears and speaks with
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// The files are large and not everybody wants them, so they come when the voice is turned on, from the pages of those who
// made them, and are used only if they are exactly the ones Argonix was tried with. What understands speech is Parakeet TDT-CTC 110M
// by NVIDIA and Suno (CC BY 4.0), what cleans it is DPDFNet by Ceva (Apache 2.0)
use super::web::Ask;
use crate::Run;
use sha2::{Digest, Sha256};
use std::fs;
use std::io::{self, Write};
use std::path::Path;

pub struct Part { path: &'static str, size: u64, sum: &'static str, /// Which of its files go where. Without a name it is the file itself
    files: &'static [(&'static str, &'static str)] }
const AT: &str = "https://github.com/k2-fsa/sherpa-onnx/releases/download/";
const PARTS: &[Part] = &[
    Part { path: "v2.0.4/sherpa-onnx-v2.0.4-linux-x64-shared-lib.tar.bz2", size: 10803890, sum: "aa6c181dc00285bb56ad0c9d7dcce77e536d44e265f96cb87da29cc8761ab242", files: &[("sherpa-onnx-v2.0.4-linux-x64-shared-lib/lib/libsherpa-onnx-c-api.so", "lib/libsherpa-onnx-c-api.so"), ("sherpa-onnx-v2.0.4-linux-x64-shared-lib/lib/libonnxruntime.so", "lib/libonnxruntime.so")] },
    Part { path: "speech-enhancement-models/dpdfnet2.onnx", size: 10249356, sum: "ce35d6025fc71df0ef10d1540e1b7916837bbfe5f6896deb744508d2cad487a9", files: &[("", "clean.onnx")] },
    Part { path: "speech-enhancement-models/dpdfnet2_48khz_hr.onnx", size: 10596848, sum: "0b399f8a58dc4d70d8cd97541f5c39869406145193b957d00a03b66070944928", files: &[("", "mic.onnx")] },
    Part { path: "asr-models/silero_vad.int8.onnx", size: 212860, sum: "c36d490aff5ab924ca6c7aeec4d8f6bd3d22db6fa17611b9c5b17eae58ac3a20", files: &[("", "silero_vad.onnx")] },
    Part { path: "asr-models/sherpa-onnx-nemo-parakeet_tdt_ctc_110m-en-36000-int8.tar.bz2", size: 104337827, sum: "17f945007b52ccd8b7200ffc7c5652e9e8e961dfdf479cefcabd06cf5703630b", files: &[("sherpa-onnx-nemo-parakeet_tdt_ctc_110m-en-36000-int8/model.int8.onnx", "hear/model.int8.onnx"), ("sherpa-onnx-nemo-parakeet_tdt_ctc_110m-en-36000-int8/tokens.txt", "hear/tokens.txt")] },
    Part { path: "speaker-recongition-models/3dspeaker_speech_campplus_sv_en_voxceleb_16k.onnx", size: 29596979, sum: "98daf9bcf1c8abf3db374fec4c27a5eda7c58705bb3f180d057b085a72a88bb5", files: &[("", "who.onnx")] },
];
/// How it speaks: the one sounds like a person, the other is quick enough for any computer.
const NATURAL: Part = Part { path: "tts-models/kitten-mini-en-v0_8.tar.bz2", size: 67547594, sum: "518f9b130320f690d5b5476df77bde4215fca67773cda16710318e5081234b9d", files: &[("kitten-mini-en-v0_8/model.onnx", "speak/model.onnx"), ("kitten-mini-en-v0_8/voices.bin", "speak/voices.bin"), ("kitten-mini-en-v0_8/tokens.txt", "speak/tokens.txt"), ("kitten-mini-en-v0_8/LICENSE", "speak/LICENSE")] };
const LIGHT: Part = Part { path: "tts-models/vits-piper-en_US-libritts_r-medium.tar.bz2", size: 82038311, sum: "10dc268f3e371696d721486123e2705a9fc1faa113491979fde4d88dba1f1b1c", files: &[("vits-piper-en_US-libritts_r-medium/en_US-libritts_r-medium.onnx", "speak/model.onnx"), ("vits-piper-en_US-libritts_r-medium/tokens.txt", "speak/tokens.txt"), ("vits-piper-en_US-libritts_r-medium/MODEL_CARD", "speak/MODEL_CARD")] };
const OTHER: &str = "The voice files are not the ones that were expected, so they are not used.";
const BROKE: &str = "The download broke off. Try again when there is a connection.";

fn quick() -> bool { std::thread::available_parallelism().is_ok_and(|n| n.get() >= 8) && fs::read_to_string("/proc/cpuinfo").is_ok_and(|c| c.contains(" avx2 ")) }
fn held(d: &Path, p: &Part) -> bool { p.path == LIGHT.path && natural(d) || p.files.iter().all(|f| d.join(f.1).exists()) }
pub fn natural(d: &Path) -> bool { d.join("speak/voices.bin").exists() }
pub fn lacking(d: &Path) -> Vec<&'static Part> { PARTS.iter().chain([if quick() { &NATURAL } else { &LIGHT }]).filter(|p| !held(d, p)).collect() }
pub fn size(d: &Path) -> u64 { lacking(d).iter().map(|p| p.size).sum() }

/// Every file below a folder, with links not followed.
fn below(d: &Path, each: &mut dyn FnMut(&Path) -> io::Result<()>) -> io::Result<()> {
    for e in fs::read_dir(d)? { let e = e?; if e.file_type()?.is_dir() { below(&e.path(), each)?; } else { each(&e.path())?; } }
    Ok(())
}
/// Takes away what earlier versions used.
fn tidy(d: &Path) -> io::Result<()> {
    below(d, &mut |f| if PARTS.iter().chain([&NATURAL, &LIGHT]).any(|p| p.files.iter().any(|x| d.join(x.1) == f)) { Ok(()) } else { fs::remove_file(f) })?;
    // only empty ones can be removed this way
    for e in fs::read_dir(d)?.flatten() { if e.path().is_dir() { let _ = fs::remove_dir(e.path()); } }
    Ok(())
}
fn free(d: &Path) -> u64 {
    let Ok(p) = std::ffi::CString::new(d.as_os_str().as_encoded_bytes()) else { return 0 };
    // SAFETY: all zeros is a valid statvfs, and both pointers are good for the call
    unsafe { let mut s: libc::statvfs = std::mem::zeroed(); if libc::statvfs(p.as_ptr(), &mut s) == 0 { s.f_bavail.saturating_mul(s.f_frsize) } else { 0 } }
}

/// Puts what is lacking into the folder, which changes only when everything is there. An empty error says that it was stopped.
pub fn fetch(d: &Path, progress: &dyn Fn(f64), stopped: &dyn Fn() -> bool) -> Result<(), String> { fetch_from(AT, &lacking(d), d, progress, stopped) }
fn fetch_from(at: &str, want: &[&Part], d: &Path, progress: &dyn Fn(f64), stopped: &dyn Fn() -> bool) -> Result<(), String> {
    if want.is_empty() { return Ok(()); }
    let beside = |end: &str| { let mut n = d.as_os_str().to_owned(); n.push(end); std::path::PathBuf::from(n) };
    let (new, old) = (beside(".new"), beside(".old")); let _ = fs::remove_dir_all(&new);
    let r = fill(at, want, d, &new, progress, stopped).and_then(|()| {
        let _ = fs::remove_dir_all(&old); let go = || { if d.is_dir() { fs::rename(d, &old)?; } fs::rename(&new, d) };
        go().map_err(|e| { super::log(&format!("voice files: {e}")); if !d.exists() { let _ = fs::rename(&old, d); } "The voice files could not be stored.".to_string() })?; let _ = fs::remove_dir_all(&old); Ok(())
    });
    let _ = fs::remove_dir_all(&new); r
}
fn fill(at: &str, want: &[&Part], d: &Path, new: &Path, progress: &dyn Fn(f64), stopped: &dyn Fn() -> bool) -> Result<(), String> {
    let stored = |e: io::Error| { super::log(&format!("voice files: {e}")); "The voice files could not be stored.".to_string() };
    super::private_dir(new).map_err(stored)?;
    let voice = want.iter().any(|p| p.path == NATURAL.path || p.path == LIGHT.path);
    // the same files under a second name, so what is there needs no room twice
    if d.is_dir() { below(d, &mut |f| { let r = f.strip_prefix(d).unwrap_or(f); if voice && r.starts_with("speak") { return Ok(()); } let to = new.join(r); if let Some(p) = to.parent() { fs::create_dir_all(p)?; } fs::hard_link(f, to) }).map_err(stored)?; }
    let (mut done, total) = (0, want.iter().map(|p| p.size).sum::<u64>());
    if free(new) < total * 4 { return Err("There is not enough room on the disk.".into()); }
    for p in want {
        let pack = new.join("pack"); let mut f = fs::File::create(&pack).map_err(stored)?; let (mut h, mut got, mut bad) = (Sha256::new(), 0, None);
        let mut a = Ask { url: format!("{at}{}", p.path), headers: vec![("User-Agent", "Argonix".into())], seconds: 30, follow: at.starts_with("https:"), ..Default::default() }.send_unless(stopped).map_err(|e| if e.is_none() { "" } else { BROKE })?;
        if !a.ok() { return Err(BROKE.into()); }
        let whole = a.pieces(|b| {
            got += b.len() as u64; h.update(b);
            if stopped() { bad = Some(String::new()); } else if got > p.size { bad = Some(OTHER.into()); } else if let Err(e) = f.write_all(b) { bad = Some(stored(e)); }
            progress((done + got) as f64 / total as f64); bad.is_none()
        });
        if let Some(b) = bad { return Err(b); }
        if whole.is_err() || got < p.size { return Err(BROKE.into()); }
        if h.finalize().iter().map(|b| format!("{b:02x}")).collect::<String>() != p.sum { return Err(OTHER.into()); }
        done += p.size;
        let out = new.join("unpacked"); let single = p.files.len() == 1 && p.files[0].0.is_empty();
        if !single {
            fs::create_dir_all(&out).map_err(stored)?; let (from, to) = (pack.to_string_lossy(), out.to_string_lossy());
            let s = Run::new("bsdtar").args(["-xf", &from, "-C", &to, "--no-same-owner", "--no-same-permissions", "--"]).args(p.files.iter().map(|x| x.0)).done().map_err(stored)?;
            if !s.ok() { super::log(&format!("voice files: {}", crate::tail(&s.error(), 300))); return Err("The voice files are damaged.".into()); }
        }
        for (name, to) in p.files {
            let (from, to) = (if single { pack.clone() } else { out.join(name) }, new.join(to));
            if !fs::symlink_metadata(&from).is_ok_and(|m| m.is_file()) { return Err("The voice files are damaged.".into()); }
            if let Some(p) = to.parent() { fs::create_dir_all(p).map_err(stored)?; }
            fs::rename(from, to).map_err(stored)?;
        }
        let _ = fs::remove_file(&pack); let _ = fs::remove_dir_all(&out);
    }
    tidy(new).map_err(stored)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::{BufRead, BufReader};
    /// Gives these bytes to everybody who asks.
    fn give(b: Vec<u8>) -> String {
        let l = std::net::TcpListener::bind("127.0.0.1:0").unwrap(); let at = format!("http://{}/", l.local_addr().unwrap());
        std::thread::spawn(move || for s in l.incoming() { let mut s = s.unwrap(); for l in BufReader::new(s.try_clone().unwrap()).lines() { if l.unwrap().is_empty() { break; } } let _ = s.write_all(format!("HTTP/1.1 200 OK\r\nContent-Length: {}\r\n\r\n", b.len()).as_bytes()).and_then(|()| s.write_all(&b)); });
        at
    }
    #[test]
    fn fetches() {
        let t = std::env::temp_dir().join(format!("argonix-ears-{}", std::process::id())); let _ = fs::remove_dir_all(&t); fs::create_dir_all(t.join("in/x")).unwrap(); fs::write(t.join("in/x/a"), "model").unwrap(); fs::write(t.join("in/x/b"), "unwanted").unwrap();
        assert!(Run::new("bsdtar").args(["-cjf", &t.join("p").to_string_lossy(), "-C", &t.join("in").to_string_lossy(), "x"]).done().unwrap().ok()); let b = fs::read(t.join("p")).unwrap();
        let sum: &'static str = Sha256::digest(&b).iter().map(|b| format!("{b:02x}")).collect::<String>().leak(); let size = b.len() as u64; let at = give(b);
        let good = Part { path: "p", size, sum, files: &[("x/a", "hear/tokens.txt")] }; let plain = Part { path: "p", size, sum, files: &[("", "clean.onnx")] }; let wrong = Part { path: "p", size, sum: "00", files: &[("", "mic.onnx")] };
        let d = t.join("voice"); fs::create_dir_all(d.join("old")).unwrap(); fs::write(d.join("old/file"), "x").unwrap(); fs::write(d.join("who.onnx"), "kept").unwrap(); let no = || false;
        assert_eq!(fetch_from(&at, &[&good, &wrong], &d, &|_| {}, &no), Err(OTHER.into())); assert!(!d.join("hear").exists() && d.join("old/file").exists() && !t.join("voice.new").exists());
        assert_eq!(fetch_from(&at, &[&good], &d, &|_| {}, &|| true), Err(String::new())); let far = std::cell::Cell::new(0.);
        assert_eq!(fetch_from(&at, &[&good, &plain], &d, &|x| far.set(x), &no), Ok(())); assert_eq!(far.get(), 1.);
        assert_eq!(fs::read(d.join("hear/tokens.txt")).unwrap(), b"model"); assert!(d.join("clean.onnx").exists() && d.join("who.onnx").exists() && !d.join("old").exists() && !d.join("pack").exists());
        assert_eq!(fetch_from("http://127.0.0.1:1/", &[&good], &d, &|_| {}, &no), Err(BROKE.into())); fs::remove_dir_all(&t).unwrap();
    }
}
