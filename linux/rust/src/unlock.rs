// unlock.rs - a program for Android that tells it that its lock is not there
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// The Play Store may insist on a PIN or a pattern, and Android is then locked after each start. The desktop has a lock of its own, so
// argonix-android turns Android's lock screen off, and the PIN stays what it is. But with one the part that draws the lock still says at
// each start that it shows, and every program stops as soon as it is opened. No command of Android takes that back, so this is a program
// that does, put together here instead of by Android's compiler:
//
//     ActivityTaskManager.getService().setLockScreenShown(false, false);

pub const CLASS: &str = "ArgonixUnlock";

const OBJECT: &str = "Ljava/lang/Object;";
const MANAGER: &str = "Landroid/app/IActivityTaskManager;";
const OWN: &str = "LArgonixUnlock;";
/// What is called: the class, the name, the kinds of the result and the arguments in short, the result, the arguments
type Method = (&'static str, &'static str, &'static str, &'static str, &'static [&'static str]);
const MAIN: Method = (OWN, "main", "VL", "V", &["[Ljava/lang/String;"]);
const SERVICE: Method = ("Landroid/app/ActivityTaskManager;", "getService", "L", MANAGER, &[]);
const SHOWN: Method = (MANAGER, "setLockScreenShown", "VZZ", "V", &["Z", "Z"]);

fn place<T: PartialEq>(list: &[T], what: &T) -> usize { list.iter().position(|x| x == what).expect("in the list it was made from") }
fn sorted<T: Ord>(mut list: Vec<T>) -> Vec<T> { list.sort(); list.dedup(); list }
fn short(out: &mut Vec<u8>, n: usize) { out.extend((n as u16).to_le_bytes()); }
fn long(out: &mut Vec<u8>, n: usize) { out.extend((n as u32).to_le_bytes()); }
fn even(out: &mut Vec<u8>) { while !out.len().is_multiple_of(4) { out.push(0); } }
fn leb(out: &mut Vec<u8>, mut n: usize) { while n > 127 { out.push(n as u8 | 128); n >>= 7; } out.push(n as u8); }

/// The program as a .dex file, https://source.android.com/docs/core/runtime/dex-format
pub fn dex() -> Vec<u8> {
    let methods = [MAIN, SERVICE, SHOWN];
    let types = sorted(methods.iter().flat_map(|m| [m.0, m.3].into_iter().chain(m.4.iter().copied())).chain([OBJECT]).collect());
    let strings = sorted(types.iter().copied().chain(methods.iter().flat_map(|m| [m.1, m.2])).collect());
    let kind = |t: &str| place(&types, &t);
    let string = |s: &str| place(&strings, &s);
    // by the result, then by the arguments
    let shape = |m: &Method| (kind(m.3), m.4.iter().map(|t| kind(t)).collect::<Vec<_>>(), m.2);
    let shapes = sorted(methods.iter().map(shape).collect());
    let key = |m: &Method| (kind(m.0), string(m.1), place(&shapes, &shape(m)));
    let calls = sorted(methods.iter().map(key).collect());
    let call = |m: &Method| place(&calls, &key(m)) as u16;

    let code: Vec<u16> = vec![
        0x0071, call(&SERVICE), 0x0000, 0x000c,  // v0 = getService()
        0x0112,                                  // v1 = false
        0x3072, call(&SHOWN), 0x0110,            // v0.setLockScreenShown(v1, v1)
        0x000e,                                  // return
    ];

    let ids = 0x70;
    let (at_types, at_shapes) = (ids + strings.len() * 4, ids + (strings.len() + types.len()) * 4);
    let at_calls = at_shapes + shapes.len() * 12;
    let at_class = at_calls + calls.len() * 8;
    let start = at_class + 32;
    let mut data = vec![];
    let at_code = start;
    for n in [3, 1, 3, 0] { short(&mut data, n); }
    long(&mut data, 0); long(&mut data, code.len());
    for c in &code { short(&mut data, usize::from(*c)); }
    even(&mut data);
    let (at_lists, mut lists) = (start + data.len(), vec![]);
    for s in &shapes {
        if s.1.is_empty() { lists.push(0); continue; }
        even(&mut data); lists.push(start + data.len());
        long(&mut data, s.1.len()); for t in &s.1 { short(&mut data, *t); }
    }
    let mut texts = vec![];
    for s in &strings { texts.push(start + data.len()); leb(&mut data, s.len()); data.extend(s.as_bytes()); data.push(0); }
    let at_members = start + data.len();
    // no fields, one method of its own, for everybody and without an object
    for n in [0, 0, 1, 0, usize::from(call(&MAIN)), 9, at_code] { leb(&mut data, n); }
    even(&mut data);
    let at_map = start + data.len();
    let map = [(0, 1, 0), (1, strings.len(), ids), (2, types.len(), at_types), (3, shapes.len(), at_shapes), (5, calls.len(), at_calls), (6, 1, at_class), (0x2001, 1, at_code),
        (0x1001, lists.iter().filter(|l| **l > 0).count(), at_lists), (0x2002, strings.len(), texts[0]), (0x2000, 1, at_members), (0x1000, 1, at_map)];
    long(&mut data, map.len());
    for (what, count, at) in map { short(&mut data, what); short(&mut data, 0); long(&mut data, count); long(&mut data, at); }

    let all = start + data.len();
    // from here on it is what the sum at its beginning is of, and that of SHA-1 before this nobody looks at
    let mut out = vec![0; 20];
    for n in [all, 0x70, 0x1234_5678, 0, 0, at_map, strings.len(), ids, types.len(), at_types, shapes.len(), at_shapes, 0, 0, calls.len(), at_calls, 1, at_class, data.len(), start] { long(&mut out, n); }
    for t in &texts { long(&mut out, *t); }
    for t in &types { long(&mut out, string(t)); }
    for (s, l) in shapes.iter().zip(&lists) { long(&mut out, string(s.2)); long(&mut out, s.0); long(&mut out, *l); }
    for c in &calls { short(&mut out, c.0); short(&mut out, c.2); long(&mut out, c.1); }
    for n in [kind(OWN), 0x11, kind(OBJECT), 0, 0xffff_ffff, 0, at_members, 0] { long(&mut out, n); }
    out.extend(data);
    let (mut a, mut b) = (1u32, 0u32);
    for c in &out { a = (a + u32::from(*c)) % 65521; b = (b + a) % 65521; }
    let mut file = b"dex\n035\0".to_vec();
    file.extend((b << 16 | a).to_le_bytes()); file.extend(out);
    file
}

#[cfg(test)]
mod tests {
    #[test]
    fn sizes() {
        let d = super::dex(); let n = |at: usize| u32::from_le_bytes(d[at..at + 4].try_into().unwrap()) as usize;
        assert_eq!((n(32), n(36), n(40)), (d.len(), 0x70, 0x1234_5678));
        assert_eq!(n(104) + n(108), d.len());
    }
}
