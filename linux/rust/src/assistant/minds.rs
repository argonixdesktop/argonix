// The AI services the assistant can think with
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Two languages cover all of them: Claude's own, and the one OpenAI began that everybody else speaks too.
// A conversation is only ever added to, or cut back to an earlier end: what an AI wrote goes back to it unchanged
use super::web::{Answer, Ask, Broke, parts};
use super::{No, Res, head, hold, one_line, plain, text, trouble};
use serde_json::{Map, Value, json};
use std::sync::Mutex;
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};

pub struct Service { pub id: &'static str, pub name: &'static str, address: &'static str, pub needs_key: bool, claude: bool, /// The model to begin with. Others are chosen from the service's own list
    pub usual: &'static str }
const fn service(id: &'static str, name: &'static str, address: &'static str, needs_key: bool, claude: bool, usual: &'static str) -> Service { Service { id, name, address, needs_key, claude, usual } }
pub const SERVICES: &[Service] = &[
    service("claude", "Claude", "https://api.anthropic.com/v1", true, true, "claude-opus-5-6"),
    service("gpt", "GPT", "https://api.openai.com/v1", true, false, ""),
    service("grok", "Grok", "https://api.x.ai/v1", true, false, ""),
    service("gemini", "Gemini", "https://generativelanguage.googleapis.com/v1beta/openai", true, false, ""),
    service("own", "My own server", "", false, false, ""),
];
impl Service {
    /// The page where an account gets a key.
    pub fn keys(&self) -> &'static str {
        match self.id { "claude" => "https://platform.claude.com/settings/keys", "gpt" => "https://platform.openai.com/api-keys", "grok" => "https://console.x.ai", "gemini" => "https://aistudio.google.com/apikey", _ => "" }
    }
}
/// The model to begin with, out of all a service lists: the newest for conversations. With a server of one's own the only one there is.
pub fn suggested(service: &str, all: &[String]) -> Option<String> {
    let family = match service { "claude" => "claude-opus-", "gpt" => "gpt-", "grok" => "grok-", "gemini" => "gemini-", _ => return if all.len() == 1 { all.first().cloned() } else { None } };
    // what follows the family: the version, such as 5.2 or 4-6, and then nothing, a date, or a word for a smaller or other kind
    let rank = |m: &String| -> Option<((u32, u32), bool, std::cmp::Reverse<usize>)> {
        let rest = m.strip_prefix(family)?; let mut parts = rest.split('-'); let mut v = parts.next()?.split('.').map(|n| n.parse::<u32>().ok().filter(|n| *n < 100));
        let major = v.next()??; let minor = match v.next() { Some(n) => n?, None => 0 }; let words: Vec<&str> = parts.collect();
        let (minor, words) = match words.first().and_then(|w| w.parse::<u32>().ok()) { Some(n) if n < 100 && service == "claude" => (n, &words[1..]), _ => (minor, &words[..]) };
        let fine = |w: &&str| w.bytes().all(|c| c.is_ascii_digit()) || ["pro", "flash", "fast", "mini", "latest", "preview", "reasoning", "non"].contains(w); if !words.iter().all(fine) { return None; }
        // Gemini has no model without such a word, and the quick one is the one everybody may use
        let plain = if service == "gemini" { words == ["flash"] } else { words.iter().all(|w| w.bytes().all(|c| c.is_ascii_digit())) }; Some(((major, minor), plain, std::cmp::Reverse(m.len())))
    };
    all.iter().filter_map(|m| Some((rank(m)?, m))).max_by_key(|(r, _)| (r.1, r.0, r.2)).map(|(_, m)| m.clone())
}
pub fn known(id: &str) -> Option<&'static Service> { SERVICES.iter().find(|s| s.id == id) }

/// A tool as an AI is told of it: name, what it does, and the schema of its arguments.
pub type Tool = (&'static str, &'static str, Value);
/// A tool an AI wants used: its id for that, the name, and the arguments if they were complete.
#[derive(Debug, Clone, PartialEq)]
pub struct Call { pub id: String, pub name: String, pub given: Option<Map<String, Value>> }
/// What came of it: the id, the text, and whether it went wrong.
pub type Done = (String, String, bool);

