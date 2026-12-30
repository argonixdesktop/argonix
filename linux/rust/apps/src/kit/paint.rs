// The look: colours, letters, small pictures made of lines. For use while a view draws itself
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use super::{Id, Point, Rect, Size, ns, rect};
use crate::{ask, tell};
use objc2::{class, runtime::AnyObject};
use std::{cell::RefCell, collections::HashMap, rc::Rc};

#[derive(Clone, Copy, Debug, PartialEq)] pub enum Colour { Rgb(u32, f32), Accent(f32) }
use Colour::*;
impl Colour {
    pub fn ns(self) -> Id {
        match self {
            Rgb(c, a) => { let p = |s: u32| ((c >> s) & 255) as f64 / 255.; ask![class!(NSColor), colorWithCalibratedRed: p(16), green: p(8), blue: p(0), alpha: a as f64] }
            Accent(a) => { let c: Id = ask![class!(NSColor), controlAccentColor]; if a >= 1. { c } else { ask![&c, colorWithAlphaComponent: a as f64] } }
        }
    }
    pub fn alpha(self, by: f32) -> Colour { match self { Rgb(c, a) => Rgb(c, a * by), Accent(a) => Accent(a * by) } }
    pub fn fill(self) { tell![&self.ns(), setFill]; }
    pub fn stroke(self) { tell![&self.ns(), setStroke]; }
}
pub const WHITE: Colour = Rgb(0xffffff, 1.);
pub const ACCENT: Colour = Accent(1.);
pub const RED: Colour = Rgb(0xd9443a, 1.);
pub fn is_dark(appearance: Option<Id>) -> bool { appearance.is_some_and(|a| ask![&a, _isDark]) }
pub fn dark() -> bool { is_dark(ask![class!(NSAppearance), currentDrawingAppearance]) }
pub fn fixed(c: u32) -> Colour { Rgb(c, 1.) }
/// one for the light look and one for the dark
pub fn either(light: u32, black: u32) -> Colour { fixed(if dark() { black } else { light }) }
pub fn ink() -> Colour { either(0x1d1d1f, 0xe8e8ea) }
pub fn soft() -> Colour { either(0x6e6e73, 0xa2a2a7) }
pub fn paper() -> Colour { either(0xffffff, 0x1f1f21) }
pub fn line() -> Colour { either(0xe0e0e2, 0x343437) }
pub fn shade(alpha: f32) -> Colour { Rgb(if dark() { 0xffffff } else { 0 }, alpha) }

// --- letters

