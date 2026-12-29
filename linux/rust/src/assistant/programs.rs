// Thinks with an AI's own program instead of a key
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Claude Code, Codex, Grok Build and Antigravity are signed in to a person's plan. They are used as they are: each stays in
// the background for a conversation and keeps its sign-in to itself, it is never read here. All of them come with tools of
// their own for writing software. Those are turned off, what they get are the assistant's, through argonix-bridge
use super::minds::{Call, Mind, Tool};
use super::web::{Ask, Broke};
use super::words::{has, regex, replace};
use super::{HERE, HOME, No, RUN, Res, apart, executable, head, hold, log, one_line, plain, private_dir, private_file, signal_all, text, trouble};
use serde_json::{Value, json};
use std::collections::VecDeque;
use std::ffi::OsString;
use std::io::{self, BufRead, BufReader, Read, Write};
use std::path::{Path, PathBuf};
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::mpsc::{Receiver, RecvTimeoutError, Sender, channel};
use std::sync::{Arc, Mutex, OnceLock};
use std::time::{Duration, Instant};

pub struct Program {
    pub service: &'static str, pub name: &'static str, command: &'static str, /// What tells whether it is signed in
    status: &'static [&'static str], pub sign_in: &'static [&'static str], /// Where people read about it
    pub from: &'static str, /// What its maker gives people to install it: a script that needs no administrator, puts the program into the home folder and looks itself whether what it loaded is whole
    maker: &'static str,
}
pub const PROGRAMS: &[Program] = &[
    Program { service: "claude", name: "Claude Code", command: "claude", status: &["auth", "status"], sign_in: &["auth", "login"], from: "https://code.claude.com/docs/en/setup", maker: "https://claude.ai/install.sh" },
    Program { service: "gpt", name: "Codex", command: "codex", status: &["login", "status"], sign_in: &["login"], from: "https://developers.openai.com/codex/cli", maker: "https://chatgpt.com/codex/install.sh" },
    Program { service: "grok", name: "Grok Build", command: "grok", status: &["models"], sign_in: &["login"], from: "https://docs.x.ai/build/overview", maker: "https://x.ai/cli/install.sh" },
    Program { service: "gemini", name: "Antigravity", command: "agy", status: &["login", "--status"], sign_in: &["login"], from: "https://antigravity.google/docs/cli/install", maker: "https://antigravity.google/cli/install.sh" },
];
pub fn known(service: &str) -> Option<&'static Program> { PROGRAMS.iter().find(|p| p.service == service) }

/// Where to look: their installers put them in places a desktop session does not look in.
fn places() -> Vec<PathBuf> {
    let mut all: Vec<PathBuf> = std::env::var_os("PATH").map(|p| std::env::split_paths(&p).filter(|d| d.is_absolute()).collect()).unwrap_or_default();
    all.extend([".local/bin", ".grok/bin", ".claude/local", ".npm-global/bin", ".bun/bin", ".local/share/pnpm"].iter().map(|p| HOME.join(p)));
    all.extend(["/usr/local/bin", "/usr/bin", "/opt/homebrew/bin", "/home/linuxbrew/.linuxbrew/bin"].map(PathBuf::from));
    let mut out: Vec<PathBuf> = vec![]; for p in all { if !out.contains(&p) { out.push(p); } } out
}
/// A key that lies in the environment would be billed instead of the plan.
fn secret(name: &str) -> bool { has(regex!(r"^(?:(?:ANTHROPIC|OPENAI|CODEX|XAI|GEMINI|GOOGLE)_(?:API_KEY|AUTH_TOKEN|ACCESS_TOKEN)$|CLAUDECODE$|CLAUDE_CODE_)"), name) }
pub fn surroundings(c: &mut Command) -> &mut Command {
    for (k, _) in std::env::vars_os() { if k.to_str().is_some_and(secret) { c.env_remove(k); } }
    c.env("PATH", std::env::join_paths(places()).unwrap_or_else(|_| OsString::from("/usr/bin")))
}

