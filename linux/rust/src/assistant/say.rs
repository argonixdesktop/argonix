// Turns what the assistant writes into what its voice reads
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// espeak-ng says a word by the rules of English, which are wrong for most names: "Worcester" had three syllables. What it should say instead goes
// into the text as [[sounds]], in its own letters, so that the melody of the sentence stays. The sounds come from what the person
// taught it, from the list here, and from argonix-names.txt, which is made of the dictionary of Misaki (Apache 2.0)
use super::words::{Found, alike, common, has, regex, replace};
use fancy_regex::{Regex, escape};
use std::collections::{BTreeMap, HashMap};
use std::sync::LazyLock;

/// Words of the person in small letters, and their sounds in IPA.
pub type Taught = BTreeMap<String, String>;

/// What no dictionary has, or has otherwise than people there say it.
const OWN: &[(&str, &str)] = &[
    ("yosemite", "joʊsˈɛmɪɾi"), ("tijuana", "tiːwˈɑːnə"), ("oaxaca", "wəhˈɑːkə"), ("sonora", "sənˈɔːɹə"), ("mojave", "moʊhˈɑːvi"), ("louisville", "lˈuːivˌɪl"), ("worcester", "wˈʊstɚ"), ("boise", "bˈɔɪsi"), ("spokane", "spoʊkˈæn"),
    ("puyallup", "pjuːˈæləp"), ("sequim", "skwˈɪm"), ("schuylkill", "skˈuːkəl"), ("natchitoches", "nˈækətɪʃ"), ("nguyen", "wˈɪn"), ("siobhan", "ʃɪvˈɔːn"), ("saoirse", "sˈɜːʃə"), ("jalapeño", "hˌɑːləpˈeɪnjoʊ"),
    ("jalapeno", "hˌɑːləpˈeɪnjoʊ"), ("oregon", "ˈɔːɹɪɡən"), ("nvidia", "ɛnvˈɪdiə"), ("linux", "lˈɪnəks"), ("wayland", "wˈeɪlənd"), ("nginx", "ˈɛndʒɪn ˈɛks"), ("qwen", "kwˈɛn"), ("gitea", "ɡɪtˈiː"), ("argonix", "ˈɑːɹɡənɪks"),
    ("ubuntu", "uːbˈuːntuː"), ("debian", "dˈɛbiən"), ("sqlite", "ˈɛskjuːɛl lˈaɪt"), ("postgresql", "pˈoʊstɡɹɛs kjuː ˈɛl"), ("sudo", "sˈuːduː"), ("kubernetes", "kˌuːbɚnˈɛɾiːz"), ("anthropic", "ænθɹˈɑːpɪk"), ("ryzen", "ɹˈaɪzən"),
    ("asus", "eɪsˈuːs"), ("huawei", "wˈɑːweɪ"), ("xiaomi", "ʃˈaʊmiː"),
];
const PHRASES: &[(&str, &str)] = &[
    ("saint louis", "sˈeɪnt lˈuːɪs"), ("las cruces", "lɑːs kɹˈuːsəs"), ("des moines", "dəmˈɔɪn"), ("terre haute", "tˌɛɹə hˈoʊt"), ("baton rouge", "bˌætən ɹˈuːʒ"),
];
const STATES: &[(&str, &str)] = &[
    ("AL", "Alabama"), ("AK", "Alaska"), ("AZ", "Arizona"), ("AR", "Arkansas"), ("CA", "California"), ("CO", "Colorado"), ("CT", "Connecticut"), ("DE", "Delaware"), ("DC", "D C"), ("FL", "Florida"), ("GA", "Georgia"),
    ("HI", "Hawaii"), ("ID", "Idaho"), ("IL", "Illinois"), ("IN", "Indiana"), ("IA", "Iowa"), ("KS", "Kansas"), ("KY", "Kentucky"), ("LA", "Louisiana"), ("ME", "Maine"), ("MD", "Maryland"), ("MA", "Massachusetts"),
    ("MI", "Michigan"), ("MN", "Minnesota"), ("MS", "Mississippi"), ("MO", "Missouri"), ("MT", "Montana"), ("NE", "Nebraska"), ("NV", "Nevada"), ("NH", "New Hampshire"), ("NJ", "New Jersey"), ("NM", "New Mexico"),
    ("NY", "New York"), ("NC", "North Carolina"), ("ND", "North Dakota"), ("OH", "Ohio"), ("OK", "Oklahoma"), ("OR", "Oregon"), ("PA", "Pennsylvania"), ("RI", "Rhode Island"), ("SC", "South Carolina"), ("SD", "South Dakota"),
    ("TN", "Tennessee"), ("TX", "Texas"), ("UT", "Utah"), ("VT", "Vermont"), ("VA", "Virginia"), ("WA", "Washington"), ("WV", "West Virginia"), ("WI", "Wisconsin"), ("WY", "Wyoming"),
];
/// These are words or something else too, and need a comma or a postal code to be a state.
const ALSO: &[&str] = &["AL", "AK", "CO", "DC", "DE", "HI", "ID", "IL", "IN", "LA", "MA", "MD", "ME", "MI", "MO", "MS", "MT", "NE", "OH", "OK", "OR", "PA", "SC", "SD", "VA"];
const MONTHS: &[(&str, &str)] = &[
    ("Jan", "January"), ("Feb", "February"), ("Mar", "March"), ("Apr", "April"), ("Jun", "June"), ("Jul", "July"), ("Aug", "August"), ("Sep", "September"), ("Sept", "September"), ("Oct", "October"), ("Nov", "November"),
    ("Dec", "December"),
];
const DAYS: &[(&str, &str)] = &[
    ("Mon", "Monday"), ("Tue", "Tuesday"), ("Tues", "Tuesday"), ("Wed", "Wednesday"), ("Thu", "Thursday"), ("Thur", "Thursday"), ("Thurs", "Thursday"), ("Fri", "Friday"), ("Sat", "Saturday"), ("Sun", "Sunday"),
];
const ROADS: &[(&str, &str)] = &[
    ("St", "Street"), ("Ave", "Avenue"), ("Blvd", "Boulevard"), ("Rd", "Road"), ("Dr", "Drive"), ("Ln", "Lane"), ("Hwy", "Highway"), ("Pkwy", "Parkway"), ("Ct", "Court"), ("Pl", "Place"),
];
const TITLES: &[(&str, &str)] = &[
    ("Dr", "Doctor"), ("St", "Saint"), ("Mr", "Mister"), ("Mrs", "Missus"), ("Ms", "Miz"), ("Prof", "Professor"), ("Mt", "Mount"), ("Ft", "Fort"),
];
const UNITS: &[(&str, &str)] = &[
    ("TB", "terabytes"), ("GB", "gigabytes"), ("MB", "megabytes"), ("KB", "kilobytes"), ("kB", "kilobytes"), ("GHz", "gigahertz"), ("MHz", "megahertz"), ("kHz", "kilohertz"), ("Hz", "hertz"), ("ms", "milliseconds"),
    ("kWh", "kilowatt hours"), ("kW", "kilowatts"), ("Mbps", "megabits per second"), ("Gbps", "gigabits per second"), ("mph", "miles per hour"), ("km/h", "kilometers per hour"), ("km", "kilometers"), ("cm", "centimeters"),
    ("mm", "millimeters"), ("kg", "kilograms"), ("lbs", "pounds"), ("lb", "pounds"), ("oz", "ounces"), ("ft", "feet"),
];
const FULL: &[&str] = &["January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"];

