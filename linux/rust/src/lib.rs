// What the programs share: running others, and saying what went wrong
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use std::ffi::OsStr;
use std::io::{self, Read, Write};
use std::os::fd::{AsRawFd, FromRawFd, OwnedFd, RawFd};
use std::os::unix::process::CommandExt;
use std::process::{Command, Stdio};
use std::time::{Duration, Instant};

#[allow(clippy::unit_arg, clippy::type_complexity)]   // one line for each method, and calls as they come in
pub mod assistant;
pub mod calendar;
pub mod mail;
pub mod update;
pub mod unlock;

/// Says why and ends the program.
pub fn fail(text: &str, code: i32) -> ! {
    let _ = writeln!(io::stderr(), "{text}");
    std::process::exit(code)
}

/// Prints a line. Nobody reading it any more is no reason to break off in the middle of the work.
pub fn say(text: &str) {
    let mut o = io::stdout();
    let _ = writeln!(o, "{text}").and_then(|()| o.flush());
}

/// The arguments, all of them proper text.
pub fn arguments(usage: &str) -> Vec<String> {
    std::env::args_os().skip(1).map(|a| a.into_string().unwrap_or_else(|_| fail(usage, 2))).collect()
}

pub fn is_root() -> bool {
    // SAFETY: takes nothing and cannot fail
    unsafe { libc::geteuid() == 0 }
}

/// The last N characters of a text, without the space around it.
pub fn tail(text: &str, n: usize) -> &str {
    let t = text.trim();
    t.char_indices().rev().take(n).last().map_or("", |(i, _)| &t[i..])
}

/// How a program ended and what it said.
#[derive(Debug, Default)]
pub struct Said {
    /// None when a signal ended it
    pub code: Option<i32>,
    pub out: Vec<u8>,
    pub err: Vec<u8>,
}
impl Said {
    pub fn ok(&self) -> bool { self.code == Some(0) }
    pub fn text(&self) -> String { String::from_utf8_lossy(&self.out).into_owned() }
    pub fn error(&self) -> String { String::from_utf8_lossy(&self.err).into_owned() }
}

