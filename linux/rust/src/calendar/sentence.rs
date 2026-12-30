// "Lunch with Anna tomorrow 12-1pm at Luna" made into an event
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::ical::{DAY, local, weekday};
use fancy_regex::{Captures, Regex};
use jiff::{SignedDuration, civil::{Date, DateTime}};
use serde_json::{Value, json};
use std::sync::LazyLock;

#[derive(Debug, PartialEq)]
pub struct Meant { pub title: String, pub place: String, pub start: i64, pub end: i64, pub allday: bool, pub repeat: Value }
impl Meant { pub fn json(&self) -> Value { json!({"title": self.title, "location": self.place, "start": self.start, "end": self.end, "allday": self.allday, "repeat": self.repeat}) } }

const MONTHS: [&str; 12] = ["jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"];
const WEEK: [&str; 7] = ["mon", "tue", "wed", "thu", "fri", "sat", "sun"];
struct Patterns { every: Regex, days: [Regex; 6], weekday: Regex, tonight: Regex, range: Regex, at: Regex, alone: Regex, long: Regex, tail: Regex, place: Regex }
static P: LazyLock<Patterns> = LazyLock::new(|| {
    let re = |p: &str| Regex::new(&format!("(?i){p}")).expect("fixed");
    let names = "mon(?:day)?|tue(?:sday)?|wed(?:nesday)?|thu(?:rsday)?|fri(?:day)?|sat(?:urday)?|sun(?:day)?|tues|thur|thurs";
    let month = "(jan(?:uary)?|feb(?:ruary)?|mar(?:ch)?|apr(?:il)?|may|june?|july?|aug(?:ust)?|sept?(?:ember)?|oct(?:ober)?|nov(?:ember)?|dec(?:ember)?)";
    let clock = |more: &str| format!(r"(noon|midnight|\d{{1,2}}(?::\d{{2}}|(?=\s*[ap]\.?m){more}))(?:\s*([ap])\.?m\.?)?"); let (any, clear) = (clock(r"|\b"), clock(""));
    Patterns {
        every: re(&format!(r"\bevery\s+(day|week|month|year|weekday|{names})s?\b")),
        days: [r"\b(?:on\s+)?(\d{4})-(\d\d)-(\d\d)\b".to_string(), format!(r"\b(?:on\s+)?{month}\.?\s+(\d{{1,2}})(?:st|nd|rd|th)?\b(?!:)(?:,?\s+(\d{{4}})\b)?"), format!(r"\b(?:on\s+)?(?:the\s+)?(\d{{1,2}})(?:st|nd|rd|th|\.)?\s+(?:of\s+)?{month}\b(?:,?\s+(\d{{4}})\b)?"),
               r"\b(?:on\s+)?(\d{1,2})/(\d{1,2})(?:/(\d{2,4}))?\b".into(), r"\bday after tomorrow\b".into(), r"\b(today|tomorrow)\b".into()].map(|p| re(&p)),
        weekday: re(&format!(r"\b(?:on\s+)?(next\s+|this\s+)?({names})\b")), tonight: re(r"\btonight\b"), range: re(&format!(r"(?:\b(?:at|from)\s+|@\s*)?\b{any}\s*(?:-|–|—|\bto\b|\buntil\b|\btill\b)\s*{any}")),
        at: re(&format!(r"(?:\bat\s+|@\s*){any}(?![\w/])")), alone: re(&format!(r"\b{clear}(?![\w/])")), long: re(r"\bfor\s+(\d{1,4}(?:\.\d+)?|half an?|an?)\s*(minutes?|mins?|m|hours?|hrs?|h)\b"),
        tail: re(r"\s+(?:on|at|from|this|next|for)$"), place: re(r"\s+(?:at|@)\s+(?=\S)(.+)$"),
    }
});
fn get(m: &Captures<str>, i: usize) -> String { m.get(i).map_or(String::new(), |g| g.as_str().to_lowercase()) }
/// Finds it and takes it out of the sentence.
fn cut(rest: &mut String, p: &Regex) -> Option<Vec<String>> { let (r, o) = { let m = p.captures(rest.as_str()).ok()??; (m.get(0)?.range(), (0..m.len()).map(|i| get(&m, i)).collect()) }; rest.replace_range(r, " "); Some(o) }
fn later(d: Date, n: i64) -> Date { d.saturating_add(SignedDuration::from_secs(n * DAY)) }