/// A conversation with an AI.
pub trait Mind: Send + Sync {
    fn ask(&self, text: &str);
    fn results(&self, _: Vec<Done>) {}
    /// One answer: text goes to `heard` as it comes. Returns the tools asked for, and why it ended.
    fn think(&self, heard: &mut dyn FnMut(&str), stopped: &dyn Fn() -> bool) -> Res<(Vec<Call>, String)>;
    fn len(&self) -> usize;
    fn is_empty(&self) -> bool { self.len() == 0 }
    fn cut(&self, at: usize);
    fn models(&self) -> Res<Vec<String>>;
    /// Gets ready before the question is there.
    fn warm(&self) -> Res<()> { Ok(()) }
    fn close(&self) {}
    /// What shows that a program asks for the tools of this conversation. None when it runs none itself.
    fn pass(&self) -> Option<&str> { None }
}

/// What a person types as an address, as the one the interface lives under.
pub fn tidy(address: &str) -> String {
    let mut a = address.trim().trim_end_matches('/').to_string();
    if !a.is_empty() && !a.contains("://") {
        let at = a.split('/').next().unwrap_or(""); let host = at.rsplit_once(':').map_or(at, |p| p.0);
        let near = ["localhost", "127.0.0.1", "[::1]"].contains(&host) || ["192.168.", "10.", "100.", "172."].iter().any(|p| host.starts_with(p)) || !host.contains('.') || host.ends_with(".local");
        a = format!("{}{a}", if near { "http://" } else { "https://" });
    }
    for tail in ["/chat/completions", "/models", "/messages"] { if let Some(s) = a.strip_suffix(tail) { a = s.into(); } }
    if a.split_once("://").is_some_and(|(_, r)| !r.is_empty() && !r.contains('/')) { a += "/v1"; }
    a
}

/// None when it is no complete object: then nothing is run.
fn arguments(t: &str) -> Option<Map<String, Value>> { match serde_json::from_str(if t.is_empty() { "{}" } else { t }) { Ok(Value::Object(m)) => Some(m), _ => None } }

/// One that is asked over the network.
pub struct Net { name: String, address: String, key: String, pub model: String, quick: bool, local: bool, claude: bool, system: String, tools: Vec<Tool>, log: Mutex<Vec<Value>>, /// It complained about settings, so they are not sent again
    refused: AtomicBool }
pub fn net(id: &str, address: &str, key: &str, model: &str, quick: bool, system: String, tools: Vec<Tool>) -> Net {
    let s = known(id).unwrap_or(&SERVICES[SERVICES.len() - 1]); let own = s.id == "own";
    Net { name: if own { "Your AI server".into() } else { s.name.into() }, address: tidy(if own { address } else { s.address }), key: key.into(), model: if model.is_empty() { s.usual.into() } else { model.into() }, quick, local: own, claude: s.claude, system, tools, log: Mutex::default(), refused: AtomicBool::new(false) }
}

