#!/bin/bash
# Build the programs in linux/rust into build/rust, with the crates Cargo.lock names and no others. usage: rust.sh [test [online]]
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd); export CARGO_HOME=$top/build/cargo CARGO_TARGET_DIR=$top/build/rust; cd "$top/linux/rust"
# for every x86_64 processor, whatever the compiler's settings on this computer say
export RUSTFLAGS="-C target-cpu=x86-64 --remap-path-prefix=$top=argonix"
case "${1:-}" in
test) "$top/scripts/env.sh" cargo test --locked; [ "${2:-}" != online ] || "$top/scripts/env.sh" cargo test --locked -- --ignored; exit ;;
esac
"$top/scripts/env.sh" cargo build --release --locked
# what the crates ask for in return
"$top/scripts/env.sh" cargo metadata --locked --format-version 1 --filter-platform x86_64-unknown-linux-gnu | python3 -c '
import json, pathlib, sys
for p in sorted(json.load(sys.stdin)["packages"], key=lambda p: p["name"]):
    if not p["source"]: continue
    d = pathlib.Path(p["manifest_path"]).parent; f = [x for x in sorted(d.iterdir()) if x.name.upper().startswith(("LICENSE", "COPYING", "UNLICENSE")) and x.is_file() and "APACHE" not in x.name.upper()] or sorted(d.glob("LICENSE*"))
    if not f: sys.exit(p["name"] + " has no licence file")
    print("=== {} {}, {}\n".format(p["name"], p["version"], p["license"]) + "\n".join(x.read_text() for x in f))
' > "$CARGO_TARGET_DIR/LICENSES-crates.txt"
