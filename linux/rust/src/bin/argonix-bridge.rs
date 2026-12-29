// argonix-bridge - gives the assistant's tools to an AI's own program, such as Claude Code or Codex
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// The program starts this and speaks MCP with it, a line of JSON for each message. Nothing is decided here: each call goes
// to the assistant's service, which checks it, asks the person and does it. It answers only while a question is open
use argonix::assistant::{service::asked, socket_path};
use argonix::say;
use serde_json::{Value, json};
use std::io::BufRead;
use std::os::unix::net::UnixStream;

fn service(method: &str, mut p: Value) -> Result<Value, String> {
    p["pass_"] = std::env::var("ARGONIX_PASS").unwrap_or_default().into();
    UnixStream::connect(socket_path()).and_then(|s| asked(s, method, p, 0)).unwrap_or_else(|_| Err("The assistant is not there.".into()))
}
fn answer(id: &Value, method: &str, p: &Value) -> Value {
    let r = match method {
        "initialize" => Ok(json!({"protocolVersion": p["protocolVersion"].as_str().unwrap_or("2025-06-18"), "capabilities": {"tools": {}}, "serverInfo": {"name": "argonix", "version": "1"}})),
        "ping" => Ok(json!({})),
        "tools/list" => service("bridge_tools", json!({})).map(|t| json!({"tools": t.as_array().into_iter().flatten().map(|t| json!({"name": t[0], "description": t[1], "inputSchema": t[2]})).collect::<Vec<_>>()})),
        "tools/call" => {
            let given = if p["arguments"].is_object() { p["arguments"].clone() } else { json!({}) };
            let (text, bad) = match service("bridge_use", json!({"name": p["name"].as_str().unwrap_or(""), "given": given})) { Ok(r) => (r[0].clone(), r[1] == true), Err(e) => (e.into(), true) };
            Ok(json!({"content": [{"type": "text", "text": text}], "isError": bad}))
        }
        _ => return json!({"jsonrpc": "2.0", "id": id, "error": {"code": -32601, "message": "unknown method"}}),
    };
    match r { Ok(r) => json!({"jsonrpc": "2.0", "id": id, "result": r}), Err(e) => json!({"jsonrpc": "2.0", "id": id, "error": {"code": -32603, "message": e}}) }
}
fn main() {
    let mut open = vec![];
    for l in std::io::stdin().lock().split(b'\n') {
        let Ok(l) = l else { break }; let Ok(m) = serde_json::from_slice::<Value>(&l) else { continue };
        // what has no id needs no answer
        let (Some(id), Some(method)) = (m.get("id").cloned(), m["method"].as_str().map(String::from)) else { continue };
        open.retain(|t: &std::thread::JoinHandle<()>| !t.is_finished()); open.push(std::thread::spawn(move || say(&answer(&id, &method, &m["params"]).to_string())));
    }
}
