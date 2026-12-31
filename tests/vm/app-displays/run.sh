#!/bin/bash
# run.sh OUTDIR: programs open on the display chosen for them and maximizing stays on the display a window is on
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); b=$(mktemp -d); trap 'rm -rf "$b"' EXIT
x=$(find "$top/build/deps" /usr/share/wayland-protocols -path "*stable/xdg-shell/xdg-shell.xml" 2> /dev/null | head -1)
wayland-scanner client-header "$x" "$b/xdg-shell-client-protocol.h" && wayland-scanner private-code "$x" "$b/xdg-shell.c" && cc -w -D_GNU_SOURCE -O1 -I"$b" -o "$b/client" "$t/client.c" "$b/xdg-shell.c" -lwayland-client || exit 1
timeout 100 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --outputs 2 --size 1920x1080 --others 1280x800 --file "$t/root.sh" --file "$b/client" until:calculator shot:calculator click:${GREEN:-134,514} wait:1.2 shot:zoomed down:600,40 glide:600,40,1905,200 up: wait:.6 shot:moved click:${THERE:-1359,200} wait:1.2 shot:again rclick:900,1042 wait:1 click:910,962 wait:1 shot:dock click:1160,1036 wait:.8 shot:menu until:opened shot:opened done:20
cat "$o/root.log"; grep -q '^done' "$o/root.log" && ! grep -q '^FAIL' "$o/root.log"