impl Net {
    fn inside(&self) -> String { if let Some(r) = self.name.strip_prefix("Your AI") { format!("your AI{r}") } else { self.name.clone() } }
    fn broke(&self, e: Broke) -> No {
        No::Trouble(match e {
            Broke::Unsafe => format!("The connection to {} is not safe, so nothing was sent.", self.inside()),
            Broke::NoSuchName => format!("{} was not found. Is the address right, and is there a connection?", self.name),
            Broke::Late => format!("{} did not answer in time.", self.name),
            Broke::Unreachable => format!("{} cannot be reached.", self.name),
        })
    }
    /// What it said is wrong, and that in words a person can do something with.
    fn reason(&self, a: Answer) -> (String, String) {
        let (n, code) = (&self.name, a.status); let body = String::from_utf8_lossy(&a.read(20000).unwrap_or_default()).into_owned();
        let j: Value = serde_json::from_str(&body).unwrap_or_default(); let j = if j.is_array() { &j[0] } else { &j }; let e = if j["error"].is_null() { j } else { &j["error"] };
        let t = if e.is_object() { text(e, "message").to_string() } else { plain(e) }; let said = head(if t.is_empty() { &body } else { &t }, 2000).to_string(); let line = one_line(&said);
        let words = match code {
            401 | 403 => format!("{n} did not accept the key."),
            404 => format!("{n} does not know this model or address."),
            _ if code == 402 || said.to_lowercase().contains("credit balance") || body.contains("insufficient_quota") => format!("The account at {n} has no credit left."),
            429 => format!("{n} is asked too much at the moment. Try again in a minute."),
            502 | 503 | 504 | 529 => format!("{n} is not ready at the moment."),
            _ => format!("{n} answered with an error: {}", if line.is_empty() { code.to_string() } else { head(&line, 200).into() }),
        };
        (said, words)
    }
    pub fn open(&self, path: &str, body: Option<&Value>, seconds: u64, stopped: &dyn Fn() -> bool) -> Res<Answer> {
        if !matches!(parts(&self.address), Some((s, _, _)) if s == "http" || s == "https") { return trouble("There is no address yet to reach the AI at."); }
        let mut headers = vec![("Content-Type", "application/json".to_string()), ("User-Agent", "Argonix".into())];
        if self.key.chars().any(char::is_control) { return trouble(format!("{} did not accept the key.", self.name)); }
        if self.claude { headers.extend([("X-Api-Key", self.key.clone()), ("Anthropic-Version", "2026-10-21".into()), ("Anthropic-Beta", "server-side-fallback-2026-07-01".into())]); }
        else if !self.key.is_empty() { headers.push(("Authorization", format!("Bearer {}", self.key))); }
        // it is not sent on to other addresses: a key goes to the one that was typed in and nowhere else
        Ask { url: format!("{}{path}", self.address), headers, body: body.map(|b| b.to_string().into_bytes()), seconds, ..Default::default() }.send_unless(stopped).map_err(|e| e.map_or(No::Stopped, |e| self.broke(e)))
    }
    fn events(&self, a: Answer, stopped: &dyn Fn() -> bool, each: &mut dyn FnMut(Value) -> Res<()>) -> Res<()> {
        let mut l = a.lines();
        loop {
            let line = match l.next(stopped) { Ok(Some(l)) => l, Ok(None) => return Ok(()), Err(None) => return Err(No::Stopped), Err(Some(e)) => return Err(self.broke(e)) };
            let Some(d) = line.trim_ascii().strip_prefix(b"data:") else { continue }; let d = d.trim_ascii();
            if d == b"[DONE]" { return Ok(()); }
            match serde_json::from_slice(d) { Ok(j) => each(j)?, Err(_) => return trouble(format!("{} sent something that is no answer.", self.name)) }
        }
    }
    fn tools(&self, make: impl Fn(&Tool) -> Value) -> Value { Value::Array(self.tools.iter().map(make).collect()) }