/// Hour and minute. `like` is the half of the day the other end of it is in.
fn clock(t: &str, half: &str, like: bool, tonight: bool) -> Option<(i8, i8)> {
    match t { "noon" => return Some((12, 0)), "midnight" => return Some((0, 0)), _ => {} }
    let (h, m) = t.split_once(':').unwrap_or((t, "0")); let (mut h, m): (i8, i8) = (h.parse().ok()?, m.parse().ok()?); if h > 23 || m > 59 { return None; }
    if !half.is_empty() && h <= 12 { h = h % 12 + if half == "p" { 12 } else { 0 }; } else if like && h < 12 { h += 12; }
    // "at 3" is hardly ever in the night
    else if half.is_empty() && !t.contains(':') && ((1..7).contains(&h) || tonight && h < 12) { h += 12; }
    Some((h, m))
}
pub fn understand(text: &str) -> Meant { understand_at(text, local().clock(crate::mail::now() as i64)) }
fn understand_at(text: &str, now: DateTime) -> Meant {
    let p = &*P; let today = now.date(); let wd = weekday(today); let mut rest = format!(" {} ", text.trim().chars().take(500).collect::<String>()); let (mut day, mut repeat): (Option<Date>, _) = (None, Value::Null);
    let which = |w: &str| WEEK.iter().position(|d| w.starts_with(d)).unwrap_or(0) as i64;
    if let Some(m) = cut(&mut rest, &p.every) {
        match &m[1][..] {
            "day" => repeat = json!({"freq": "daily"}), w @ ("week" | "month" | "year") => repeat = json!({"freq": format!("{w}ly")}),
            "weekday" => { repeat = json!({"freq": "weekly", "days": [0, 1, 2, 3, 4]}); day = Some(later(today, if wd > 4 { 7 - wd } else { 0 })); }
            w => { let i = which(w); repeat = json!({"freq": "weekly", "days": [i]}); day = Some(later(today, (i - wd).rem_euclid(7))); }
        }
    }
    let on = |y: Option<i16>, m: &str, d: &str| { let m = MONTHS.iter().position(|n| m.starts_with(n)).map_or_else(|| m.parse().ok(), |i| Some(i as i8 + 1))?; let x = Date::new(y.unwrap_or(now.year()), m, d.parse().ok()?).ok()?; if y.is_none() && x < later(today, -60) { Date::new(now.year() + 1, m, x.day()).ok() } else { Some(x) } };
    let year = |t: &str| t.parse::<i16>().ok();
    if let Some((i, m)) = (0..6).find_map(|i| Some((i, cut(&mut rest, &p.days[i])?))) {
        day = match i { 0 => on(year(&m[1]), &m[2], &m[3]), 1 => on(year(&m[3]), &m[1], &m[2]), 2 => on(year(&m[3]), &m[2], &m[1]), 3 => on(year(&m[3]).map(|y| y % 100 + 2000), &m[1], &m[2]), 4 => Some(later(today, 2)), _ => Some(later(today, i64::from(m[1] == "tomorrow"))) };
    } else if repeat.is_null() && let Some(m) = cut(&mut rest, &p.weekday) {
        let ahead = match (which(&m[2]) - wd).rem_euclid(7) { 0 => 7, n => n }; day = Some(later(today, ahead + if m[1].starts_with("next") && ahead < 7 - wd { 7 } else { 0 }));
    }
    let tonight = cut(&mut rest, &p.tonight).is_some(); if tonight { day = day.or(Some(today)); }
    let (mut a, mut b, mut took) = (None, None, None);
    if let Ok(Some(m)) = p.range.captures(rest.as_str()) {
        let (from, half, to, late) = (get(&m, 1), get(&m, 2), get(&m, 3), get(&m, 4)); b = clock(&to, &late, false, tonight); a = clock(&from, &half, half.is_empty() && late == "p", tonight);
        if let (Some(x), Some(y)) = (a, b) { if x > y && half.is_empty() && late == "p" && x.0 >= 12 { a = Some((x.0 - 12, x.1)); } took = m.get(0).map(|g| g.range()); }
    }
    if took.is_none() { b = None; let m = p.at.captures(rest.as_str()).ok().flatten().or_else(|| p.alone.captures(rest.as_str()).ok().flatten()); a = m.as_ref().and_then(|m| clock(&get(m, 1), &get(m, 2), false, tonight)); if a.is_some() { took = m.and_then(|m| m.get(0).map(|g| g.range())); } }
    if let Some(r) = took { rest.replace_range(r, " "); }
    let minutes = cut(&mut rest, &p.long).map_or(60, |m| { let n = match &m[1][..] { "a" | "an" => 1., "half a" | "half an" => 0.5, n => n.parse().unwrap_or(1.) }; (n * if m[2].starts_with('m') { 1. } else { 60. }) as i64 }).max(1);
    if a.is_none() && tonight { a = Some((19, 0)); }
    let title = rest.split_whitespace().collect::<Vec<_>>().join(" "); let title = title.trim_matches([' ', ',', ';', '.', '-']); let mut title = p.tail.replace(title, "").into_owned(); let mut place = String::new();
    if let Ok(Some((at, w))) = p.place.captures(title.as_str()).map(|m| m.and_then(|m| Some((m.get(0)?.start(), m.get(1)?.as_str().to_string())))) { place = w; title.truncate(at); }
    let day_or = day.unwrap_or(today); let (start, end) = if let Some((h, m)) = a {
        let mut s = day_or.at(h, m, 0, 0); if day.is_none() && s < now { s = later(today, 1).at(h, m, 0, 0); }
        let mut e = b.map_or_else(|| s.saturating_add(SignedDuration::from_secs(minutes * 60)), |(h, m)| s.date().at(h, m, 0, 0)); if e <= s { e = later(e.date(), 1).to_datetime(e.time()); } (s, e)
    } else { (day_or.at(0, 0, 0, 0), later(day_or, 1).at(0, 0, 0, 0)) };
    let z = local(); Meant { title: if title.is_empty() { "New Event".into() } else { title }, place, start: z.stamp(start), end: z.stamp(end), allday: a.is_none(), repeat }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn sentences() {
        // a Tuesday
        let now = DateTime::constant(2026, 12, 29, 15, 0, 0, 0); let z = local(); let is = |t: &str, title: &str, place: &str, a: (i16, i8, i8, i8, i8), b: (i16, i8, i8, i8, i8)| {
            let m = understand_at(t, now); let s = |x: (i16, i8, i8, i8, i8)| z.stamp(DateTime::constant(x.0, x.1, x.2, x.3, x.4, 0, 0)); assert_eq!((m.title.as_str(), m.place.as_str(), m.start, m.end), (title, place, s(a), s(b)), "{t}"); m };
        is("Lunch with Anna tomorrow 12-1pm at Luna", "Lunch with Anna", "Luna", (2026, 12, 30, 12, 0), (2026, 12, 30, 13, 0)); is("Dentist jan 5 at 3", "Dentist", "", (2027, 1, 5, 15, 0), (2027, 1, 5, 16, 0)); is("Party tonight", "Party", "", (2026, 12, 29, 19, 0), (2026, 12, 29, 20, 0));
        is("Call 11-1pm friday", "Call", "", (2027, 1, 1, 11, 0), (2027, 1, 1, 13, 0)); is("Run for half an hour 7:30", "Run", "", (2026, 12, 30, 7, 30), (2026, 12, 30, 8, 0)); is("Night shift 1/4 22:00 to 6:00", "Night shift", "", (2027, 1, 4, 22, 0), (2027, 1, 5, 6, 0));
        assert!(is("Rent the 1st of february", "Rent", "", (2027, 2, 1, 0, 0), (2027, 2, 2, 0, 0)).allday); assert_eq!(is("Gym every monday 6pm", "Gym", "", (2027, 1, 4, 18, 0), (2027, 1, 4, 19, 0)).repeat, json!({"freq": "weekly", "days": [0]}));
        is("", "New Event", "", (2026, 12, 29, 0, 0), (2026, 12, 30, 0, 0)); is("Buy 3 apples 2/30", "Buy 3 apples", "", (2026, 12, 29, 0, 0), (2026, 12, 30, 0, 0));
    }
}