fn of<'a>(list: &'a [(&str, &str)], key: &str) -> Option<&'a str> { list.iter().find(|p| p.0 == key).map(|p| p.1) }
fn any_of<'a>(words: impl Iterator<Item = &'a str>) -> String { let mut w: Vec<_> = words.collect(); w.sort_by_key(|x| std::cmp::Reverse(x.len())); w.iter().map(|x| escape(x)).collect::<Vec<_>>().join("|") }

fn money(m: &Found) -> String {
    let (d, part) = (m[2].replace(',', ""), m.get(3).map(|x| x.as_str())); let (unit, cent) = match &m[1] { "$" => ("dollar", "cent"), "€" => ("euro", "cent"), _ => ("pound", "penny") };
    if let Some(big) = m.get(4) { return format!("{d}{} {} {unit}s", part.map(|p| format!(".{p}")).unwrap_or_default(), big.as_str()); }
    let c: u32 = format!("{:0<2}", part.unwrap_or("0")).parse().unwrap_or(0); let d = d.trim_start_matches('0'); let d = if d.is_empty() { "0" } else { d };
    let many = |n: &str, w: &str| format!("{n} {}", if n == "1" { w.to_string() } else if w == "penny" { "pence".into() } else { format!("{w}s") });
    let mut out = vec![];
    if d != "0" || c == 0 { out.push(many(d, unit)); }
    if c > 0 { out.push(many(&c.to_string(), cent)); }
    out.join(" and ")
}
fn date(month: &str, day: &str, year: &str) -> Option<String> {
    let (m, d): (usize, usize) = (month.parse().ok()?, day.parse().ok()?);
    ((1..=12).contains(&m) && (1..=31).contains(&d)).then(|| format!("{} {d}, {year}", FULL[m - 1]))
}
fn phone(m: &Found) -> String {
    m.iter().skip(1).flatten().map(|p| p.as_str().chars().map(String::from).collect::<Vec<_>>().join(" ")).collect::<Vec<_>>().join(", ")
}
fn unit(m: &Found) -> String {
    let w = of(UNITS, &m[2]).unwrap_or("");
    if &m[1] != "1" || w.ends_with("hertz") { return format!("{} {w}", &m[1]); }
    if w == "feet" { return "1 foot".into(); }
    let (a, b) = w.split_once(" per ").map_or((w, String::new()), |(a, b)| (a, format!(" per {b}")));
    format!("1 {}{b}", a.strip_suffix('s').unwrap_or(a))
}