impl Program {
    pub fn at(&self) -> Option<PathBuf> { places().iter().map(|d| d.join(self.command)).find(|p| executable(p)) }
    /// How it ends and what it says, or None when it does not start or takes too long.
    fn says(&self, args: &[&str], seconds: u64) -> Option<(bool, String)> {
        let mut c = Command::new(self.at()?); surroundings(&mut c).args(args).current_dir("/");
        let s = crate::Run::from(c).seconds(seconds).done().ok()?; Some((s.ok(), s.text() + &s.error()))
    }
    /// Asks the program. None when it is not there.
    pub fn signed_in(&self) -> Option<bool> {
        self.at()?; Some(self.says(self.status, 20).is_some_and(|(ok, t)| ok && !has(regex!(r#"(?i)not (logged|signed|authenticated)|"loggedIn":\s*false|sign in to"#), &t)))
    }
    /// Installs it with its maker's own installer. `begun` gets the number of the process, to end it with.
    pub fn bring(&self, begun: impl Fn(u32)) -> Res<()> { self.bring_from(self.maker, begun) }
    fn bring_from(&self, url: &str, begun: impl Fn(u32)) -> Res<()> {
        let name = self.name; let not = |t: &str| trouble(format!("{name} could not be {t}"));
        let load = || -> Result<(u32, Vec<u8>), Broke> { let a = Ask { url: url.into(), headers: vec![("User-Agent", "curl/8".into())], seconds: 30, follow: true, ..Default::default() }.send()?; Ok((a.status, a.read(1 << 20)?)) };
        let script = match load() { Ok((200, s)) => s, e => { log(&format!("installer of {name}: {:?}", e.map(|a| a.0))); return not("loaded. Is there a connection to the internet?"); } };
        if !script.starts_with(b"#!") || script.len() >= 1 << 20 { return not("loaded."); }
        self.install(&script, begun)
    }
    fn install(&self, script: &[u8], begun: impl Fn(u32)) -> Res<()> {
        let name = self.name; let not = |t: &str| trouble(format!("{name} could not be {t}")); let io = |e: io::Error| { log(&format!("installer of {name}: {e}")); No::Trouble(format!("{name} could not be installed.")) };
        // in memory, so nobody else can change it before it runs
        let f = crate::secret(script).map_err(io)?; let first = script.split(|&b| b == b'\n').next().unwrap_or(b"");
        let shell = if first.windows(4).any(|w| w == b"bash") { "/usr/bin/bash" } else { "/usr/bin/sh" }; let (mut from, to) = io::pipe().map_err(io)?;
        let mut c = Command::new(shell); surroundings(&mut c); let at = format!("/proc/self/fd/{}", std::os::fd::AsRawFd::as_raw_fd(&f));
        // with nobody to answer they do not ask, and Codex wants to be told
        let mut c = crate::Run::from(c).args([&at]).pass(&f).command();
        let mut p = apart(c.env("CODEX_NON_INTERACTIVE", "1").current_dir(&*HOME).stdin(Stdio::null()).stdout(to.try_clone().map_err(io)?).stderr(to)).spawn().map_err(io)?; drop(c); begun(p.id());
        let said = Arc::new(Mutex::new(vec![])); let its = said.clone();
        std::thread::spawn(move || { let mut b = [0u8; 4096]; while let Ok(n @ 1..) = from.read(&mut b) { let mut s = hold(&its); s.extend(&b[..n]); let more = s.len().saturating_sub(4000); s.drain(..more); } });
        let end = Instant::now() + Duration::from_secs(1200);
        let status = loop {
            if let Some(s) = p.try_wait().map_err(io)? { break s; }
            if Instant::now() > end { signal_all(p.id(), libc::SIGKILL); }
            std::thread::sleep(Duration::from_millis(100));
        };
        if status.code().is_none() { return Err(No::Stopped); }
        if !status.success() || self.at().is_none() { log(&format!("installer of {name} ended, {status}: {}", crate::tail(&String::from_utf8_lossy(&hold(&said)), 600))); return not("installed."); }
        // old processors lack what some of them are made for
        if !self.says(&["--version"], 60).is_some_and(|s| s.0) { return trouble(format!("{name} was installed, but does not run on this computer.")); }
        Ok(())
    }
}

// Some ask the system to be ended with whoever started them, and to Linux that is the thread and not the process. All are
// started by one that stays
type Birth = (Command, Sender<io::Result<Child>>);
fn start(c: Command) -> io::Result<Child> {
    static MIDWIFE: OnceLock<Mutex<Sender<Birth>>> = OnceLock::new();
    let m = MIDWIFE.get_or_init(|| { let (to, from) = channel::<Birth>(); std::thread::spawn(move || for (mut c, answer) in from { let _ = answer.send(c.spawn()); }); Mutex::new(to) });
    let (to, from) = channel(); let gone = || io::Error::other("nobody starts it"); hold(m).send((c, to)).map_err(|_| gone())?; from.recv().map_err(|_| gone())?
}

/// The process of a conversation.
struct Process { child: Mutex<Child>, pid: u32, to: Mutex<Option<ChildStdin>>, lines: Mutex<Receiver<Value>>, words: Arc<Mutex<VecDeque<String>>> }
/// How far the conversation is.
#[derive(Default)]
struct Talk { id: String, now: String, told: usize, n: u64, offered: Vec<String>, model: String, bare: bool }

/// A conversation with one of them. It runs the tools itself while it thinks.
pub struct Live { its: &'static Program, quick: bool, system: String, tools: Vec<Tool>, pass: String, dir: PathBuf, log: Mutex<Vec<(&'static str, String)>>, process: Mutex<Option<Arc<Process>>>, talk: Mutex<Talk> }
pub fn program(service: &str, model: &str, quick: bool, system: String, tools: Vec<Tool>) -> Res<Live> {
    let Some(its) = known(service) else { return trouble("There is no such service.") };
    let pass: String = crate::random::<16>().map_err(|_| No::Trouble("Something went wrong in the assistant.".into()))?.iter().map(|b| format!("{b:02x}")).collect();
    Ok(Live { its, quick, system, tools, dir: RUN.join("argonix-assistant").join(&pass[..8]), pass, log: Mutex::default(), process: Mutex::default(), talk: Mutex::new(Talk { model: model.into(), ..Default::default() }) })
}

type Stopped<'a> = &'a dyn Fn() -> bool;
type Seen<'a> = &'a mut dyn FnMut(&str, &Value);
const NEVER: Stopped = &|| false;
const OFF: &[&str] = &["shell_tool", "unified_exec", "apps", "plugins", "remote_plugin", "browser_use", "browser_use_external", "in_app_browser", "computer_use", "image_generation", "view_image", "multi_agent", "goals", "tool_suggest", "sleep_tool", "hooks", "memories", "skill_mcp_dependency_install", "workspace_dependencies"];

impl Live {
    // --- the process

    fn bridge(&self) -> Value { json!({"command": HERE.join("argonix-bridge").to_string_lossy(), "args": [], "env": {"ARGONIX_PASS": self.pass, "XDG_RUNTIME_DIR": RUN.to_string_lossy()}}) }
    /// What nobody else on the computer should see in a list of processes goes to it as a file.
    fn keep(&self, name: &str, text: &str) -> Res<String> {
        let at = self.dir.join(name); let go = || { private_dir(at.parent().unwrap_or(Path::new("/")))?; private_file(&at)?.write_all(text.as_bytes()) };
        go().map_err(|e: io::Error| self.no_start(&e))?; Ok(at.to_string_lossy().into_owned())
    }
    fn no_start(&self, e: &io::Error) -> No { No::Trouble(format!("{} could not be started ({e}).", self.its.name)) }
    fn spawn(&self, args: &[&str], more: &[(&str, &str)]) -> Res<()> {
        let Some(at) = self.its.at() else { return trouble(format!("{} is not installed on this computer.", self.its.name)) };
        private_dir(&self.dir).map_err(|e| self.no_start(&e))?; let mut c = Command::new(at);
        apart(surroundings(&mut c).args(args).envs(more.iter().copied()).current_dir(&self.dir).stdin(Stdio::piped()).stdout(Stdio::piped()).stderr(Stdio::piped()));
        let mut p = start(c).map_err(|e| self.no_start(&e))?; let (to, lines) = channel(); let words = Arc::new(Mutex::new(VecDeque::new())); let its = words.clone();
        if let Some(o) = p.stdout.take() { std::thread::spawn(move || for l in BufReader::new(o).split(b'\n') { let Ok(l) = l else { return }; if let Ok(j @ Value::Object(_)) = serde_json::from_slice(&l) && to.send(j).is_err() { return; } }); }
        if let Some(e) = p.stderr.take() { std::thread::spawn(move || for l in BufReader::new(e).split(b'\n') { let Ok(l) = l else { return }; let mut w = hold(&its); w.push_back(String::from_utf8_lossy(&l).trim().to_string()); if w.len() > 20 { w.pop_front(); } }); }
        *hold(&self.process) = Some(Arc::new(Process { pid: p.id(), to: Mutex::new(p.stdin.take()), child: Mutex::new(p), lines: Mutex::new(lines), words })); Ok(())
    }
    fn process(&self) -> Res<Arc<Process>> { hold(&self.process).clone().ok_or_else(|| No::Trouble(format!("{} ended unexpectedly.", self.its.name))) }
    fn send(&self, j: &Value) -> Res<()> {
        let p = self.process()?; let ok = hold(&p.to).as_mut().is_some_and(|to| to.write_all(format!("{j}\n").as_bytes()).and_then(|()| to.flush()).is_ok());
        if ok { Ok(()) } else { Err(self.broke(&p)) }
    }
    fn broke(&self, p: &Process) -> No {
        std::thread::sleep(Duration::from_millis(100)); let w: Vec<String> = { let w = hold(&p.words); w.iter().skip(w.len().saturating_sub(3)).filter(|w| !w.is_empty()).cloned().collect() };
        log(&format!("{} ended, {:?}, {w:?}", self.its.name, hold(&p.child).try_wait().ok().flatten().map(|s| s.to_string()))); self.close();
        No::Trouble(if w.is_empty() { format!("{} ended unexpectedly.", self.its.name) } else { self.why(&w.join(" ")) })
    }
    fn next(&self, stopped: Stopped, seconds: Option<u64>) -> Res<Value> {
        let p = self.process()?; let end = seconds.map(|s| Instant::now() + Duration::from_secs(s));
        loop {
            if stopped() { return Err(No::Stopped); }
            let l = hold(&p.lines).recv_timeout(Duration::from_millis(50));
            match l {
                Ok(j) => return Ok(j),
                Err(RecvTimeoutError::Timeout) => if end.is_some_and(|e| Instant::now() > e) { self.close(); return trouble(format!("{} did not answer in time.", self.its.name)); },
                Err(RecvTimeoutError::Disconnected) => return Err(self.broke(&p)),
            }
        }
    }
    /// Its words for what went wrong, in ones that help.
    fn why(&self, t: &str) -> String {
        let (t, n) = (one_line(t), self.its.name);
        if has(regex!(r"(?i)log ?in|sign(ed)? ?in|authenticat|unauthorized|\b401\b|oauth"), &t) { return format!("{n} is not signed in. Sign in under Settings, Argonix Intelligence."); }
        if has(regex!(r"(?i)usage limit|rate.?limit|quota|hit your limit|\b429\b"), &t) { return format!("Your plan for {n} is used up for now. Try again later."); }
        format!("{n} stopped: {}", head(&t, 200))
    }
    fn effort(&self) -> &'static str { if self.quick { "low" } else { "medium" } }
    fn start(&self, t: &mut Talk) -> Res<()> {
        t.told = 0;
        match self.its.service { "claude" => self.start_claude(t), "gpt" => self.start_codex(t), "grok" => self.start_grok(t), _ => self.start_antigravity(t) }
    }
    fn warm_in(&self, t: &mut Talk) -> Res<()> {
        let there = hold(&self.process).clone(); if let Some(p) = there { if matches!(hold(&p.child).try_wait(), Ok(None)) { return Ok(()); } self.close(); }
        self.start(t).inspect_err(|_| self.close())
    }
    fn turn(&self, t: &mut Talk, text: &str, heard: &mut dyn FnMut(&str), stopped: Stopped) -> Res<()> {
        match self.its.service { "claude" => self.turn_claude(text, heard, stopped), "gpt" => self.turn_codex(t, text, heard, stopped), "grok" => self.turn_acp(t, text, heard, stopped), _ => self.turn_antigravity(t, text, heard, stopped) }
    }
    fn interrupt(&self, t: &mut Talk) -> Res<()> {
        match self.its.service {
            "claude" => { self.send(&json!({"type": "control_request", "request_id": "stop", "request": {"subtype": "interrupt"}}))?; while self.next(NEVER, Some(3))?["type"] != "result" {} }
            "gpt" => {
                if t.now.is_empty() { self.close(); return Ok(()); }
                let mut over = false; let p = json!({"threadId": t.id, "turnId": t.now}); self.call(t, "turn/interrupt", p, NEVER, Some(3), &mut |m, _| over |= m == "turn/completed")?;
                while !over { over = self.next(NEVER, Some(3))?["method"] == "turn/completed"; }
            }
            _ => { self.tell("session/cancel", json!({"sessionId": t.id}))?; loop { let j = self.next(NEVER, Some(3))?; if j["id"] == t.n && j["method"].is_null() { break; } } }
        }
        Ok(())
    }

    // --- Claude Code

    fn start_claude(&self, t: &Talk) -> Res<()> {
        let mut b = self.bridge(); b["type"] = "stdio".into(); let servers = self.keep("tools.json", &json!({"mcpServers": {"argonix": b}}).to_string())?; let about = self.keep("about.md", &self.system)?;
        let mut a = vec!["-p", "--input-format", "stream-json", "--output-format", "stream-json", "--include-partial-messages", "--verbose", "--tools", "", "--strict-mcp-config", "--allowedTools", "mcp__argonix", "--permission-prompts", "none",
            "--setting-sources", "", "--no-session-persistence", "--disable-slash-commands", "--effort", self.effort()];
        if !t.model.is_empty() { a.extend(["--model", &t.model]); }
        a.extend(["--system-prompt-file", &about, "--mcp-config", &servers]); self.spawn(&a, &[("ENABLE_TOOL_SEARCH", "false"), ("MCP_TOOL_TIMEOUT", "300000"), ("DISABLE_AUTOUPDATER", "1")])
    }
    fn turn_claude(&self, t: &str, heard: &mut dyn FnMut(&str), stopped: Stopped) -> Res<()> {
        self.send(&json!({"type": "user", "message": {"role": "user", "content": [{"type": "text", "text": t}]}}))?; let mut error = String::new();
        loop {
            let j = self.next(stopped, None)?;
            match text(&j, "type") {
                "stream_event" => { let d = &j["event"]["delta"]; if d["type"] == "text_delta" && j["parent_tool_use_id"].as_str().unwrap_or("").is_empty() { heard(text(d, "text")); } }
                "assistant" if !matches!(j["error"], Value::Null) => { let l: Vec<&str> = j["message"]["content"].as_array().into_iter().flatten().map(|b| text(b, "text")).collect(); error = l.join(" "); if error.is_empty() { error = plain(&j["error"]); } }
                "result" => {
                    if j["is_error"] != true { return Ok(()); }
                    let all = j["errors"].as_array().into_iter().flatten().map(plain).collect::<Vec<_>>().join(" ");
                    return trouble(self.why([error, plain(&j["result"]), all, plain(&j["subtype"])].iter().find(|t| !t.is_empty()).map_or("", |t| t)));
                }
                _ => {}
            }
        }
    }

    // --- those that speak JSON-RPC

    fn tell(&self, method: &str, params: Value) -> Res<()> { self.send(&json!({"jsonrpc": "2.0", "method": method, "params": params})) }
    /// It asks something itself: whether it may use a tool. Only the assistant's, those ask the person themselves.
    fn asked(&self, j: &Value) -> Res<()> {
        let mut r = json!({"jsonrpc": "2.0", "id": j["id"]}); let p = &j["params"];
        if j["method"] == "session/request_permission" && self.its.service != "gpt" {
            let i = &p["toolCall"]["rawInput"]; let ours = i["ServerName"] == "argonix" || text(i, "tool_name").starts_with("argonix__");
            let pick = (if ours { ["allow_once", "allow_always"] } else { ["reject_once", "reject_always"] }).iter().find_map(|k| p["options"].as_array()?.iter().find(|o| o["kind"] == *k)).map(|o| o["optionId"].clone());
            r["result"] = json!({"outcome": pick.map_or_else(|| json!({"outcome": "cancelled"}), |o| json!({"outcome": "selected", "optionId": o}))});
        } else { r["error"] = json!({"code": -32601, "message": "not here"}); }
        self.send(&r)
    }
    fn call(&self, t: &mut Talk, method: &str, params: Value, stopped: Stopped, seconds: Option<u64>, seen: Seen) -> Res<Value> {
        t.n += 1; self.send(&json!({"jsonrpc": "2.0", "id": t.n, "method": method, "params": params}))?;
        loop {
            let mut j = self.next(stopped, seconds)?;
            if let Some(m) = j["method"].as_str() { if j["id"].is_null() { seen(m, &j["params"]); } else { self.asked(&j)?; } }
            else if j["id"] == t.n {
                let e = &j["error"]; if !e.is_null() { let d = text(e, "data"); return trouble(self.why(if d.is_empty() { text(e, "message") } else { d })); }
                return Ok(j["result"].take());
            }
        }
    }
    fn simple(&self, t: &mut Talk, method: &str, params: Value) -> Res<Value> { self.call(t, method, params, NEVER, Some(30), &mut |_, _| {}) }

    // --- Codex

    fn open_codex(&self, t: &mut Talk) -> Res<()> {
        // what it has besides: a shell, a browser, pictures, apps of the account, helpers of its own
        let mut a = vec!["app-server", "-c", "web_search=\"disabled\""]; for f in OFF { a.extend(["--disable", f]); }
        self.spawn(&a, &[])?; self.simple(t, "initialize", json!({"clientInfo": {"name": "argonix", "title": "Argonix", "version": "1"}}))?; self.tell("initialized", json!({}))
    }
    fn start_codex(&self, t: &mut Talk) -> Res<()> {
        self.open_codex(t)?;
        // servers of tools the person set up for writing software stay out of this
        let c = self.simple(t, "config/read", json!({}))?; let mut servers = serde_json::Map::new(); for k in c["config"]["mcp_servers"].as_object().into_iter().flat_map(|m| m.keys()) { servers.insert(k.clone(), json!({"enabled": false})); }
        let mut b = self.bridge(); b["tool_timeout_sec"] = 300.into(); b["default_tools_approval_mode"] = "approve".into(); servers.insert("argonix".into(), b);
        let mut p = json!({"ephemeral": true, "cwd": self.dir.to_string_lossy(), "sandbox": "read-only", "approvalPolicy": "never", "baseInstructions": self.system, "developerInstructions": "",
            "config": {"project_doc_max_bytes": 0, "agents": {"enabled": false}, "skills": {"include_instructions": false, "bundled": {"enabled": false}}, "tools": {"experimental_request_user_input": {"enabled": false}},
                "include_permissions_instructions": false, "include_apps_instructions": false, "include_collaboration_mode_instructions": false, "include_environment_context": false, "mcp_servers": servers}});
        if !t.model.is_empty() { p["model"] = t.model.clone().into(); }
        let r = self.simple(t, "thread/start", p)?; t.id = text(&r["thread"], "id").into(); t.now.clear(); Ok(())
    }
    fn turn_codex(&self, t: &mut Talk, words: &str, heard: &mut dyn FnMut(&str), stopped: Stopped) -> Res<()> {
        let id = t.id.clone(); t.now.clear(); let state = std::cell::RefCell::new((Value::Null, Vec::<String>::new(), String::new()));
        let mut seen = |m: &str, p: &Value| {
            if !p["threadId"].is_null() && p["threadId"] != id { return; }
            let (over, parts, now) = &mut *state.borrow_mut();
            match m {
                "turn/started" => *now = text(&p["turn"], "id").into(),
                "item/agentMessage/delta" => { let i = text(p, "itemId"); if !parts.iter().any(|x| x == i) { if !parts.is_empty() { heard("\n"); } parts.push(i.into()); } heard(text(p, "delta")); }
                "turn/completed" => *over = p["turn"].clone(),
                _ => {}
            }
        };
        let p = json!({"threadId": id, "input": [{"type": "text", "text": words}], "effort": self.effort()}); let r = self.call(t, "turn/start", p, stopped, Some(30), &mut seen);
        t.now = match &r { Ok(r) => text(&r["turn"], "id").into(), Err(_) => state.borrow().2.clone() }; r?;
        while state.borrow().0.is_null() {
            let j = self.next(stopped, None)?; let Some(m) = j["method"].as_str() else { continue };
            if j["id"].is_null() { seen(m, &j["params"]); } else { self.asked(&j)?; }
        }
        let over = state.borrow().0.clone();
        if over["status"] == "failed" { let m = text(&over["error"], "message"); return trouble(self.why(if m.is_empty() { "no reason given" } else { m })); }
        Ok(())
    }

    // --- the Agent Client Protocol, which editors speak with them: Grok Build and Antigravity

    fn session(&self, t: &mut Talk) -> Res<()> {
        self.simple(t, "initialize", json!({"protocolVersion": 1, "clientCapabilities": {"fs": {"readTextFile": false, "writeTextFile": false}, "terminal": false}, "clientInfo": {"name": "argonix", "title": "Argonix", "version": "1"}}))?;
        let b = self.bridge(); let env: Vec<Value> = b["env"].as_object().into_iter().flatten().map(|(k, v)| json!({"name": k, "value": v})).collect();
        let servers = if t.bare { json!([]) } else { json!([{"name": "argonix", "command": b["command"], "args": [], "env": env}]) };
        let r = self.simple(t, "session/new", json!({"cwd": self.dir.to_string_lossy(), "mcpServers": servers}))?; t.id = text(&r, "sessionId").into();
        t.offered = r["models"]["availableModels"].as_array().into_iter().flatten().map(|m| text(m, "modelId").to_string()).collect();
        if self.its.service == "gemini" { self.options(t, &r)?; }
        Ok(())
    }
    /// They only find out by searching what there is to use. Told at once, they need not.
    fn about(&self, how: &str) -> String {
        let l: Vec<String> = self.tools.iter().map(|t| json!({"name": t.0, "does": t.1, "takes": t.2}).to_string()).collect();
        format!("{}\n\nYour tools. {how} These are all, do not search for more:\n{}\n", self.system, l.join("\n"))
    }
    fn start_grok(&self, t: &mut Talk) -> Res<()> {
        let about = self.keep("argonix.md", &format!("---\nname: argonix\ndescription: The assistant of the desktop\ntools: search_tool, use_tool\npromptMode: full\n---\n{}", self.about("Call them with use_tool, tool_name is argonix__ and the name, such as argonix__open_app.")))?;
        let model = t.model.clone(); let mut a = vec!["agent", "--no-leader", "--agent-profile", &about, "--reasoning-effort", self.effort()]; if !model.is_empty() { a.extend(["-m", &model]); } a.push("stdio");
        self.spawn(&a, &[("GROK_CLAUDE_MCPS_ENABLED", "false"), ("GROK_CURSOR_MCPS_ENABLED", "false"), ("GROK_MEMORY", "0")])?; self.session(t)?;
        if t.bare { return Ok(()); }
        // it says when it has the tools, a question asked before that would be answered without them
        let end = Instant::now() + Duration::from_secs(8);
        loop { match self.next(&|| Instant::now() > end, None) { Ok(j) if j["method"] == "_x.ai/mcp_initialized" => return Ok(()), Ok(_) => {} Err(No::Stopped) => return Ok(()), Err(e) => return Err(e) } }
    }
    fn start_antigravity(&self, t: &mut Talk) -> Res<()> {
        self.keep(".agents/agents/argonix.md", &format!("---\nname: argonix\ndescription: The assistant of the desktop\nexcludeDefaultComponents: true\nsubagent: false\ncommandExecutionPolicy: off\ntools: []\n---\n{}", self.about("Call them with call_mcp_tool, ServerName is argonix.")))?;
        self.spawn(&["acp", "--agent", "argonix"], &[])?; self.session(t)
    }
    /// The model and how long it thinks, where a session is told that and not the program.
    fn options(&self, t: &mut Talk, r: &Value) -> Res<()> {
        let values = |i: &str| -> Vec<String> { r["configOptions"].as_array().into_iter().flatten().filter(|o| o["id"] == i).flat_map(|o| o["options"].as_array().into_iter().flatten()).map(|x| text(x, "value").to_string()).collect() };
        let m = values("model"); if !m.is_empty() { t.offered = m; }
        for (i, v) in [("model", t.model.clone()), ("thought_level", self.effort().into())] { if !v.is_empty() && values(i).contains(&v) { let p = json!({"sessionId": t.id, "configId": i, "value": v}); self.simple(t, "session/set_config_option", p)?; } }
        Ok(())
    }
    fn turn_acp(&self, t: &mut Talk, words: &str, heard: &mut dyn FnMut(&str), stopped: Stopped) -> Res<()> {
        let id = t.id.clone(); let p = json!({"sessionId": id, "prompt": [{"type": "text", "text": words}]});
        let r = self.call(t, "session/prompt", p, stopped, None, &mut |m, p| { let u = &p["update"]; if m == "session/update" && p["sessionId"] == id && u["sessionUpdate"] == "agent_message_chunk" && u["content"]["type"] == "text" { heard(text(&u["content"], "text")); } })?;
        match text(&r, "stopReason") { "refusal" => trouble(format!("{} does not want to answer that.", self.its.name)), "max_tokens" | "max_turn_requests" => trouble("The answer was too long and was cut off."), _ => Ok(()) }
    }
    fn turn_antigravity(&self, t: &mut Talk, words: &str, heard: &mut dyn FnMut(&str), stopped: Stopped) -> Res<()> {
        // what went wrong comes as if it was the answer
        let mut wrong = String::new(); self.turn_acp(t, words, &mut |x| if !wrong.is_empty() || x.trim_start().starts_with("⚠ agent executor error") { wrong += x } else { heard(x) }, stopped)?;
        if wrong.is_empty() { Ok(()) } else { trouble(self.why(&replace(regex!(r"^.*?error:\s*"), wrong.trim(), ""))) }
    }
}
impl Drop for Live { fn drop(&mut self) { self.close(); } }
impl Mind for Live {
    fn ask(&self, t: &str) { hold(&self.log).push(("person", t.into())); }
    fn think(&self, heard: &mut dyn FnMut(&str), stopped: Stopped) -> Res<(Vec<Call>, String)> {
        let mut t = hold(&self.talk); self.warm_in(&mut t)?;
        let words = {
            let l = hold(&self.log); let Some(((_, last), before)) = l.split_last() else { return Ok((vec![], "end".into())) };
            // it was started anew in the middle of a conversation
            if t.told >= before.len() { last.clone() } else { let old: Vec<Value> = before.iter().skip(before.len().saturating_sub(40)).map(|(a, t)| json!({"from": a, "text": t})).collect(); format!("What was said before in this conversation, for you to know:\n{}\n\nWhat the person says now:\n{last}", Value::Array(old)) }
        };
        let mut said = String::new();
        match self.turn(&mut t, &words, &mut |x| { said += x; heard(x); }, stopped) {
            Ok(()) => {}
            // the program goes on with the conversation, and is ended when it does not stop at once
            Err(No::Stopped) => { if self.interrupt(&mut t).is_err() { self.close(); } return Err(No::Stopped); }
            Err(e) => { self.close(); return Err(e); }
        }
        let mut l = hold(&self.log); l.push(("you", said)); t.told = l.len(); Ok((vec![], "end".into()))
    }
    fn len(&self) -> usize { hold(&self.log).len() }
    fn cut(&self, at: usize) { hold(&self.log).truncate(at); }
    fn models(&self) -> Res<Vec<String>> {
        if self.its.service == "claude" { return Ok(["opus", "sonnet", "haiku", "fable"].map(String::from).to_vec()); }
        let mut t = hold(&self.talk); (t.bare, t.model) = (true, String::new());
        // no question will follow, so there are no tools either
        let mut go = || if self.its.service == "gpt" { self.open_codex(&mut t)?; let r = self.simple(&mut t, "model/list", json!({}))?; Ok(r["data"].as_array().into_iter().flatten().filter(|m| m["hidden"] != true).map(|m| text(m, "model").to_string()).collect()) } else { self.start(&mut t)?; Ok(std::mem::take(&mut t.offered)) };
        let r = go(); self.close(); r
    }
    fn warm(&self) -> Res<()> { self.warm_in(&mut hold(&self.talk)) }
    fn close(&self) {
        if let Some(p) = hold(&self.process).take() {
            // its input closed and a word to end, and three seconds later no more words
            *hold(&p.to) = None; signal_all(p.pid, libc::SIGTERM);
            std::thread::spawn(move || { for _ in 0..60 { if !matches!(hold(&p.child).try_wait(), Ok(None)) { return; } std::thread::sleep(Duration::from_millis(50)); } signal_all(p.pid, libc::SIGKILL); let _ = hold(&p.child).wait(); });
        }
        let _ = std::fs::remove_dir_all(&self.dir);
    }
    fn pass(&self) -> Option<&str> { Some(&self.pass) }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn keys_stay_out() { for (n, s) in [("OPENAI_API_KEY", true), ("ANTHROPIC_AUTH_TOKEN", true), ("CLAUDE_CODE_X", true), ("CLAUDECODE", true), ("MY_OPENAI_API_KEY", false), ("PATH", false)] { assert_eq!(secret(n), s, "{n}"); } }
    #[test]
    fn installs() {
        let it = Program { service: "x", name: "Example", command: "true", status: &["login"], sign_in: &[], from: "", maker: "" }; let no = |t: &str| trouble(format!("Example could not be {t}"));
        assert_eq!(it.install(b"#!/bin/sh\nexit 0\n", |_| {}), Ok(())); assert_eq!(it.install(b"#!/bin/bash\n[[ $CODEX_NON_INTERACTIVE = 1 ]] && ! read x && exit 3\n", |_| {}), no("installed."));
        assert_eq!(it.install(b"#!/bin/sh\nsleep 30\n", |p| signal_all(p, libc::SIGKILL)), Err(No::Stopped)); assert_eq!(it.bring_from("http://127.0.0.1:1/", |_| {}), no("loaded. Is there a connection to the internet?"));
        assert_eq!(Program { command: "false", ..it }.install(b"#!/bin/sh\n", |_| {}), trouble("Example was installed, but does not run on this computer.")); assert_eq!(it.signed_in(), Some(true));
        assert_eq!(Program { command: "no-such-program", ..it }.install(b"#!/bin/sh\n", |_| {}), no("installed."));
    }
    #[test]
    #[ignore = "asks the makers"]
    fn makers_have_installers() {
        for p in PROGRAMS { let a = Ask { url: p.maker.into(), headers: vec![("User-Agent", "curl/8".into())], seconds: 30, follow: true, ..Default::default() }.send().unwrap(); assert_eq!(a.status, 200, "{}", p.name); let b = a.read(1 << 20).unwrap(); assert!(b.starts_with(b"#!") && b.len() < 1 << 20, "{}", p.name); }
    }
}