#[derive(Clone, Copy, PartialEq)] pub struct Style { font: &'static str, size: f64, colour: Colour }
pub fn plain(size: f64, colour: Colour) -> Style { Style { font: "Inter-Regular", size, colour } }
pub fn medium(size: f64, colour: Colour) -> Style { Style { font: "Inter-SemiBold", size, colour } }
pub fn bold(size: f64, colour: Colour) -> Style { Style { font: "Inter-Bold", size, colour } }
/// a weight the system lacks falls back to Inter Regular, and that one to the font of the system
pub fn font(name: &str, size: f64) -> Id {
    let f = |n: &str| -> Option<Id> { ask![class!(NSFont), fontWithName: &*ns(n), size: size] };
    f(name).or_else(|| f("Inter-Regular")).unwrap_or_else(|| ask![class!(NSFont), systemFontOfSize: size])
}
unsafe extern "C" { static NSFontAttributeName: &'static AnyObject; static NSForegroundColorAttributeName: &'static AnyObject; }
type Key = (&'static str, u64, String);
/// Measuring letters takes most of the time a list needs to draw itself, and it asks for the same ones again and again
#[derive(Default)] struct Known { styles: Vec<(Style, Id)>, sizes: HashMap<Key, Size>, cut: HashMap<(Key, u64), Rc<str>> }
thread_local! { static KNOWN: RefCell<Known> = RefCell::default(); }
impl Style {
    pub fn attributes(self) -> Id {
        if let Some(d) = KNOWN.with_borrow(|k| k.styles.iter().find(|(s, _)| *s == self).map(|(_, d)| d.clone())) { return d; }
        let d: Id = ask![class!(NSMutableDictionary), dictionary]; tell![&d, setObject: &*font(self.font, self.size), forKey: NSFontAttributeName]; tell![&d, setObject: &*self.colour.ns(), forKey: NSForegroundColorAttributeName];
        // the accent is what the person chose, and that can change
        if matches!(self.colour, Rgb(..)) { KNOWN.with_borrow_mut(|k| { if k.styles.len() > 200 { k.styles.clear(); } k.styles.push((self, d.clone())); }); } d
    }
    fn key(self, s: &str) -> Key { (self.font, self.size.to_bits(), s.into()) }
    pub fn size(self, s: &str) -> Size {
        let k = self.key(s); if let Some(z) = KNOWN.with_borrow(|n| n.sizes.get(&k).copied()) { return z; }
        let z = self.measure(s); KNOWN.with_borrow_mut(|n| { if n.sizes.len() > 3000 { n.sizes.clear(); } n.sizes.insert(k, z); }); z
    }
    fn measure(self, s: &str) -> Size { ask![&ns(s), sizeWithAttributes: &*self.attributes()] }
    pub fn width(self, s: &str) -> f64 { self.size(s).w }
    /// as much of it as fits, with an ellipsis
    pub fn fitted(self, s: &str, width: f64) -> Rc<str> {
        let k = (self.key(s), width.to_bits()); if let Some(t) = KNOWN.with_borrow(|n| n.cut.get(&k).cloned()) { return t; }
        let t: Rc<str> = if self.measure(s).w <= width { s.into() } else { cut(s, |t| self.measure(t).w <= width).into() };
        KNOWN.with_borrow_mut(|n| { if n.cut.len() > 3000 { n.cut.clear(); } n.cut.insert(k, t.clone()); }); t
    }
    pub fn draw(self, s: &str, x: f64, y: f64) { tell![&ns(s), drawAtPoint: Point { x, y }, withAttributes: &*self.attributes()]; }
}
/// the longest beginning that fits, found by halving
fn cut(s: &str, fits: impl Fn(&str) -> bool) -> String {
    let at: Vec<usize> = s.char_indices().map(|(i, _)| i).collect(); let (mut lo, mut hi, mut best) = (1, at.len().saturating_sub(1), "…".to_string());
    while lo <= hi { let mid = (lo + hi) / 2; let t = format!("{}…", &s[..at[mid]]); if fits(&t) { best = t; lo = mid + 1; } else { hi = mid - 1; } } best
}
pub fn put(s: &str, x: f64, y: f64, width: f64, a: Style) {
    if width <= 8. || s.is_empty() { return; }
    let one: String = s.chars().take(400).map(|c| if c.is_control() { ' ' } else { c }).collect(); a.draw(&a.fitted(&one, width), x, y);
}
pub fn put_right(s: &str, right: f64, y: f64, a: Style) -> f64 { let w = a.width(s).ceil(); a.draw(s, right - w, y); right - w }
pub fn put_middle(s: &str, x: f64, y: f64, a: Style) -> f64 { let z = a.size(s); a.draw(s, (x - z.w / 2.).floor(), y); z.h }
/// over several lines, the answer is the height. Only that when draw is false
pub fn put_lines(s: &str, r: Rect, a: Style, draw: bool) -> f64 {
    let (t, d) = (ns(s), a.attributes()); let b: Rect = ask![&t, boundingRectWithSize: Size { w: r.w, h: r.h }, options: 1isize, attributes: &*d];
    if draw { tell![&t, drawInRect: r, withAttributes: &*d]; } b.h.ceil().min(r.h)
}

// --- shapes

fn rounded(r: Rect, by: f64) -> Id { ask![class!(NSBezierPath), bezierPathWithRoundedRect: r, xRadius: by, yRadius: by] }
pub fn fill_rounded(r: Rect, by: f64, c: Colour) { c.fill(); tell![&rounded(r, by), fill]; }
pub fn stroke_rounded(r: Rect, by: f64, width: f64, c: Colour) { c.stroke(); let p = rounded(r, by); tell![&p, setLineWidth: width]; tell![&p, stroke]; }
pub fn fill(r: Rect, c: Colour) {
    unsafe extern "C" { fn NSRectFillUsingOperation(r: Rect, how: usize); }
    c.fill(); unsafe { NSRectFillUsingOperation(r, 2) }
}
pub fn clipped(r: Rect, f: impl FnOnce()) { let g = class!(NSGraphicsContext); tell![g, saveGraphicsState]; tell![class!(NSBezierPath), clipRect: r]; f(); tell![g, restoreGraphicsState]; }
pub fn side_bar(r: Rect) { fill(r, either(0xe8e6e6, 0x302e30)); fill(rect(r.right(), r.y, 1., r.h), either(0xd6d6d6, 0x141414)); }
pub fn knob(b: Rect, scroll: f64, height: f64) { if height > b.h + 1. { let h = (b.h * b.h / height).max(28.); fill_rounded(rect(b.right() - 9., b.y + 2. + (b.h - h - 4.) * scroll / (height - b.h), 6., h), 3., shade(0.26)); } }
/// a picture that belongs to the program
pub fn picture(name: &str) -> Option<Id> {
    thread_local! { static ALL: RefCell<HashMap<String, Id>> = RefCell::default(); }
    if let Some(p) = ALL.with_borrow(|a| a.get(name).cloned()) { return Some(p); }
    let b: Id = ask![class!(NSBundle), mainBundle]; let f: Option<Id> = ask![&b, pathForResource: &*ns(name), ofType: &*ns("png")]; let a: objc2::rc::Allocated<AnyObject> = ask![class!(NSImage), alloc]; let p: Option<Id> = ask![a, initWithContentsOfFile: &*f?];
    if let Some(p) = &p { ALL.with_borrow_mut(|a| a.insert(name.into(), p.clone())); } p
}
pub fn put_picture(name: &str, r: Rect) { if let Some(p) = picture(name) { tell![&p, drawInRect: r, fromRect: Rect::default(), operation: 2usize, fraction: 1f64, respectFlipped: true, hints: None::<&AnyObject>]; } }

/// drawn for this, on a grid of 16: M move, L line, C curve, Z close, R rounded box, O oval
fn lines(name: &str) -> &'static str {
    match name {
        "inbox" => "R 1.5 3 13 10.5 2 M 1.5 9 L 5 9 L 6 11 L 10 11 L 11 9 L 14.5 9",
        "sent" => "M 14 2 L 1.8 7 L 6.5 9.3 L 9 14 Z M 6.5 9.3 L 14 2",
        "drafts" => "M 3 2 L 9.5 2 L 13 5.5 L 13 14 L 3 14 Z M 9.5 2 L 9.5 5.5 L 13 5.5",
        "archive" => "R 1.5 2.5 13 3.5 1 M 2.5 6 L 2.5 13.5 L 13.5 13.5 L 13.5 6 M 6 9 L 10 9",
        "junk" => "M 5.3 1.8 L 10.7 1.8 L 14.2 5.3 L 14.2 10.7 L 10.7 14.2 L 5.3 14.2 L 1.8 10.7 L 1.8 5.3 Z M 8 5 L 8 8.8 M 8 11 L 8 11.1",
        "trash" => "M 2.5 4 L 13.5 4 M 6 4 L 6 2.2 L 10 2.2 L 10 4 M 3.8 4 L 4.5 14 L 11.5 14 L 12.2 4 M 6.6 6.8 L 6.8 11.4 M 9.4 6.8 L 9.2 11.4",
        "flag" => "M 3.5 14.5 L 3.5 2 M 3.5 2.5 C 6 1.2 9 4.2 13 2.5 L 13 9 C 9.7 10.7 6 7.7 3.5 9",
        "mail" => "R 1.5 3 13 10 1.8 M 2 4 L 8 9 L 14 4",
        "outbox" => "M 1.5 9 L 1.5 13.5 L 14.5 13.5 L 14.5 9 M 8 10.5 L 8 2 M 5 4.8 L 8 2 L 11 4.8",
        "compose" => "M 8.5 3 L 2.5 3 L 2.5 13.5 L 13 13.5 L 13 8 M 6.5 9.6 L 7 7.4 L 12.6 1.8 L 14.2 3.4 L 8.6 9 Z",
        "reply" => "M 6.5 3 L 2 7.2 L 6.5 11.4 L 6.5 8.8 C 10 8.6 12.3 9.8 14 13 C 13.7 8.6 11 5.8 6.5 5.6 Z",
        "replyall" => "M 5 3.5 L 1.2 7.2 L 5 11 M 8.5 3 L 4.4 7.2 L 8.5 11.4 L 8.5 8.8 C 11.4 8.6 13.4 9.8 14.8 13 C 14.6 8.6 12.3 5.8 8.5 5.6 Z",
        "forward" => "M 9.5 3 L 14 7.2 L 9.5 11.4 L 9.5 8.8 C 6 8.6 3.7 9.8 2 13 C 2.3 8.6 5 5.8 9.5 5.6 Z",
        "clip" => "M 12.5 7 L 7.4 12.2 C 5.8 13.8 3.4 13.6 2.6 12 C 2 10.8 2.4 9.5 3.3 8.6 L 8.6 3.3 C 9.7 2.2 11.3 2.3 12 3.3 C 12.6 4.2 12.4 5.2 11.7 5.9 L 6.6 11 C 6 11.6 5.3 11.5 5 11 C 4.7 10.6 4.8 10 5.2 9.6 L 9.6 5.2",
        "close" => "M 4.5 4.5 L 11.5 11.5 M 11.5 4.5 L 4.5 11.5",
        "down" => "M 4 6 L 8 10 L 12 6",
        "next" => "M 6 3 L 11 8 L 6 13",
        "search" => "O 2.5 2.5 9 9 M 10.4 10.4 L 14 14",
        "check" => "M 3.5 8.5 L 6.7 11.7 L 12.8 4.8",
        "person" => "O 5 2 6 6 M 2.5 14 C 2.5 8.7 13.5 8.7 13.5 14",
        "cloud" => "M 4.5 12.5 C 0.8 12.5 0.8 7.6 4.3 7.4 C 4.8 3.4 10.6 3.2 11.3 7 C 15.2 6.8 15.4 12.5 11.6 12.5 Z",
        "at" => "O 5.2 5.2 5.6 5.6 M 10.8 5.2 L 10.8 9.2 C 10.8 11.3 14 11.2 14 8 C 14 4.4 11.3 2 8 2 C 4.5 2 2 4.6 2 8 C 2 11.5 4.6 14 8 14 C 9.4 14 10.4 13.7 11.4 13",
        _ => "M 1.5 12.5 L 1.5 3.5 L 6 3.5 L 7.5 5.2 L 14.5 5.2 L 14.5 12.5 Z",
    }
}
pub fn glyph(name: &str, r: Rect, c: Colour, width: f64) {
    let p: Id = ask![class!(NSBezierPath), bezierPath]; let s = r.w / 16.; let mut w = lines(name).split(' ');
    while let Some(what) = w.next() {
        let mut n = |many: usize| -> Vec<f64> { (0..many).map(|_| w.next().and_then(|x| x.parse::<f64>().ok()).unwrap_or(0.) * s).collect() }; let at = |v: &[f64], i: usize| Point { x: r.x + v[i], y: r.y + v[i + 1] };
        match what {
            "M" => { let v = n(2); tell![&p, moveToPoint: at(&v, 0)]; } "L" => { let v = n(2); tell![&p, lineToPoint: at(&v, 0)]; }
            "C" => { let v = n(6); tell![&p, curveToPoint: at(&v, 4), controlPoint1: at(&v, 0), controlPoint2: at(&v, 2)]; }
            "R" => { let v = n(5); tell![&p, appendBezierPathWithRoundedRect: rect(r.x + v[0], r.y + v[1], v[2], v[3]), xRadius: v[4], yRadius: v[4]]; }
            "O" => { let v = n(4); tell![&p, appendBezierPathWithOvalInRect: rect(r.x + v[0], r.y + v[1], v[2], v[3])]; } _ => tell![&p, closePath],
        }
    }
    tell![&p, setLineWidth: width * s]; tell![&p, setLineCapStyle: 1usize]; tell![&p, setLineJoinStyle: 1usize]; c.stroke(); tell![&p, stroke];
}
/// the initials of somebody on a colour that stays theirs
pub fn face(name: &str, address: &str, r: Rect) {
    const COLOURS: [u32; 8] = [0x5a82dc, 0x3ca08c, 0xc86e46, 0x8c64c8, 0xbe5578, 0x5f7387, 0xb08830, 0x4c9a4c];
    let key = if address.is_empty() { name.to_string() } else { address.to_lowercase() }; let sum = key.encode_utf16().fold(0u32, |s, c| s.wrapping_mul(31).wrapping_add(c as u32));
    let letters: String = name.split(|c: char| !c.is_alphanumeric()).filter_map(|w| w.chars().next()).take(2).flat_map(char::to_uppercase).collect();
    fixed(COLOURS[sum as usize % 8]).fill(); let o: Id = ask![class!(NSBezierPath), bezierPathWithOvalInRect: r]; tell![&o, fill];
    let a = medium((r.w * 0.38).floor(), WHITE); put_middle(if letters.is_empty() { "@" } else { &letters }, r.mid_x(), (r.mid_y() - a.size("A").h / 2.).floor(), a);
}
/// decimal units, 1.42 MB and 61.5 GB
pub fn bytes(n: i64) -> String {
    let (mut n, mut i) = (n.max(0) as f64, 0); while n >= 1000. && i < 4 { n /= 1000.; i += 1; } let u = ["B", "KB", "MB", "GB", "TB"][i];
    if i == 0 { format!("{n:.0} B") } else if n < 10. { format!("{n:.2} {u}") } else if n < 100. { format!("{n:.1} {u}") } else { format!("{n:.0} {u}") }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test] fn cuts() { let f = |n: usize| move |t: &str| t.chars().count() <= n; assert_eq!(cut("abcdef", f(4)), "abc…"); assert_eq!(cut("äöüß", f(3)), "äö…"); assert_eq!(cut("abc", f(0)), "…"); assert_eq!(cut("a", f(0)), "…"); }
    #[test] fn sizes() { assert_eq!((bytes(999), bytes(1420000), bytes(61500), bytes(250000000)), ("999 B".into(), "1.42 MB".into(), "61.5 KB".into(), "250 MB".into())); }
}
