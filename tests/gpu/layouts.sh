#!/bin/sh
# Every layout offered to programs, on each GPU here. Off screen, no display is touched
top=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
mkdir "$out/include"; ln -s "$top/build/src/src/ThirdParty/neuwld" "$out/include/wld"
lib=$(ls -t "$top"/build/neuwld*/libwld.a | head -1)
"$top/scripts/env.sh" sh -c "clang -Wall -o $out/t $top/tests/gpu/layouts.c -I$out/include \$(pkg-config --cflags pixman-1 libdrm gbm) $lib \
    \$(pkg-config --libs pixman-1 libdrm libdrm_intel libdrm_nouveau egl gl gbm fontconfig freetype2 wayland-client) -lm -ldl" || exit 1
for n in /dev/dri/renderD*; do timeout 30 "$out/t" "$n"; done
