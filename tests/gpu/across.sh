#!/bin/sh
# Pictures drawn on one GPU of this computer and shown by the other, both ways. Off screen, no display is touched
top=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
mkdir "$out/include"; ln -s "$top/build/src/src/ThirdParty/neuwld" "$out/include/wld"
lib=$(ls -t "$top"/build/neuwld*/libwld.a | head -1)
"$top/scripts/env.sh" sh -c "clang -Wall -o $out/t $top/tests/gpu/across.c -I$out/include \$(pkg-config --cflags pixman-1 libdrm gbm) $lib \
    \$(pkg-config --libs pixman-1 libdrm libdrm_intel libdrm_nouveau vulkan egl gl gbm fontconfig freetype2 wayland-client) -lm -ldl" || exit 1
for a in /dev/dri/renderD*; do for b in /dev/dri/renderD*; do [ "$a" = "$b" ] || timeout 30 "$out/t" "$a" "$b" "/dev/dri/$(ls "/sys/class/drm/${b##*/}/device/drm" | grep card)"; done; done
