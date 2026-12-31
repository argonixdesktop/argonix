#!/bin/bash
# run.sh OUTDIR: windows that want to be larger than the screen, or past its edge, open so that all of them is to be seen
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); b=$(mktemp -d); trap 'rm -rf "$b"' EXIT; w=$(find "$top/build/deps" /usr/share/wayland-protocols -name wayland-protocols -o -name xdg-shell.xml 2> /dev/null | grep 'stable/xdg-shell/xdg-shell.xml' | head -1); w=${w%/stable/*}
wayland-scanner client-header "$w/stable/xdg-shell/xdg-shell.xml" "$b/xdg-shell-client-protocol.h" && wayland-scanner private-code "$w/stable/xdg-shell/xdg-shell.xml" "$b/a.c" &&
wayland-scanner client-header "$w/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml" "$b/decoration.h" && wayland-scanner private-code "$w/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml" "$b/b.c" &&
cc -w -D_GNU_SOURCE -O1 -I"$b" -o "$b/client" "$t/client.c" "$b/a.c" "$b/b.c" -lwayland-client && cc -w -o "$b/x11" "$t/x11.c" -lxcb || exit 1
base=$(sed -n 's/^base = //p' "$top/build/build.ninja"); cp "$t/big.m" "$b/"
"$top/scripts/env.sh" sh -c "clang -x objective-c $base -w -c $b/big.m -o $b/big.o" && "$top/scripts/env.sh" clang -o "$b/big" "$b/big.o" -L"$top/build/stage/lib" -L"$top/build/stage/objc/lib" -Wl,--no-as-needed \
    -lAppKit -lFoundation -lCoreFoundation -largonobjc -lobjc -ldispatch -lBlocksRuntime -Wl,-rpath-link,"$top/build/stage/lib" || exit 1
timeout 100 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --size 1280x800 --file "$t/root.sh" --file "$b/client" --file "$b/x11" --file "$b/big" done:70
cat "$o/root.log"; python3 -I "$t/screen.py" "$o"
