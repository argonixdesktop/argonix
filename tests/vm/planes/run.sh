#!/bin/bash
# run.sh OUTDIR: see planes.c
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); b=$(mktemp -d); trap 'rm -rf "$b"' EXIT
x=$(find "$top/build/deps/usr/share" "$top/src" -name 'linux-dmabuf-v1.xml' | head -1); [ -n "$x" ] || x=$(find "$top/src" -name 'linux-dmabuf-unstable-v1.xml' | head -1)
"$top/scripts/env.sh" wayland-scanner client-header "$x" "$b/linux-dmabuf-v1-client-protocol.h"; "$top/scripts/env.sh" wayland-scanner private-code "$x" "$b/p.c"
"$top/scripts/env.sh" clang -w -I"$b" -I/usr/include/libdrm "$t/planes.c" "$b/p.c" -o "$b/planes" -lgbm -lwayland-client || exit 1
timeout 70 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --file "$t/root.sh" --file "$b/planes" done:55
cat "$o/root.log"; ! grep -q FAIL "$o/root.log" && grep -q '^done' "$o/root.log"
