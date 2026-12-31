#!/bin/bash
# run.sh OUTDIR: a finger held still is a right click, for programs that know fingers and for those that do not
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); b=$(mktemp -d); trap 'rm -rf "$b"' EXIT
x=$(find "$top/build/deps" /usr/share/wayland-protocols -path "*stable/xdg-shell/xdg-shell.xml" 2> /dev/null | head -1)
wayland-scanner client-header "$x" "$b/xdg-shell-client-protocol.h" && wayland-scanner private-code "$x" "$b/xdg-shell.c" &&
    cc -D_GNU_SOURCE -O1 -I"$b" -o "$b/client" "$t/client.c" "$b/xdg-shell.c" -lwayland-client || exit 1
timeout 100 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --env ARGONIX_CHASSIS=10 --file "$t/root.sh" --file "$b/client" done:80
cat "$o/root.log"; grep -q '^done' "$o/root.log" && ! grep -q '^FAIL' "$o/root.log"
