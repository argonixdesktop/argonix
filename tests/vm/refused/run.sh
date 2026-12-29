#!/bin/bash
# run.sh OUTDIR [STAGE-ARGS]: pictures that cannot be drawn from do not take the desktop down
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); mkdir -p "$o"; b=$(mktemp -d)
"$top/scripts/env.sh" sh -c 'q=$(pkg-config --variable=pkgdatadir wayland-protocols)
for x in "dmabuf linux-dmabuf-unstable-v1.xml" "xdg xdg-shell.xml"; do
    set -- $x; f=$(find "$q" -name "$2" | head -1)
    wayland-scanner client-header "$f" '"$b"'/$1.h && wayland-scanner private-code "$f" '"$b"'/$1.c || exit 1
done
clang -I'"$b"' -o '"$b"'/client '"$t"'/client.c '"$b"'/dmabuf.c '"$b"'/xdg.c $(pkg-config --cflags --libs wayland-client)' || exit 1
timeout 200 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --file "$t/root.sh" --file "$b/client" done:20
cat "$o/root.log"
