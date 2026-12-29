#!/bin/bash
# How long a movement of the mouse waits in the compositor while a window is dragged, on a real display card. It takes over
# the display on CARD for 15 seconds, so that must be a card no session uses. usage: drag.sh /dev/dri/cardN [STAGE]. With DESKTOP=1 the windows are Argonix's own:
# Finder's desktop, the Dock, the menu bar and Terminal, at the scale SCALE, else two small ones
set -euo pipefail
top=$(cd "$(dirname "$0")/../.." && pwd); export card=$1 deps=$top/build/deps/usr/bin; stage=$(realpath "${2:-$top/build/stage}")
out=$(mktemp -d); export out; trap 'rm -rf "$out"' EXIT; mkdir "$out/home"; mkdir -m 700 "$out/run"
gcc -shared -fPIC -O1 -w -o "$out/mouse.so" "$top/tests/gpu/drag.c" $(pkg-config --cflags libdrm libinput) -ldl -lm
env -i PATH=/usr/bin HOME="$out/home" XDG_RUNTIME_DIR="$out/run" LANG=C.UTF-8 DESKTOP="${DESKTOP:-}" SCALE="${SCALE:-}" ARGON_ROOT="$stage" out="$out" deps="$deps" \
    FONTCONFIG_FILE="$stage/etc/fonts/argon.conf" LIBSEAT_BACKEND=noop SWC_DRM_DEVICE="$card" ARGON_DISPLAY_FILE="$out/display" \
    timeout 25 dbus-run-session -- bash -c '
    LD_PRELOAD=$out/mouse.so "$ARGON_ROOT/bin/neuswc" > "$out/log" 2>&1 & c=$!
    for i in $(seq 60); do [ -s "$out/display" ] && break; sleep .1; done; set -a; . "$out/display"; set +a
    app() { "$ARGON_ROOT/$1/$2.app/Contents/MacOS/$2" ${3:+"$3"} > "$out/$2.log" 2>&1 & }
    if [ -n "$DESKTOP" ]; then
        [ -z "$SCALE" ] || "$ARGON_ROOT/bin/argon-displays" "$("$ARGON_ROOT/bin/argon-displays" | head -1 | cut -d" " -f1)" scale "$SCALE" > "$out/scale" 2>&1 || cat "$out/scale"
        export ARGON_KEPT=1; cs=System/Library/CoreServices; app $cs Finder -desktop; app $cs Dock; app $cs MenuBar; sleep 1; app Applications/Utilities Terminal
    else "$deps/weston-simple-egl" > /dev/null 2>&1 & "$deps/weston-simple-shm" > /dev/null 2>&1 & fi
    wait $c' || true
grep BENCH "$out/log" || { tail -20 "$out/log"; exit 1; }