/// A program of the system to run: found in /usr/bin only, with an environment of its own and nothing of ours open in it.
pub struct Run<'a> {
    command: Command,
    input: &'a [u8],
    fds: Vec<RawFd>,
    limit: Option<Duration>,
}
impl From<Command> for Run<'_> { fn from(command: Command) -> Self { Run { command, input: b"", fds: vec![], limit: None } } }
impl<'a> Run<'a> {
    pub fn new(program: &str) -> Self {
        let mut command = Command::new(format!("/usr/bin/{program}"));
        command.env_clear().env("PATH", "/usr/bin").env("LC_ALL", "C.UTF-8");
        Run { command, input: b"", fds: vec![], limit: None }
    }
    /// A program of the person's session: found where their session looks, with their environment.
    pub fn session(program: impl AsRef<OsStr>) -> Self {
        let mut command = Command::new(program);
        command.env("LC_ALL", "C.UTF-8");
        Run { command, input: b"", fds: vec![], limit: None }
    }
    pub fn args<I: IntoIterator<Item = S>, S: AsRef<OsStr>>(mut self, a: I) -> Self { self.command.args(a); self }
    pub fn env(mut self, name: &str, value: &str) -> Self { self.command.env(name, value); self }
    /// With the environment of the person: for programs that ask their session something.
    pub fn as_person(mut self) -> Self {
        for (k, v) in std::env::vars_os() { self.command.env(k, v); }
        self
    }
    pub fn dir(mut self, d: &str) -> Self { self.command.current_dir(d); self }
    /// What it reads. Secrets go this way or through `pass`: arguments and the environment can be read by others.
    pub fn input(mut self, b: &'a [u8]) -> Self { self.input = b; self }
    /// Leaves a file open in it, under the same number.
    pub fn pass(mut self, f: &'a OwnedFd) -> Self { self.fds.push(f.as_raw_fd()); self }
    pub fn seconds(mut self, n: u64) -> Self { self.limit = Some(Duration::from_secs(n)); self }

    /// The command itself, for those who read along while it runs.
    pub fn command(mut self) -> Command { self.open_fds(); self.command }
    fn open_fds(&mut self) {
        let fds = std::mem::take(&mut self.fds);
        if fds.is_empty() { return; }
        // SAFETY: between fork and exec only fcntl is called, which is allowed there
        unsafe {
            self.command.pre_exec(move || {
                for &f in &fds { if libc::fcntl(f, libc::F_SETFD, 0) < 0 { return Err(io::Error::last_os_error()); } }
                Ok(())
            });
        }
    }

    /// Runs it to its end. One that takes longer than its time is ended, and that is an error of the kind TimedOut.
    pub fn done(mut self) -> io::Result<Said> {
        self.open_fds();
        let mut child = self.command.stdin(if self.input.is_empty() { Stdio::null() } else { Stdio::piped() })
            .stdout(Stdio::piped()).stderr(Stdio::piped()).spawn()?;
        let reader = |mut from: Box<dyn Read + Send>| std::thread::spawn(move || { let mut b = vec![]; let _ = from.read_to_end(&mut b); b });
        let out = reader(Box::new(child.stdout.take().expect("piped")));
        let err = reader(Box::new(child.stderr.take().expect("piped")));
        let writer = child.stdin.take().map(|mut to| {
            let b = self.input.to_vec();
            // one that does not want all of it is no error
            std::thread::spawn(move || { let _ = to.write_all(&b); })
        });
        if let Some(limit) = self.limit {
            let began = Instant::now(); let mut nap = Duration::from_millis(1);
            // its output closed is the sign that it is about to end, so the last nap is a short one
            while child.try_wait()?.is_none() {
                if began.elapsed() >= limit {
                    let _ = child.kill(); let _ = child.wait();
                    return Err(io::Error::new(io::ErrorKind::TimedOut, "it took too long"));
                }
                std::thread::sleep(nap); nap = (nap * 2).min(Duration::from_millis(50));
            }
        }
        let status = child.wait()?;
        if let Some(w) = writer { let _ = w.join(); }
        Ok(Said { code: status.code(), out: out.join().unwrap_or_default(), err: err.join().unwrap_or_default() })
    }
}

/// A file in memory with a secret in it, to be handed to a program with `Run::pass`.
pub fn secret(text: &[u8]) -> io::Result<OwnedFd> {
    // SAFETY: the name ends with a zero, and the number that comes back is a new file that belongs to nobody else
    let fd = unsafe {
        let n = libc::memfd_create(c"login".as_ptr(), libc::MFD_CLOEXEC);
        if n < 0 { return Err(io::Error::last_os_error()); }
        OwnedFd::from_raw_fd(n)
    };
    let mut f = std::fs::File::from(fd);
    f.write_all(text)?;
    io::Seek::rewind(&mut f)?;
    Ok(f.into())
}

/// Random bytes from the kernel.
pub fn random<const N: usize>() -> io::Result<[u8; N]> {
    let mut b = [0u8; N];
    std::fs::File::open("/dev/urandom")?.read_exact(&mut b)?;
    Ok(b)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn runs() {
        let s = Run::new("cat").input(b"a\nb").done().unwrap();
        assert!(s.ok() && s.out == b"a\nb");
        assert_eq!(Run::new("sh").args(["-c", "echo no >&2; exit 7"]).done().unwrap().code, Some(7));
        assert_eq!(Run::new("env").done().unwrap().text(), "LC_ALL=C.UTF-8\nPATH=/usr/bin\n");
    }
    #[test]
    fn ends_what_hangs() {
        let t = Instant::now();
        assert_eq!(Run::new("sleep").args(["30"]).seconds(1).done().unwrap_err().kind(), io::ErrorKind::TimedOut);
        assert!(t.elapsed() < Duration::from_secs(5));
    }
    #[test]
    fn much_goes_both_ways() {
        let b = vec![b'x'; 3 << 20];
        assert_eq!(Run::new("cat").input(&b).seconds(20).done().unwrap().out.len(), b.len());
        assert!(Run::new("true").input(&b).done().unwrap().ok());
    }
    #[test]
    fn secrets_are_only_open_where_they_should_be() {
        let f = secret(b"psst").unwrap(); let at = format!("/proc/self/fd/{}", f.as_raw_fd());
        assert_eq!(Run::new("cat").args([&at]).pass(&f).done().unwrap().out, b"psst");
        assert!(!Run::new("cat").args([&at]).done().unwrap().ok());
    }
    #[test]
    fn tails() { assert_eq!((tail(" äbc \n", 2), tail("a", 5), tail("", 3)), ("bc", "a", "")); }
}
