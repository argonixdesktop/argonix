#!/bin/sh
# Changing GPU with the buffers this computer's own GPUs and display card give out. Nothing is shown and no display mode is set.
# usage: run.sh [CARD RENDERER...]   without arguments the card with a display on it, every GPU, llvmpipe and the CPU
top=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
mkdir "$out/include"; ln -s "$top/src/ThirdParty/neuwld" "$out/include/wld"
"$top/scripts/env.sh" sh -c "clang -Wall -o $out/t $top/tests/gpu/buffers.c -I$out/include \$(pkg-config --cflags pixman-1 libdrm gbm) \$(ls -t $top/build/neuwld-*/libwld.a | head -1) \
    \$(pkg-config --libs pixman-1 libdrm libdrm_intel libdrm_nouveau egl gl gbm fontconfig freetype2 wayland-client) -lm -ldl" || exit 1
if [ $# -eq 0 ]; then
    for c in /sys/class/drm/card*-*/status; do
        if [ "$(cat "$c")" = connected ]; then card=${c#/sys/class/drm/}; card=/dev/dri/${card%%-*}; break; fi
    done
    own=/dev/dri/$(ls "/sys/class/drm/${card##*/}/device/drm" | grep render)
    others=$(ls /dev/dri/renderD* | grep -v "^$own\$")
    # every change the compositor makes: a second context, another GPU, no GPU, and back
    set -- "$card" "$own" "$own" $others soft cpu "$own" cpu $others "$own"
fi
"$out/t" "$@"