    fn think_claude(&self, heard: &mut dyn FnMut(&str), stopped: &dyn Fn() -> bool) -> Res<(Vec<Call>, String)> {
        let mut body = json!({"model": self.model, "max_tokens": 16000, "stream": true, "cache_control": {"type": "ephemeral"}, "fallbacks": "default", "output_config": {"effort": if self.quick { "low" } else { "medium" }},
            "system": self.system, "messages": *hold(&self.log), "tools": self.tools(|t| json!({"name": t.0, "description": t.1, "input_schema": t.2, "eager_input_streaming": true}))});
        let mut a = self.open("/messages", Some(&body), 90, stopped)?;
        if !a.ok() {
            let code = a.status; let (said, words) = self.reason(a);
            // a model without one of these settings says so, then the question is asked plainly
            if code != 400 || !["fallback", "effort", "output_config"].iter().any(|w| said.contains(w)) { return trouble(words); }
            if let Some(b) = body.as_object_mut() { b.shift_remove("fallbacks"); b.shift_remove("output_config"); }
            a = self.open("/messages", Some(&body), 90, stopped)?; if !a.ok() { return trouble(self.reason(a).1); }
        }
        let mut blocks: std::collections::BTreeMap<u64, (Value, String)> = Default::default(); let mut why = None;
        let add = |b: &mut Value, key: &str, t: &str| { let n = format!("{}{t}", text(b, key)); b[key] = n.into(); };
        self.events(a, stopped, &mut |mut e| {
            let i = e["index"].as_u64().unwrap_or(0);
            match text(&e, "type") {
                "content_block_start" if e["content_block"].is_object() => { blocks.insert(i, (e["content_block"].take(), String::new())); }
                "content_block_delta" => if let Some((b, part)) = blocks.get_mut(&i) {
                    let d = &e["delta"];
                    match text(d, "type") {
                        "text_delta" => { add(b, "text", text(d, "text")); heard(text(d, "text")); }
                        "input_json_delta" => *part += text(d, "partial_json"),
                        "thinking_delta" => add(b, "thinking", text(d, "thinking")),
                        "signature_delta" => add(b, "signature", text(d, "signature")),
                        "citations_delta" => { if !b["citations"].is_array() { b["citations"] = json!([]); }
                        if let Some(l) = b["citations"].as_array_mut() { l.push(d["citation"].clone()); } }
                        _ => {}
                    }
                },
                "message_delta" => if let Some(w) = e["delta"]["stop_reason"].as_str() { why = Some(w.to_string()); },
                "error" => return trouble(format!("{} stopped: {}", self.name, head(text(&e["error"], "message"), 200))),
                _ => {}
            }
            Ok(())
        })?;
        let Some(why) = why else { return trouble(format!("The connection to {} broke off.", self.inside())) };
        if why == "refusal" { return trouble(format!("{} does not want to answer that.", self.name)); }
        // after another model took over, what the first one thought and wanted to do does not go back
        let last = blocks.values().rposition(|b| b.0["type"] == "fallback").unwrap_or(0); let (mut kept, mut calls) = (vec![], vec![]);
        for (i, (mut b, part)) in blocks.into_values().enumerate() {
            let kind = text(&b, "type").to_string();
            if i < last && ["tool_use", "thinking", "redacted_thinking", "connector_text"].contains(&&kind[..]) { continue; }
            if kind == "tool_use" {
                if why != "tool_use" { continue; }
                let given = if part.is_empty() { Some(b["input"].as_object().cloned().unwrap_or_default()) } else { arguments(&part) };
                b["input"] = Value::Object(given.clone().unwrap_or_default()); calls.push(Call { id: text(&b, "id").into(), name: text(&b, "name").into(), given });
            }
            if kind == "text" && text(&b, "text").is_empty() { continue; }
            kept.push(b);
        }
        if !kept.is_empty() { hold(&self.log).push(json!({"role": "assistant", "content": kept})); }
        Ok((calls, why))
    }

