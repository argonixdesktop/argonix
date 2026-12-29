// Takes "Hey Argonix" off a question, however it was understood
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Next to a fan or from across the room the name comes back as "Hey Argo Nix", "Hey, our gonics" or "The arguments". So it is
// compared by its sound: letters that are easily taken for each other cost little, others much
use super::words::regex;

const LIKE: &[(&str, &str)] = &[("ght", "t"), ("igh", "i"), ("ph", "f"), ("sch", "sk"), ("ch", "k"), ("ck", "k"), ("qu", "k"), ("x", "ks"), ("dge", "j"), ("th", "t"), ("sh", "s"), ("wh", "w"), ("ce", "s"), ("ci", "si"), ("c", "k"), ("z", "s"), ("q", "k"), ("y", "i")];
const NEAR: &[&str] = &["gk", "gd", "gb", "dt", "bp", "nm", "sk", "ts", "lr", "gj", "bv", "td", "gt", "kt", "wo", "wu", "hg"];
const SOUNDS: [&str; 2] = ["argoniks", "argoneks"];
const CALLS: &[&str] = &["hey", "hay", "hi", "he", "they", "the", "a", "hee", "hei", "eh", "ay", "here", "heh", "ok", "okay", "hate", "hair", "take"];
/// So far off it may be.
const OFF: f64 = 2.1;

fn key(word: &str) -> String {
    let mut w: String = word.to_lowercase().chars().filter(char::is_ascii_lowercase).collect();
    for (a, b) in LIKE { w = w.replace(a, b); }
    // an e at the end is not heard
    let s = w.ends_with('s'); let stem = if s { &w[..w.len() - 1] } else { &w[..] };
    if stem.len() > 2 && stem.ends_with('e') { w = format!("{}{}", &stem[..stem.len() - 1], if s { "s" } else { "" }); }
    let mut out = String::new();
    for c in w.chars() { if !out.ends_with(c) { out.push(c); } }
    out
}
fn vowel(c: u8) -> bool { b"aeiou".contains(&c) }
fn gap(c: u8) -> f64 { if vowel(c) { 0.35 } else if b"hrw".contains(&c) { 0.5 } else { 0.9 } }
fn swap(a: u8, b: u8) -> f64 {
    if a == b { 0. } else if vowel(a) && vowel(b) { 0.25 } else if NEAR.iter().any(|p| { let p = p.as_bytes(); p == [a, b] || p == [b, a] }) { 0.5 } else { 1. }
}
fn far(s: &str, t: &str) -> f64 {
    let t = t.as_bytes(); let mut row = vec![0.]; let mut sum = 0.;
    for &c in t { sum += gap(c); row.push(sum); }
    for &a in s.as_bytes() {
        let mut new = vec![row[0] + gap(a)]; let mut left = new[0];
        for (j, &b) in t.iter().enumerate() { left = (row[j] + swap(a, b)).min(row[j + 1] + gap(a)).min(left + gap(b)); new.push(left); }
        row = new;
    }
    sum = row.last().copied().unwrap_or(sum); sum
}

/// What is said after the name, or everything. Only its end may be left of it.
pub fn rest(text: &str) -> String {
    let words: Vec<_> = regex!(r"[^\W\d_][\w']*").find_iter(text).flatten().take(6).collect(); let mut best = (99., 0);
    // words that sound like it
    if !regex!(r"(?i)^\W*\w+\W+(?:organi[sz]\w*|are the|are your?|alexa|google|siri)\b").is_match(text).unwrap_or(false) {
        for first in [0, 1] {
            let call = first == 1 && words.first().is_some_and(|w| CALLS.contains(&w.as_str().to_lowercase().as_str()));
            if first == 1 && !call { continue; }
            for n in 1..5 {
                if first + n > words.len() { break; }
                let k: String = words[first..first + n].iter().map(|w| key(w.as_str())).collect();
                let off = SOUNDS.iter().map(|s| far(&k, s)).fold(99., f64::min) + if call { 0. } else { 0.8 };
                if off < best.0 { best = (off, first + n); }
            }
        }
    }
    let text = if best.0 <= OFF && best.1 > 0 { text[words[best.1 - 1].end()..].trim_start_matches([' ', ',', '.', '!', '?', ';', ':', '-']) } else { text };
    regex!(r"(?i)^\W*(?:nix|nicks?|nics?|onyx|ix|x)\b\W*").try_replacen(text, 0, "").map(|t| t.into_owned()).unwrap_or_else(|_| text.into())
}
