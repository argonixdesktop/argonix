// Asks servers, with curl of the system: its TLS is kept safe by the updates of the system, and it asks nothing it was not told to.
// Keys and questions go to it as files in memory, a list of processes shows neither
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::hold;
use crate::Run;
use std::io::{self, BufRead, BufReader, Read};
use std::net::IpAddr;
use std::os::fd::AsRawFd;
use std::process::{Child, ChildStdout, Stdio};
use std::sync::atomic::{AtomicU32, Ordering::Relaxed};
use std::sync::mpsc::{Receiver, RecvTimeoutError, sync_channel};
use std::sync::{Arc, Mutex};
use std::time::Duration;

/// What went wrong before there was an answer, or in the middle of it.
#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Broke { NoSuchName, Unsafe, Late, Unreachable }
fn why(code: Option<i32>) -> Broke {
    match code {
        Some(5 | 6) => Broke::NoSuchName,
        Some(28) => Broke::Late,
        Some(35 | 51 | 53 | 54 | 58 | 59 | 60 | 66 | 77 | 80 | 82 | 83 | 90 | 91) => Broke::Unsafe,
        _ => Broke::Unreachable,
    }
}

#[derive(Default)]
pub struct Ask {
    pub url: String,
    /// name and value
    pub headers: Vec<(&'static str, String)>,
    /// With one it is a POST
    pub body: Option<Vec<u8>>,
    /// So long nothing may come
    pub seconds: u64,
    /// Follow to other addresses, https only
    pub follow: bool,
    /// Go there, whatever the name in the address is at
    pub at: Option<IpAddr>,
}

/// An answer that is still coming. Dropped, the connection is closed.
pub struct Answer {
    pub status: u32,
    headers: Vec<(String, String)>,
    child: Child,
    from: Option<BufReader<ChildStdout>>,
}
impl Drop for Answer { fn drop(&mut self) { let _ = self.child.kill(); let _ = self.child.wait(); } }

impl Ask {
    pub fn send(self) -> Result<Answer, Broke> { self.begin(&AtomicU32::new(0)) }
    /// The same, given up as soon as `stopped` says so. Then the error is None.
    pub fn send_unless(self, stopped: &dyn Fn() -> bool) -> Result<Answer, Option<Broke>> {
        let (to, from) = sync_channel(1); let pid = Arc::new(AtomicU32::new(0)); let its = pid.clone();
        std::thread::spawn(move || { let _ = to.send(self.begin(&its)); });
        loop {
            if stopped() { super::signal(pid.load(Relaxed), libc::SIGKILL); return Err(None); }
            match from.recv_timeout(Duration::from_millis(50)) { Ok(a) => return a.map_err(Some), Err(RecvTimeoutError::Timeout) => {} Err(RecvTimeoutError::Disconnected) => return Err(Some(Broke::Unreachable)) }
        }
    }
    fn begin(self, pid: &AtomicU32) -> Result<Answer, Broke> {
        let quoted = |t: &str| format!("\"{}\"", t.replace('\\', "\\\\").replace('"', "\\\""));
        if self.url.chars().chain(self.headers.iter().flat_map(|(_, v)| v.chars())).any(char::is_control) { return Err(Broke::Unreachable); }
        let mut c = format!("url = {}\nheader = \"Expect:\"\n", quoted(&self.url));
        for (k, v) in &self.headers { c += &format!("header = {}\n", quoted(&format!("{k}: {v}"))); }
        let s = self.seconds.to_string(); let io = |_| Broke::Unreachable;
        let mut a = vec!["-q", "-sS", "-N", "-i", "--globoff", "--suppress-connect-headers", "--connect-timeout", &s, "--speed-limit", "1", "--speed-time", &s];
        if self.follow { a.extend(["-L", "--max-redirs", "10", "--proto", "=https", "--proto-redir", "=https", "--tlsv1.2"]); } else { a.extend(["--proto", "=http,https"]); }
        let to = self.at.map(|ip| if ip.is_ipv6() { format!("::[{ip}]:") } else { format!("::{ip}:") });
        if let Some(t) = &to { a.extend(["--connect-to", t]); }
        let body = self.body.as_deref().map(crate::secret).transpose().map_err(io)?;
        if let Some(b) = &body { c += &format!("data-binary = \"@/proc/self/fd/{}\"\n", b.as_raw_fd()); }
        let config = crate::secret(c.as_bytes()).map_err(io)?; let at = format!("/proc/self/fd/{}", config.as_raw_fd());
        let mut r = Run::new("curl").as_person().args(["-q", "-K", &at]).args(&a[1..]).pass(&config);
        if let Some(b) = &body { r = r.pass(b); }
        let mut child = r.command().stdin(Stdio::null()).stdout(Stdio::piped()).stderr(Stdio::null()).spawn().map_err(io)?;
        pid.store(child.id(), Relaxed);
        let mut from = child.stdout.take().map(BufReader::new);
        let mut answer = Answer { status: 0, headers: vec![], child, from: None };
        // several heads can come: one that says to go on, and one from each place it was sent on from
        loop {
            let mut head = vec![]; let Some(f) = &mut from else { return Err(Broke::Unreachable) };
            loop {
                let mut l = vec![];
                match f.read_until(b'\n', &mut l) { Ok(n) if n > 0 => {} _ => return Err(answer.ended()) }
                let l = String::from_utf8_lossy(&l).trim_end().to_string();
                if l.is_empty() { break; }
                head.push(l);
            }
            answer.status = head.first().and_then(|l| l.split(' ').nth(1)).and_then(|n| n.parse().ok()).unwrap_or(0);
            answer.headers = head.iter().skip(1).filter_map(|l| l.split_once(':')).map(|(k, v)| (k.to_ascii_lowercase(), v.trim().to_string())).collect();
            if answer.status >= 200 && !(self.follow && (300..400).contains(&answer.status) && answer.header("location").is_some()) { break; }
        }
        answer.from = from;
        Ok(answer)
    }
}

impl Answer {
    pub fn ok(&self) -> bool { (200..300).contains(&self.status) }
    pub fn header(&self, name: &str) -> Option<&str> { self.headers.iter().find(|(k, _)| k == name).map(|(_, v)| &v[..]) }
    fn ended(&mut self) -> Broke { why(self.child.wait().ok().and_then(|s| s.code())) }
    /// All of it, or its first part.
    pub fn read(mut self, most: usize) -> Result<Vec<u8>, Broke> {
        let mut b = vec![]; let Some(f) = self.from.take() else { return Ok(b) };
        f.take(most as u64).read_to_end(&mut b).map_err(|_| Broke::Unreachable)?;
        if b.len() < most && !self.child.wait().is_ok_and(|s| s.success()) { return Err(Broke::Unreachable); }
        Ok(b)
    }
    /// Piece by piece. A None at its end says that it is complete.
    pub fn pieces(&mut self, mut take: impl FnMut(&[u8]) -> bool) -> Result<bool, Broke> {
        let Some(mut f) = self.from.take() else { return Ok(true) }; let mut b = vec![0u8; 1 << 18];
        loop {
            match f.read(&mut b) {
                Ok(0) => return if self.child.wait().is_ok_and(|s| s.success()) { Ok(true) } else { Err(Broke::Unreachable) },
                Ok(n) => if !take(&b[..n]) { return Ok(false) },
                Err(e) if e.kind() == io::ErrorKind::Interrupted => {}
                Err(_) => return Err(Broke::Unreachable),
            }
        }
    }
    /// Its lines, read by somebody else so that whoever wants them can stop waiting at any time.
    pub fn lines(mut self) -> Lines {
        let (to, from) = sync_channel(256); let f = self.from.take(); let all = Arc::new(Mutex::new(self)); let mine = all.clone();
        std::thread::spawn(move || {
            for l in f.into_iter().flat_map(|f| f.split(b'\n')) { let Ok(l) = l else { break }; if to.send(Ok(l)).is_err() { return; } }
            let s = hold(&mine).child.wait();
            if !s.as_ref().is_ok_and(|s| s.success()) { let _ = to.send(Err(why(s.ok().and_then(|s| s.code())))); }
        });
        Lines { from, _all: Some(all) }
    }
}
pub struct Lines { from: Receiver<Result<Vec<u8>, Broke>>, _all: Option<Arc<Mutex<Answer>>> }
impl Lines {
    /// The next line, or None at the end. `stopped` is asked twenty times a second.
    pub fn next(&mut self, stopped: &dyn Fn() -> bool) -> Result<Option<Vec<u8>>, Option<Broke>> {
        loop {
            if stopped() { return Err(None); }
            match self.from.recv_timeout(Duration::from_millis(50)) {
                Ok(Ok(l)) => return Ok(Some(l)),
                Ok(Err(e)) => return Err(Some(e)),
                Err(RecvTimeoutError::Timeout) => {}
                Err(RecvTimeoutError::Disconnected) => return Ok(None),
            }
        }
    }
}
impl Drop for Lines {
    fn drop(&mut self) {
        // ended first: the reader holds the answer only after its last line
        if let Some(a) = self._all.take() && let Ok(mut a) = a.try_lock() { let _ = a.child.kill(); }
    }
}

/// `text` as part of an address.
pub fn quoted(text: &str) -> String {
    text.bytes().map(|b| if b.is_ascii_alphanumeric() || b"_.-~".contains(&b) { (b as char).to_string() } else if b == b' ' { "+".into() } else { format!("%{b:02X}") }).collect()
}
pub fn query(pairs: &[(&str, &str)]) -> String { pairs.iter().map(|(k, v)| format!("{k}={}", quoted(v))).collect::<Vec<_>>().join("&") }

/// The parts of a web address: scheme, name of the computer in small letters, and port if there is one.
pub fn parts(url: &str) -> Option<(String, String, Option<u16>)> {
    let (scheme, rest) = url.split_once("://")?; let at = rest.split(['/', '?', '#']).next()?;
    // these are read in different ways by different programs, which could hide where it goes
    if at.contains(['\\', '@']) || url.chars().any(|c| c.is_control() || c.is_whitespace()) { return None; }
    let (host, port) = if let Some(v6) = at.strip_prefix('[') { let (h, p) = v6.split_once(']')?; (h, p.strip_prefix(':')) } else { at.split_once(':').map_or((at, None), |(h, p)| (h, Some(p))) };
    let port = match port { None | Some("") => None, Some(p) => Some(p.parse().ok()?) };
    (!host.is_empty()).then(|| (scheme.to_ascii_lowercase(), host.to_lowercase(), port))
}

/// An address on the internet, not the router or a program on this computer.
pub fn public(ip: IpAddr) -> bool {
    match ip {
        IpAddr::V4(a) => {
            let o = a.octets();
            !(a.is_private() || a.is_loopback() || a.is_link_local() || a.is_broadcast() || a.is_documentation() || a.is_multicast() || o[0] == 0 || o[0] >= 240
                || o[0] == 100 && (64..128).contains(&o[1]) || o[..3] == [192, 0, 0] || o[0] == 198 && (18..20).contains(&o[1]))
        }
        IpAddr::V6(a) => {
            let s = a.segments();
            // the old internet as seen from networks that only have the new one
            if s[..6] == [0x64, 0xff9b, 0, 0, 0, 0] { return public(IpAddr::V4(std::net::Ipv4Addr::from((u32::from(s[6]) << 16) | u32::from(s[7])))); }
            s[0] & 0xe000 == 0x2000 && s[0] != 0x2002 && !(s[0] == 0x2001 && (s[1] < 0x200 || s[1] == 0xdb8)) && !(s[0] == 0x3fff && s[1] < 0x1000)
        }
    }
}

#[cfg(test)]
pub(super) mod tests {
    use super::*;
    use std::io::Write;
    use std::net::TcpListener;
    /// A server for as many questions as it has answers. Gives its address, and what it was asked.
    pub fn server(answers: Vec<String>) -> (String, Arc<Mutex<Vec<String>>>) {
        let l = TcpListener::bind("127.0.0.1:0").unwrap(); let at = format!("http://{}", l.local_addr().unwrap()); let asked = Arc::new(Mutex::new(vec![])); let all = asked.clone();
        std::thread::spawn(move || for a in answers {
            let Ok((mut s, _)) = l.accept() else { return }; let mut r = BufReader::new(s.try_clone().unwrap()); let mut head = String::new(); let mut n = 0;
            loop { let mut l = String::new(); r.read_line(&mut l).unwrap(); if let Some(v) = l.to_lowercase().strip_prefix("content-length:") { n = v.trim().parse().unwrap(); }
            if l.trim().is_empty() { break; } head += &l; }
            let mut b = vec![0; n]; r.read_exact(&mut b).unwrap(); hold(&all).push(format!("{head}\n{}", String::from_utf8(b).unwrap()));
            let _ = s.write_all(a.as_bytes());
        });
        (at, asked)
    }
    #[test]
    fn asks() {
        let (at, asked) = server(vec!["HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 201 Made\r\nX-A: b\r\n\r\none\ntwo".into(), "HTTP/1.1 302 x\r\nLocation: http://127.0.0.1:1/\r\n\r\n".into()]);
        let a = Ask { url: at.clone(), headers: vec![("X-Key", "a\"b\\c".into())], body: Some(b"{\"q\": 1}\n".to_vec()), seconds: 5, ..Default::default() }.send().unwrap();
        assert_eq!((a.status, a.header("x-a")), (201, Some("b"))); let mut l = a.lines(); let no = || false;
        assert_eq!((l.next(&no), l.next(&no), l.next(&no)), (Ok(Some(b"one".to_vec())), Ok(Some(b"two".to_vec())), Ok(None)));
        let q = hold(&asked)[0].clone(); assert!(q.starts_with("POST") && q.contains("X-Key: a\"b\\c\r\n") && q.ends_with("\n{\"q\": 1}\n"), "{q}");
        // it does not go where it was not sent
        assert_eq!(Ask { url: at.clone(), seconds: 5, ..Default::default() }.send().unwrap().status, 302);
    }
    #[test]
    fn says_what_broke() {
        let ask = |url: &str| Ask { url: url.into(), seconds: 5, ..Default::default() }.send().err();
        assert_eq!(ask("http://127.0.0.1:1/"), Some(Broke::Unreachable)); assert_eq!(ask(&format!("http://{}.invalid/", "x".repeat(64))), Some(Broke::NoSuchName)); assert_eq!(ask("file:///etc/passwd"), Some(Broke::Unreachable));
        let (at, _) = server(vec!["no".into()]); assert_eq!(ask(&at.replace("http:", "https:")), Some(Broke::Unsafe));
    }
    #[test]
    fn stops_at_once() {
        let l = TcpListener::bind("127.0.0.1:0").unwrap(); let at = format!("http://{}", l.local_addr().unwrap());
        std::thread::spawn(move || { let (mut s, _) = l.accept().unwrap(); s.write_all(b"HTTP/1.1 200 OK\r\n\r\ndata\n").unwrap(); std::thread::sleep(Duration::from_secs(30)); });
        let mut l = Ask { url: at.clone(), seconds: 20, ..Default::default() }.send().unwrap().lines(); assert!(l.next(&|| false).unwrap().is_some());
        let t = std::time::Instant::now(); assert_eq!(l.next(&|| t.elapsed().as_millis() > 100), Err(None)); drop(l); assert!(t.elapsed().as_secs() < 2);
    }
    #[test]
    fn inside_and_outside() {
        for a in ["127.0.0.1", "10.1.2.3", "192.168.1.1", "100.64.0.1", "169.254.1.1", "0.0.0.0", "::1", "fe80::1", "fd00::1", "::ffff:127.0.0.1", "64:ff9b::7f00:1", "2002:7f00:1::", "224.0.0.1", "2001:db8::1"] { assert!(!public(a.parse().unwrap()), "{a}"); }
        for a in ["1.1.1.1", "93.184.216.34", "2606:4700::1111", "64:ff9b::101:101"] { assert!(public(a.parse().unwrap()), "{a}"); }
        assert_eq!(parts("HTTPS://Example.org:8443/a?b"), Some(("https".into(), "example.org".into(), Some(8443)))); assert_eq!(parts("http://[::1]/"), Some(("http".into(), "::1".into(), None)));
        for u in ["http://a@127.0.0.1/", "http://a\\b/", "http:///x", "x", "http://a b/"] { assert_eq!(parts(u), None, "{u}"); }
    }
}