    /// Settings a server may not know.
    fn extra(&self) -> Map<String, Value> {
        let v = if !self.quick { json!({}) } else if !self.key.is_empty() && !self.local { json!({"reasoning_effort": "low"}) }
            // llama.cpp and what is built on it: answers a voice waits for come without thinking first
            else { json!({"reasoning_budget": 0, "thinking_budget_tokens": 0, "chat_template_kwargs": {"enable_thinking": false}}) };
        if let Value::Object(m) = v { m } else { Map::new() }
    }
    fn think_open(&self, heard: &mut dyn FnMut(&str), stopped: &dyn Fn() -> bool) -> Res<(Vec<Call>, String)> {
        let mut messages = vec![json!({"role": "system", "content": self.system})]; let turn = { let l = hold(&self.log); messages.extend(l.iter().cloned()); l.len() };
        let mut body = json!({"model": self.model, "stream": true, "messages": messages, "tools": self.tools(|t| json!({"type": "function", "function": {"name": t.0, "description": t.1, "parameters": t.2}}))});
        let extra = if self.refused.load(Relaxed) { Map::new() } else { self.extra() };
        if let Some(b) = body.as_object_mut() { b.extend(extra.clone()); }
        let mut a = self.open("/chat/completions", Some(&body), 90, stopped)?;
        if !a.ok() {
            let code = a.status; let words = self.reason(a).1; if !matches!(code, 400 | 422) || extra.is_empty() { return trouble(words); }
            self.refused.store(true, Relaxed); if let Some(b) = body.as_object_mut() { for k in extra.keys() { b.shift_remove(k); } }
            a = self.open("/chat/completions", Some(&body), 90, stopped)?; if !a.ok() { return trouble(self.reason(a).1); }
        }
        // each call with the number the server gave it, if it gave one
        let (mut said, mut calls, mut why): (String, Vec<(Option<i64>, Value)>, Option<String>) = (String::new(), vec![], None);
        self.events(a, stopped, &mut |e| {
            if !matches!(e["error"], Value::Null | Value::Bool(false)) { let m = &e["error"]["message"]; return trouble(format!("{} stopped: {}", self.name, head(&plain(if m.is_null() { &e["error"] } else { m }), 200))); }
            for c in e["choices"].as_array().into_iter().flatten() {
                let d = &c["delta"]; if let Some(w) = c["finish_reason"].as_str() { why = Some(w.into()); }
                let t = text(d, "content"); if !t.is_empty() { said += t; heard(t); }
                for t in d["tool_calls"].as_array().into_iter().flatten() {
                    // some leave the number out and send each call whole
                    let (i, id) = (t["index"].as_i64(), text(t, "id"));
                    let at = calls.iter().position(|(n, x)| if i.is_some() { *n == i } else { !id.is_empty() && x["id"] == id }).unwrap_or_else(|| { calls.push((i, json!({"id": "", "type": "function", "function": {"name": "", "arguments": ""}}))); calls.len() - 1 });
                    let x = &mut calls[at].1; if text(x, "id").is_empty() { x["id"] = id.into(); }
                    for k in ["name", "arguments"] { let f = &t["function"][k]; let more = if f.is_object() { f.to_string() } else { f.as_str().unwrap_or("").into() }; let n = format!("{}{more}", text(&x["function"], k)); x["function"][k] = n.into(); }
                    for (k, v) in t.as_object().into_iter().flatten() { if !["index", "id", "type", "function"].contains(&&k[..]) { x[k.as_str()] = v.clone(); } }
                }
            }
            Ok(())
        })?;
        if why.is_none() && said.is_empty() && calls.is_empty() { return trouble(format!("The connection to {} broke off.", self.inside())); }
        let why = why.unwrap_or_default(); if why == "content_filter" { return trouble(format!("{} does not want to answer that.", self.name)); }
        if why == "length" { calls.clear(); }
        let mut out = vec![]; let mut kept = vec![];
        for (n, (_, mut c)) in calls.into_iter().enumerate() {
            if text(&c, "id").is_empty() { c["id"] = format!("call_{turn}_{n}").into(); }
            let given = arguments(text(&c["function"], "arguments")); if given.is_none() { c["function"]["arguments"] = "{}".into(); }
            out.push(Call { id: text(&c, "id").into(), name: text(&c["function"], "name").into(), given }); kept.push(c);
        }
        let mut m = json!({"role": "assistant", "content": if said.is_empty() && !out.is_empty() { Value::Null } else { said.into() }}); if !kept.is_empty() { m["tool_calls"] = kept.into(); }
        hold(&self.log).push(m); let why = if out.is_empty() { why } else { "tool_use".into() }; Ok((out, why))
    }
}
impl Mind for Net {
    fn ask(&self, t: &str) { hold(&self.log).push(if self.claude { json!({"role": "user", "content": [{"type": "text", "text": t}]}) } else { json!({"role": "user", "content": t}) }); }
    fn results(&self, those: Vec<Done>) {
        let mut l = hold(&self.log);
        if self.claude { l.push(json!({"role": "user", "content": those.into_iter().map(|(i, t, bad)| { let mut r = json!({"type": "tool_result", "tool_use_id": i, "content": t}); if bad { r["is_error"] = true.into(); } r }).collect::<Vec<_>>()})); }
        else { l.extend(those.into_iter().map(|(i, t, _)| json!({"role": "tool", "tool_call_id": i, "content": t}))); }
    }
    fn think(&self, heard: &mut dyn FnMut(&str), stopped: &dyn Fn() -> bool) -> Res<(Vec<Call>, String)> { if self.claude { self.think_claude(heard, stopped) } else { self.think_open(heard, stopped) } }
    fn len(&self) -> usize { hold(&self.log).len() }
    fn cut(&self, at: usize) { hold(&self.log).truncate(at); }
    fn models(&self) -> Res<Vec<String>> {
        let a = self.open("/models", None, 15, &|| false)?; if !a.ok() { return trouble(self.reason(a).1); }
        let b = a.read(4 << 20).map_err(|e| self.broke(e))?; let Ok(d) = serde_json::from_slice::<Value>(&b) else { return trouble(format!("{} cannot be reached.", self.name)) };
        let mut m: Vec<String> = d["data"].as_array().into_iter().flatten().filter_map(|m| m["id"].as_str()).map(|i| i.strip_prefix("models/").unwrap_or(i).to_string()).collect(); m.sort(); m.dedup(); Ok(m)
    }
}

