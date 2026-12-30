// The libraries of Argonix, from the build that comes before this one
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
use std::{env, fs, path::PathBuf};
fn main() {
    println!("cargo:rerun-if-env-changed=ARGON_STAGE"); println!("cargo:rerun-if-changed=build.rs");
    let top = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap()).join("../../.."); let stage = env::var("ARGON_STAGE").map(PathBuf::from).unwrap_or_else(|_| top.join("build/stage")).join("lib"); let out = PathBuf::from(env::var("OUT_DIR").unwrap());
    // the crate asks for GNUstep's library by its name, ours is called Foundation
    fs::write(out.join("libgnustep-base.so"), "INPUT(-lFoundation)\n").unwrap();
    // argonobjc replaces functions of the others and of libc, so it has to be loaded before them. The crate asks for objc first
    fs::write(out.join("libobjc.so"), format!("INPUT(-largonobjc {})\n", stage.join("libobjc.so.4.6").display())).unwrap();
    for d in [&out, &stage] { println!("cargo:rustc-link-search=native={}", d.display()); }
    for a in ["-Wl,--no-as-needed", "-lAppKit", "-lFoundation", "-lCoreFoundation", "-lCoreGraphics", "-ldispatch", "-Wl,-rpath,$ORIGIN/../../../../lib", "-Wl,-z,relro,-z,now"] { println!("cargo:rustc-link-arg-bins={a}"); }
    println!("cargo:rustc-link-arg-bins=-Wl,-rpath-link,{}", stage.display());
}
