// Works with texts: patterns, the text of a web page, and how alike two texts are
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use std::collections::HashMap;
use std::hash::Hash;

/// What a pattern found in a text.
pub type Found<'t> = fancy_regex::Captures<'t, str>;

/// A pattern that is made once.
macro_rules! regex {
    ($p:expr) => {{ static R: std::sync::LazyLock<fancy_regex::Regex> = std::sync::LazyLock::new(|| fancy_regex::Regex::new($p).expect("a good pattern")); &*R }};
}
pub(crate) use regex;

/// Whether it is in there. One that is too much work is not.
pub fn has(r: &fancy_regex::Regex, text: &str) -> bool { r.is_match(text).unwrap_or(false) }
pub fn replace(r: &fancy_regex::Regex, text: &str, by: &str) -> String { r.try_replacen(text, 0, by).map(|t| t.into_owned()).unwrap_or_else(|_| text.into()) }

// --- alike

/// The parts two rows have in common, as (where in a, where in b, how many), in order. The way of Ratcliff and Obershelp
pub fn common<T: Eq + Hash>(a: &[T], b: &[T]) -> Vec<(usize, usize, usize)> {
    let mut at: HashMap<&T, Vec<usize>> = HashMap::new();
    for (i, x) in b.iter().enumerate() { at.entry(x).or_default().push(i); }
    let mut todo = vec![(0, a.len(), 0, b.len())]; let mut found = vec![];
    while let Some((a0, a1, b0, b1)) = todo.pop() {
        let (mut i, mut j, mut n) = (a0, b0, 0); let mut runs: HashMap<usize, usize> = HashMap::new();
        for (x, w) in a.iter().enumerate().take(a1).skip(a0) {
            let mut new = HashMap::new();
            for &y in at.get(w).into_iter().flatten().filter(|&&y| y >= b0 && y < b1) {
                let k = y.checked_sub(1).and_then(|p| runs.get(&p)).copied().unwrap_or(0) + 1; new.insert(y, k);
                if k > n { (i, j, n) = (x + 1 - k, y + 1 - k, k); }
            }
            runs = new;
        }
        if n > 0 { found.push((i, j, n)); todo.push((a0, i, b0, j)); todo.push((i + n, a1, j + n, b1)); }
    }
    found.sort_unstable(); let mut out: Vec<(usize, usize, usize)> = vec![];
    for (i, j, n) in found {
        match out.last_mut() { Some(l) if l.0 + l.2 == i && l.1 + l.2 == j => l.2 += n, _ => out.push((i, j, n)) }
    }
    out
}
/// From 0 to 1.
pub fn alike(a: &str, b: &str) -> f64 {
    let (a, b): (Vec<char>, Vec<char>) = (a.chars().collect(), b.chars().collect());
    if a.is_empty() && b.is_empty() { return 1.; }
    2. * common(&a, &b).iter().map(|m| m.2).sum::<usize>() as f64 / (a.len() + b.len()) as f64
}

// --- pages

const SIGNS: &str = "amp & lt < gt > quot \" apos ' nbsp \u{a0} copy © reg ® trade ™ hellip … ndash – mdash — lsquo ‘ rsquo ’ sbquo ‚ ldquo “ rdquo ” bdquo „ laquo « raquo » lsaquo ‹ rsaquo › bull • middot · sect § para ¶ deg ° plusmn ± times × divide ÷ minus − frac12 ½ frac14 ¼ frac34 ¾ sup1 ¹ sup2 ² sup3 ³ micro µ euro € pound £ yen ¥ cent ¢ curren ¤ iexcl ¡ iquest ¿ szlig ß \
agrave à aacute á acirc â atilde ã auml ä aring å aelig æ ccedil ç egrave è eacute é ecirc ê euml ë igrave ì iacute í icirc î iuml ï eth ð ntilde ñ ograve ò oacute ó ocirc ô otilde õ ouml ö oslash ø ugrave ù uacute ú ucirc û uuml ü yacute ý thorn þ yuml ÿ \
Agrave À Aacute Á Acirc Â Atilde Ã Auml Ä Aring Å AElig Æ Ccedil Ç Egrave È Eacute É Ecirc Ê Euml Ë Igrave Ì Iacute Í Icirc Î Iuml Ï ETH Ð Ntilde Ñ Ograve Ò Oacute Ó Ocirc Ô Otilde Õ Ouml Ö Oslash Ø Ugrave Ù Uacute Ú Ucirc Û Uuml Ü Yacute Ý THORN Þ OElig Œ oelig œ Scaron Š scaron š Yuml Ÿ fnof ƒ circ ˆ tilde ˜ \
larr ← uarr ↑ rarr → darr ↓ harr ↔ rArr ⇒ hArr ⇔ infin ∞ asymp ≈ ne ≠ equiv ≡ le ≤ ge ≥ sum ∑ prod ∏ radic √ int ∫ part ∂ nabla ∇ isin ∈ cap ∩ cup ∪ sub ⊂ sup ⊃ and ∧ or ∨ not ¬ forall ∀ exist ∃ empty ∅ ang ∠ there4 ∴ sim ∼ prime ′ Prime ″ permil ‰ dagger † Dagger ‡ loz ◊ check ✓ star ☆ hearts ♥ \
alpha α beta β gamma γ delta δ epsilon ε zeta ζ eta η theta θ iota ι kappa κ lambda λ mu μ nu ν xi ξ omicron ο pi π rho ρ sigma σ sigmaf ς tau τ upsilon υ phi φ chi χ psi ψ omega ω Gamma Γ Delta Δ Theta Θ Lambda Λ Xi Ξ Pi Π Sigma Σ Phi Φ Psi Ψ Omega Ω";
/// Turns &amp; and the like into the signs they stand for.
pub fn unescape(t: &str) -> String {
    static NAMES: std::sync::LazyLock<HashMap<&str, &str>> = std::sync::LazyLock::new(|| { let w: Vec<&str> = SIGNS.split(' ').collect(); w.as_chunks().0.iter().map(|&[a, b]| (a, b)).chain([("shy", "\u{ad}"), ("ensp", " "), ("emsp", " "), ("thinsp", " "), ("zwnj", "\u{200c}"), ("zwj", "\u{200d}")]).collect() });
    regex!(r"&(?:#(\d{1,8})|#[xX]([0-9a-fA-F]{1,6})|([A-Za-z][A-Za-z0-9]{1,30}));?").try_replacen(t, 0, |c: &Found| {
        let number = c.get(1).map(|m| m.as_str().parse()).or_else(|| c.get(2).map(|m| u32::from_str_radix(m.as_str(), 16)));
        match (number, c.get(3)) {
            (Some(n), _) => n.ok().filter(|&n| n != 0).and_then(char::from_u32).unwrap_or('\u{fffd}').to_string(),
            (_, Some(n)) if c[0].ends_with(';') || matches!(n.as_str(), "amp" | "lt" | "gt" | "quot" | "nbsp" | "copy") => NAMES.get(n.as_str()).map_or_else(|| c[0].to_string(), |s| (*s).to_string()),
            _ => c[0].to_string(),
        }
    }).map(|t| t.into_owned()).unwrap_or_else(|_| t.into())
}