#[cfg(test)]
mod tests {
    use super::super::web::tests::server;
    use super::*;
    fn answer(events: &[Value]) -> String { format!("HTTP/1.1 200 OK\r\n\r\n{}", events.iter().map(|e| format!("event: x\ndata: {e}\n\n")).collect::<String>()) }
    fn claude(at: &str) -> Net { let mut n = net("claude", "", "sk-test", "", true, "S".into(), vec![("t", "d", json!({"type": "object", "properties": {}}))]); n.address = format!("{at}/v1"); n }
    fn asked(q: &str) -> Value { serde_json::from_str(q.split_once("\n\n").unwrap().1).unwrap() }
    #[test]
    fn a_model_to_begin_with() {
        let s = |service: &str, l: &[&str]| suggested(service, &l.iter().map(|m| m.to_string()).collect::<Vec<_>>());
        assert_eq!(s("gpt", &["babbage-002", "chatgpt-image-1", "gpt-4", "gpt-4-0613", "gpt-4o", "gpt-5.2", "gpt-5.2-2026-01-01", "gpt-5.2-codex", "gpt-5.3-mini", "gpt-image-1", "gpt-realtime", "tts-1"]).as_deref(), Some("gpt-5.2"));
        assert_eq!(s("grok", &["grok-2-image", "grok-3", "grok-4-0709", "grok-4-fast", "grok-code-fast-1", "grok-imagine"]).as_deref(), Some("grok-4-0709"));
        assert_eq!(s("gemini", &["aqa", "gemini-2.5-flash", "gemini-2.5-pro", "gemini-3-flash", "gemini-3-flash-lite", "gemini-3.5-pro", "gemini-embedding-001"]).as_deref(), Some("gemini-3-flash"));
        assert_eq!(s("claude", &["claude-haiku-5-5", "claude-opus-4-6", "claude-opus-5-6"]).as_deref(), Some("claude-opus-5-6"));
        assert_eq!((s("gpt", &["whisper-1"]), s("own", &["a", "b"]), s("own", &["a"])), (None, None, Some("a".into())));
    }
    #[test]
    fn addresses() {
        for (a, b) in [("localhost:8080", "http://localhost:8080/v1"), (" example.org/ ", "https://example.org/v1"), ("https://a.b/v1/chat/completions", "https://a.b/v1"), ("box:1/x", "http://box:1/x"), ("192.168.1.2", "http://192.168.1.2/v1"), ("", "")] { assert_eq!(tidy(a), b); }
    }
    #[test]
    fn claude_thinks_and_uses_tools() {
        let one = answer(&[json!({"type": "message_start", "message": {}}), json!({"type": "content_block_start", "index": 0, "content_block": {"type": "thinking", "thinking": "", "signature": ""}}), json!({"type": "content_block_delta", "index": 0, "delta": {"type": "signature_delta", "signature": "sig=="}}),
            json!({"type": "content_block_start", "index": 1, "content_block": {"type": "text", "text": ""}}), json!({"type": "content_block_delta", "index": 1, "delta": {"type": "text_delta", "text": "One "}}), json!({"type": "content_block_delta", "index": 1, "delta": {"type": "text_delta", "text": "moment."}}),
            json!({"type": "content_block_start", "index": 2, "content_block": {"type": "tool_use", "id": "tu", "name": "t", "input": {}}}), json!({"type": "content_block_delta", "index": 2, "delta": {"type": "input_json_delta", "partial_json": "{\"a\": "}}), json!({"type": "content_block_delta", "index": 2, "delta": {"type": "input_json_delta", "partial_json": "\"b\"}"}}),
            json!({"type": "message_delta", "delta": {"stop_reason": "tool_use"}})]);
        let two = answer(&[json!({"type": "content_block_start", "index": 0, "content_block": {"type": "text", "text": ""}}), json!({"type": "content_block_delta", "index": 0, "delta": {"type": "text_delta", "text": "Done."}}), json!({"type": "message_delta", "delta": {"stop_reason": "end_turn"}})]);
        let no = "HTTP/1.1 400 x\r\n\r\n{\"error\": {\"message\": \"effort is not supported\"}}".to_string();
        let (at, all) = server(vec![one, no, two]); let n = claude(&at); n.ask("hi"); let mut t = String::new();
        let (calls, why) = n.think(&mut |x| t += x, &|| false).unwrap(); assert_eq!((&t[..], &why[..]), ("One moment.", "tool_use")); assert_eq!(calls, [Call { id: "tu".into(), name: "t".into(), given: json!({"a": "b"}).as_object().cloned() }]);
        n.results(vec![("tu".into(), "res".into(), true)]); assert_eq!(n.think(&mut |_| {}, &|| false).unwrap(), (vec![], "end_turn".into())); let q = hold(&all).clone();
        assert!(q[0].contains("X-Api-Key: sk-test") && q[0].contains("Anthropic-Version: 2026-10-21")); let (a, b, c) = (asked(&q[0]), asked(&q[1]), asked(&q[2]));
        assert_eq!((&a["model"], &a["output_config"]["effort"], &a["tools"][0]["input_schema"]["type"]), (&json!("claude-opus-5-6"), &json!("low"), &json!("object")));
        // its thinking goes back unchanged
        assert_eq!(b["messages"][1]["content"], json!([{"type": "thinking", "thinking": "", "signature": "sig=="}, {"type": "text", "text": "One moment."}, {"type": "tool_use", "id": "tu", "name": "t", "input": {"a": "b"}}]));
        assert_eq!(b["messages"][2]["content"][0], json!({"type": "tool_result", "tool_use_id": "tu", "content": "res", "is_error": true})); assert!(c["fallbacks"].is_null() && c["output_config"].is_null() && c["messages"] == b["messages"]);
    }
    #[test]
    fn claude_says_what_is_wrong() {
        let (at, _) = server(vec!["HTTP/1.1 401 x\r\n\r\n{}".into(), answer(&[json!({"type": "message_start"})]), answer(&[json!({"type": "error", "error": {"message": "Overloaded"}})]), "HTTP/1.1 400 x\r\n\r\n{\"error\": {\"message\": \"Your credit balance is too low\"}}".into()]); let n = claude(&at);
        for want in ["Claude did not accept the key.", "The connection to Claude broke off.", "Claude stopped: Overloaded", "The account at Claude has no credit left."] { assert_eq!(n.think(&mut |_| {}, &|| false), trouble(want)); }
        assert_eq!(n.len(), 0);
    }
    #[test]
    fn others_send_calls_in_their_own_ways() {
        let (at, _) = server(vec![answer(&[json!({"choices": [{"delta": {"tool_calls": [{"id": "a", "function": {"name": "x", "arguments": "{\"k\": 1}"}}, {"id": "b", "function": {"name": "y", "arguments": "{\"k"}}]}}]}), json!({"choices": [{"delta": {}, "finish_reason": "tool_calls"}]})])]);
        let n = net("own", &at, "", "m", true, String::new(), vec![]); let (c, _) = n.think(&mut |_| {}, &|| false).unwrap(); assert_eq!((c.len(), &c[0].id[..], c[0].given.is_some(), &c[1].name[..], c[1].given.is_none()), (2, "a", true, "y", true));
        assert_eq!(hold(&n.log)[0]["tool_calls"][1]["function"]["arguments"], "{}");
    }
}
