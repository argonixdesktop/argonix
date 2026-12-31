#!/bin/bash
# run.sh OUTDIR: menus of programs stay on the display: a test program at every edge, and Chrome where it is installed
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); b=$(mktemp -d); trap 'rm -rf "$b"' EXIT
x=$(find "$top/build/deps" /usr/share/wayland-protocols -path "*stable/xdg-shell/xdg-shell.xml" 2> /dev/null | head -1)
wayland-scanner client-header "$x" "$b/xdg-shell-client-protocol.h" && wayland-scanner private-code "$x" "$b/xdg-shell.c" &&
    cc -w -D_GNU_SOURCE -O1 -I"$b" -o "$b/client" "$t/client.c" "$b/xdg-shell.c" -lwayland-client || exit 1
# /opt is empty in there, and the folder is made anew when it starts
[ ! -d /opt/google/chrome ] || { sleep 2; cp -r --reflink=auto /opt/google/chrome "$o/chrome-" && mv "$o/chrome-" "$o/chrome"; } &
timeout 100 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --file "$t/root.sh" --file "$b/client" until:ready wait:.5 rclick:300,850 wait:1 shot:own key:esc until:shown wait:.5 rclick:900,930 wait:1.5 shot:chrome done:60
rm -rf "$o/chrome"; cat "$o/root.log"; python3 -I "$t/screen.py" "$o" | tee "$o/screen.log"
grep -q '^done' "$o/root.log" && grep -q PASS "$o/screen.log" && ! grep -q '^FAIL' "$o/root.log" "$o/screen.log"