enum By { Text(&'static str), Way(fn(&Found) -> String) }
static SAID: LazyLock<Vec<(Regex, By)>> = LazyLock::new(|| {
    use By::{Text, Way};
    let name = r"(?:[A-Z][a-z][\w.'’-]+|[A-Z][a-z]+)"; let keys = |l: &'static [(&str, &str)]| any_of(l.iter().map(|p| p.0));
    let (units, states, months, days, roads) = (keys(UNITS), keys(STATES), keys(MONTHS), keys(DAYS), keys(ROADS));
    let sure = any_of(STATES.iter().map(|p| p.0).filter(|s| !ALSO.contains(s))); let full = any_of(FULL.iter().copied());
    let state = |m: &Found| format!("{}, {}", &m[1], of(STATES, &m[2]).unwrap_or("")); let road = |m: &Found| format!("{}{}", &m[1], of(ROADS, &m[2]).unwrap_or(""));
    let month = |m: &Found| of(MONTHS, &m[1]).unwrap_or("").to_string();
    let all: Vec<(String, By)> = vec![
        (r"(?s)```.*?(```|\z)".into(), Text(" ")), (r"!?\[([^\]]*)\]\([^)]*\)".into(), Text("${1}")), (r"https?://(?:www\.)?([^\s/)]+)\S*".into(), Text("${1}")),
        (r"^\s{0,3}#+\s*".into(), Text("")), (r"^\s*(?:[-*•]|\d+[.)])\s+".into(), Text("")), (r"[*_`~|]+".into(), Text("")),
        (r"([$€£])\s?(\d[\d,]*)(?:\.(\d{1,2}))?(?:\s(million|billion|trillion))?\b".into(), Way(money)),
        (r"(?<![\w-])(?:\+?1[ .-])?\(?(\d{3})\)?[ .-](\d{3})[.-](\d{4})\b(?!-)".into(), Way(phone)), (r"(?<![\w-])(\d{3})-(\d{4})\b(?!-)".into(), Way(phone)),
        (r"\b(\d{1,2})/(\d{1,2})/(\d{4})\b".into(), Way(|m| date(&m[1], &m[2], &m[3]).unwrap_or_else(|| m[0].into()))),
        (r"\b(\d{4})-(\d\d)-(\d\d)\b".into(), Way(|m| date(&m[2], &m[3], &m[1]).unwrap_or_else(|| m[0].into()))),
        (r"\bI-(\d{1,3})\b".into(), Text("I ${1}")), (r"\b(\d+)\s*(?:–|-|—)\s*(\d+)\b(?![-–])".into(), Text("${1} to ${2}")), (r"(-?\d)\s*°\s*[FC]\b".into(), Text("${1} degrees")), (r"(\d)\s*°".into(), Text("${1} degrees")),
        (r"(?<![\w.])-(\d)".into(), Text("minus ${1}")), (r"(\d)\s*%".into(), Text("${1} percent")),
        (format!(r"(?<![\d.,])(\d[\d.,]*)\s?({units})\b(?!/)"), Way(unit)), (r"\bmph\b".into(), Text("miles per hour")),
        (r"\be\.g\.".into(), Text("for example")), (r"\bi\.e\.".into(), Text("that is")), (r"\betc\.".into(), Text("and so on")), (r"\s&\s".into(), Text(" and ")),
        (format!(r"(?<=[a-z]),? ({states})(?= \d{{5}}\b)"), Way(|m| format!(", {}", of(STATES, &m[1]).unwrap_or("")))),
        (format!(r"\b((?!Yes|Hey|Sure|Well|Now){name}\w), ({states})\b(?!['’])"), Way(state)), (format!(r"\b({name}) ({sure})\b(?!['’])"), Way(state)),
        (format!(r"\b({months})\b\.?(?= \d)"), Way(month)), (format!(r"(?<=\d )({months})\b\.?"), Way(month)),
        (format!(r"\b({days})\b\.?(?=,? (?:\d|{full})|, )"), Way(|m| of(DAYS, &m[1]).unwrap_or("").into())),
        (format!(r"(?<=\d )((?:[NSEW]\.? )?(?:{name} ){{1,3}})({roads})\b\.?"), Way(road)), (format!(r"\b((?:{name} ){{1,3}})(Ave|Blvd|Rd|Hwy|Pkwy)\b\.?"), Way(road)),
        (r"\b(Dr|St|Mr|Mrs|Ms|Prof|Mt|Ft)\. ?(?=[A-Z])".into(), Way(|m| format!("{} ", of(TITLES, &m[1]).unwrap_or("")))),
        (r"(\d{1,2}):00\b(?!:)".into(), Text("${1} o'clock")), (r"o'clock\s*([AaPp])\.?[Mm]\b\.?".into(), Text("${1} M")), (r"\b([AaPp])\.?[Mm]\b\.?".into(), Way(|m| format!("{} M", m[1].to_uppercase()))),
    ];
    all.into_iter().map(|(p, by)| (Regex::new(&format!("(?m){p}")).expect("a good pattern"), by)).collect()
});
/// Without what only the eye reads.
pub fn plain(text: &str) -> String {
    let mut t = text.to_string();
    for (r, by) in SAID.iter() { t = match by { By::Text(b) => replace(r, &t, b), By::Way(f) => r.try_replacen(&t, 0, |m: &Found| f(m)).map(|x| x.into_owned()).unwrap_or(t) }; }
    super::one_line(&replace(regex!(r#"[^\w\s.,;:!?'’"()/+=-]"#), &t, " "))
}

// --- sounds, from IPA to the letters espeak-ng has for them in American English

/// The letters espeak-ng has for the sounds of American English, long ones first.
const LETTERS: &[(&str, &str)] = &[
    ("ɜːɹ", "3:"), ("tʃ", "tS"), ("dʒ", "dZ"), ("eɪ", "eI"), ("oʊ", "oU"), ("aɪ", "aI"), ("aʊ", "aU"), ("ɔɪ", "OI"), ("iː", "i:"), ("uː", "u:"), ("ɑː", "A:"), ("ɔː", "O:"), ("ɜɹ", "3:"), ("ɜː", "3:"), ("ɝ", "3:"), ("ɚ", "3"),
    ("ə", "@"), ("ɐ", "a#"), ("ɛ", "E"), ("æ", "a"), ("ɪ", "I"), ("ᵻ", "I#"), ("ʌ", "V"), ("ʊ", "U"), ("ɑ", "A:"), ("ɒ", "A:"), ("ɔ", "O:"), ("ɜ", "3:"), ("i", "i"), ("u", "u:"), ("e", "eI"), ("o", "oU"), ("a", "A:"), ("ʃ", "S"),
    ("ʒ", "Z"), ("θ", "T"), ("ð", "D"), ("ŋ", "N"), ("ɡ", "g"), ("ɹ", "r-"), ("r", "r-"), ("ɾ", "t#"), ("ʔ", "t"), ("ɫ", "l"), ("ˈ", "'"), ("ˌ", ","), ("b", "b"), ("d", "d"), ("f", "f"), ("g", "g"), ("h", "h"), ("j", "j"),
    ("k", "k"), ("l", "l"), ("m", "m"), ("n", "n"), ("p", "p"), ("s", "s"), ("t", "t"), ("v", "v"), ("w", "w"), ("z", "z"),
];
const VOWEL: &str = "aeiouæɑɒɐɔəɚɛɜɝɪᵻʊʌ";
/// None when there is something else in it.
pub fn letters(ipa: &str) -> Option<String> {
    let t: String = ipa.trim().trim_matches(['/', '[', ']']).replace('\'', "ˈ").chars().filter(|c| !matches!(c, '.' | '\u{361}' | '-')).collect();
    let t = replace(regex!("əɹ(?![aeiouæɑɒɐɔəɚɛɜɝɪᵻʊʌˈˌ])"), &t, "ɚ"); let mut rest = &t[..]; let mut out = String::new();
    while !rest.is_empty() {
        if let Some(r) = rest.strip_prefix(' ') { out += "||"; rest = r; continue; }
        let &(k, l) = LETTERS.iter().find(|p| rest.starts_with(p.0))?;
        // two vowels are not one that is written with both
        if l.starts_with(['@', '3']) && out.ends_with(['U', 'I', 'i', 'e', 'a', 'A', 'O']) { out.push('|'); }
        out += l; rest = &rest[k.len()..];
    }
    (t.chars().any(|c| VOWEL.contains(c)) && t.chars().count() <= 60).then_some(out)
}

static NAMES: LazyLock<HashMap<String, String>> = LazyLock::new(|| {
    let t = std::fs::read_to_string(super::HERE.join("argonix-names.txt")).unwrap_or_default();
    t.lines().filter(|l| !l.starts_with('#')).filter_map(|l| l.split_once(' ')).map(|(a, b)| (a.into(), b.into())).collect()
});
fn upper(w: &str) -> bool { w.starts_with(char::is_uppercase) }
fn capital(w: &str) -> String { let mut c = w.chars(); c.next().map_or(String::new(), |f| f.to_uppercase().chain(c.flat_map(char::to_lowercase)).collect()) }

pub fn aloud(text: &str, taught: &Taught) -> String {
    let mut text = plain(text);
    let one = |w: &str| -> Option<(String, String)> {
        let low = w.to_lowercase();
        let s = taught.get(&low).map(String::as_str).filter(|s| !s.is_empty()).or_else(|| of(OWN, &low))
            .or_else(|| if !upper(w) { None } else { NAMES.get(w).or_else(|| if w.chars().count() > 4 && !w.chars().any(char::is_lowercase) { NAMES.get(&capital(w)) } else { None }).map(String::as_str) })?;
        Some((s.to_string(), letters(s)?))
    };
    // names of several words first
    let mut whole: Vec<(&str, &str)> = PHRASES.iter().copied().filter(|p| !taught.contains_key(p.0)).chain(taught.iter().map(|(a, b)| (&a[..], &b[..]))).filter(|p| p.0.contains(' ')).collect(); whole.sort_by_key(|p| std::cmp::Reverse(p.0.chars().count()));
    for (w, s) in whole {
        if !text.to_lowercase().contains(w) { continue; }
        if let (Some(l), Ok(r)) = (letters(s), Regex::new(&format!(r"(?i)(?<![\w\[]){}(?!\w)", escape(w)))) { text = r.try_replacen(&text, 0, |_: &Found| format!("[[{l}]]")).map(|t| t.into_owned()).unwrap_or(text); }
    }
    let said = |t: &str| regex!(r"([^\W\d_]+)(['’]s\b)?").try_replacen(t, 0, |m: &Found| {
        let Some((ipa, l)) = one(&m[1]) else { return m[0].to_string() };
        if m.get(2).is_none() { return format!("[[{l}]]"); }
        let end = if has(regex!(r"(?:[szʃʒ]|tʃ|dʒ)$"), &ipa) { "ɪz" } else if ipa.ends_with(['p', 't', 'k', 'f', 'θ']) { "s" } else { "z" };
        letters(&(ipa + end)).map_or_else(|| m[0].to_string(), |l| format!("[[{l}]]"))
    }).map(|t| t.into_owned()).unwrap_or_else(|_| t.into());
    let mut out = String::new(); let mut rest = &text[..];
    while let Some(i) = rest.find("[[") { let Some(j) = rest[i..].find("]]") else { break }; out += &said(&rest[..i]); out += &rest[i..i + j + 2]; rest = &rest[i + j + 2..]; }
    out + &said(rest)
}

// --- for voices that read text and take no sounds: the same words as somebody would spell them out

const SPELLED: &[(&str, &str)] = &[
    ("nguyen", "Win"), ("siobhan", "Shivawn"), ("saoirse", "Sersha"), ("qwen", "Kwen"), ("gitea", "Git-tee"), ("nginx", "Engine X"), ("sequim", "Skwim"), ("natchitoches", "Nackatish"), ("schuylkill", "Skoo-kull"),
    ("sqlite", "S Q Lite"),
];
const HEARD: &[(&str, &str)] = &[
    ("tʃ", "ch"), ("dʒ", "j"), ("eɪ", "ay"), ("oʊ", "oh"), ("aɪ", "eye"), ("aʊ", "ow"), ("ɔɪ", "oy"), ("iː", "ee"), ("uː", "oo"), ("ɑː", "ah"), ("ɔː", "aw"), ("ɜː", "ur"), ("ɚ", "er"), ("ə", "uh"), ("ɐ", "uh"), ("ɛ", "e"),
    ("æ", "a"), ("ɪ", "i"), ("ᵻ", "i"), ("ʌ", "uh"), ("ʊ", "oo"), ("ɑ", "ah"), ("ɔ", "aw"), ("i", "ee"), ("u", "oo"), ("ʃ", "sh"), ("ʒ", "zh"), ("θ", "th"), ("ð", "th"), ("ŋ", "ng"), ("ɡ", "g"), ("ɹ", "r"), ("ɾ", "t"), ("ʔ", "t"),
    ("ɫ", "l"), ("j", "y"), ("ː", ""), ("ˌ", ""), ("ˈ", ""),
];
fn spell(ipa: &str) -> String {
    let mut t = ipa.to_string();
    for &(a, b) in HEARD {
        // what is done stands in large letters and is not taken again
        let by = if a.chars().count() > 1 || matches!(a, "j" | "i" | "u") { b.to_uppercase() } else { b.into() };
        t = if a != "j" { t.replace(a, &by) } else { let last = t.ends_with('j'); let cut = if last { &t[..t.len() - 1] } else { &t[..] }; cut.replace('j', &by) + if last { "j" } else { "" } };
    }
    capital(&t)
}
pub fn written(text: &str, taught: &Taught) -> String {
    let mut t = replace(regex!(r"\b([AP]) M\b"), &plain(text), "${1}M"); let mut words: Vec<_> = taught.iter().collect(); words.sort_by_key(|p| std::cmp::Reverse(p.0.chars().count()));
    for (w, ipa) in words {
        if let Ok(r) = Regex::new(&format!(r"(?i)(?<!\w){}(?!\w)", escape(w))) { t = r.try_replacen(&t, 0, |_: &Found| spell(ipa)).map(|x| x.into_owned()).unwrap_or(t); }
    }
    regex!(r"[^\W\d_]+").try_replacen(&t, 0, |m: &Found| if upper(&m[0]) || &m[0] == "nginx" { of(SPELLED, &m[0].to_lowercase()).unwrap_or(&m[0]).to_string() } else { m[0].to_string() }).map(|x| x.into_owned()).unwrap_or_else(|_| t.clone())
}

// --- somebody talks while it speaks: the microphone hears both, and what is not its own is theirs

const BEGIN: &[&str] = &["add", "also", "are", "call", "can", "change", "could", "delete", "did", "do", "does", "forget", "give", "how", "how's", "is", "let's", "make", "move", "never", "no", "open", "play", "please", "send", "set", "show", "skip", "tell", "turn", "what", "what's", "when", "when's", "where's", "which", "who", "who's", "why", "will", "would"];
const NUMBERS: &[&str] = &["cents", "degrees", "dollars", "eight", "eighteen", "eighty", "eleven", "fifteen", "fifty", "five", "forty", "four", "fourteen", "hundred", "nine", "nineteen", "ninety", "oh", "one", "percent", "seven", "seventeen", "seventy", "six", "sixteen", "sixty", "ten", "thirteen", "thirty", "thousand", "three", "twelve", "twenty", "two", "zero"];
fn tokens(t: &str) -> Vec<(usize, String)> { regex!(r"[^\W_][\w'’]*").find_iter(t).flatten().map(|m| (m.start(), m.as_str().to_lowercase().replace('’', "'"))).collect() }
#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Theirs { Stop, Wait, Words }
/// Words that are not its own: what they are, and how far into what was heard they begin.
/// own: what it says about now. The ears get some of its words wrong too, so single other words mean nothing.
pub fn theirs(heard: &str, own: &str) -> Option<(Theirs, f64)> {
    let (h, o) = (tokens(heard), tokens(own).into_iter().map(|t| t.1).collect::<Vec<_>>()); if h.is_empty() { return None; }
    let w: Vec<String> = h.iter().map(|t| t.1.clone()).collect(); let stem = |w: &str| super::head(w, 4).to_string(); let long = |w: &str, n| w.chars().count() > n;
    let stems: Vec<String> = o.iter().map(|w| stem(w)).collect(); let mut same = vec![false; w.len()];
    for (a, _, n) in common(&w, &o) {
        // a small word alone between others is no proof that it was its own
        if n > 1 || long(&w[a], 3) || w.len() < 3 { same[a..a + n].fill(true); }
    }
    // numbers are written in other ways than they were given
    for (s, w) in same.iter_mut().zip(&w) { *s |= w.chars().all(char::is_numeric) || NUMBERS.contains(&&w[..]) || long(w, 4) && stems.contains(&stem(w)); }
    let said = o.join(" "); let far = |at: usize| at as f64 / heard.len() as f64;
    let stop = regex!(r"(?i)\b(?:stop|stop it|be quiet|quiet|shut up|enough|that's enough|never ?mind|cancel that|stop talking|okay stop)\b"); let wait = regex!(r"(?i)\b(?:wait|hold on|hang on|actually|excuse me|one second|just a second|argonix)\b");
    for (r, kind) in [(stop, Theirs::Stop), (wait, Theirs::Wait)] {
        for m in r.find_iter(heard).flatten() {
            let its = h.iter().zip(&same).any(|(t, s)| *s && (m.start()..m.end()).contains(&t.0));
            if !its && !Regex::new(&format!(r"\b{}\b", escape(&m.as_str().to_lowercase()))).is_ok_and(|r| has(&r, &said)) { return Some((kind, far(m.start()))); }
        }
    }
    // its own words that were misheard look like them, and rarely begin as a question or a wish does
    let like = |w: &str| o.iter().any(|x| alike(w, x) >= 0.6);
    for i in 0..w.len().saturating_sub(2) {
        let (x, n, then) = (&w[i], &w[i + 1], &w[i + 2]);
        if BEGIN.contains(&&x[..]) && !same[i] && !o.contains(x) && !said.contains(&format!("{x} {n}")) && !said.contains(&format!("{n} {then}")) && (o.contains(n) || !like(n)) { return Some((Theirs::Words, far(h[i].0))); }
    }
    None
}