/// The title and the text of a page.
pub fn page(html: &str) -> (String, String) {
    let (mut out, mut title, mut off, mut head) = (String::new(), String::new(), 0usize, false); let mut rest = html;
    let find = |t: &str, what: &str| t.as_bytes().windows(what.len()).position(|w| w.eq_ignore_ascii_case(what.as_bytes()));
    while !rest.is_empty() {
        let end = rest.find('<').unwrap_or(rest.len());
        if end > 0 { let t = unescape(&rest[..end]); if head { title += &t; } else if off == 0 { out += &t; } rest = &rest[end..]; continue; }
        if let Some(r) = rest.strip_prefix("<!--") { rest = r.find("-->").map_or("", |i| &r[i + 3..]); continue; }
        let (close, name) = (rest.starts_with("</"), &rest[if rest.starts_with("</") { 2 } else { 1 }..]);
        if !name.starts_with(|c: char| c.is_ascii_alphabetic() || !close && matches!(c, '!' | '?')) { if head { title.push('<'); } else if off == 0 { out.push('<'); } rest = &rest[1..]; continue; }
        let tag = name[..name.find(|c: char| c.is_whitespace() || matches!(c, '>' | '/')).unwrap_or(name.len())].to_ascii_lowercase();
        // a > inside of quotes ends no tag
        let mut quote = None;
        let stop = rest.char_indices().find(|&(_, c)| match quote { Some(q) => { if c == q { quote = None; } false } None => { if matches!(c, '"' | '\'') { quote = Some(c); } c == '>' } }).map(|(i, _)| i).or_else(|| rest.find('>'));
        let alone = stop.is_some_and(|i| rest[..i].ends_with('/')); rest = stop.map_or("", |i| &rest[i + 1..]);
        let hidden = matches!(&tag[..], "script" | "style" | "noscript" | "svg" | "nav" | "footer" | "template");
        if close { if hidden { off = off.saturating_sub(1); }
        if tag == "title" { head = false; } continue; }
        if matches!(&tag[..], "p" | "br" | "div" | "li" | "tr" | "h1" | "h2" | "h3" | "h4") { if head { title.push('\n') } else { out.push('\n') } }
        if alone { continue; }
        if hidden { off += 1; }
        if tag == "title" { head = off == 0; }
        // these hold no tags
        if matches!(&tag[..], "script" | "style") { rest = find(rest, &format!("</{tag}")).map_or("", |i| &rest[i..]); }
    }
    let t = replace(regex!(r"[ \t\r\x0c\x0b\u{a0}]+"), &out, " ");
    (title.trim().to_string(), replace(regex!(r"\s*\n\s*"), &t, "\n").trim().to_string())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn pages() {
        let (t, x) = page("<!DOCTYPE html><html><head><title>A &amp; B</title><style>p > a {x}</style><script>if (a<b) '</p>'</script></head><body><nav>menu</nav><h1>Hi</h1><p title=\"a>b\">one <b>two</b> &lt;3 &#8364;5<br/>next<!-- <p>no --><svg><text>x</text></svg></p> 1 < 2</body>");
        assert_eq!((t.as_str(), x.as_str()), ("A & B", "Hi\none two <3 €5\nnext 1 < 2"));
        assert_eq!(page("a<").1, "a<"); assert_eq!(page("<p").1, ""); assert_eq!(page("ü<ü>").1, "ü<ü>");
    }
    #[test]
    fn signs() { assert_eq!(unescape("a &amp;lt; &uuml;&#x41;&nope; &#0; &euro &amp"), "a &lt; üA&nope; \u{fffd} &euro &"); }
    #[test]
    fn likeness() {
        assert_eq!(common(&["a", "b", "c", "x", "d"], &["b", "c", "d"]), [(1, 0, 2), (4, 2, 1)]);
        assert!((alike("thirty", "thirsty") - 12. / 13.).abs() < 1e-9);
    }
}
