#!/bin/bash
# The boot loader: Limine, unchanged but for Argonix's startup picker in front of its text menu (linux/boot). Into build/stage/share/boot
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd); b=$top/build; src=$b/src/linux/boot; out=$b/stage/share/boot; v=12.12.0
tar=$b/pkgcache/limine-$v.tar.xz; mkdir -p "$b/pkgcache" "$out"
[ -s "$tar" ] || { curl -fsSL --retry 3 -o "$tar.part" "https://github.com/limine-bootloader/limine/releases/download/v$v/limine-$v.tar.xz"; mv "$tar.part" "$tar"; }
sha256sum -c --quiet <<< "5c33bcdccdf7bba02cd0be2d9621bb7db09187a0d9ed988d3babed6715ccb49d  $tar"
now=$(cat "$tar" "$src/limine.patch" "$src/picker.inc" "$0" | sha256sum)
if [ ! -s "$out/argonix.efi" ] || [ "$(cat "$b/limine.stamp" 2> /dev/null)" != "$now" ]; then
    rm -rf "$b/limine"; mkdir "$b/limine"; bsdtar -xf "$tar" -C "$b/limine" --strip-components 1
    patch -s -p1 -d "$b/limine" < "$src/limine.patch"; cp "$src/picker.inc" "$b/limine/common/"
    if ! "$top/scripts/env.sh" sh -c "cd '$b/limine' && ./configure --enable-uefi-x86-64 && make -j${JOBS:-8}" > "$b/limine.log" 2>&1; then
        grep -E 'error|warning' "$b/limine.log" | head -40 >&2; tail -5 "$b/limine.log" >&2; exit 1
    fi
    cp "$b/limine/bin/BOOTX64.EFI" "$out/argonix.efi"; cp "$b/limine/COPYING" "$out/LIMINE-LICENSE"; echo "$now" > "$b/limine.stamp"
fi
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
rsvg-convert -w 200 -h 200 --keep-aspect-ratio "$top/icons/argonix-symbol-white.svg" -o "$t/logo.png"; mkdir "$t/icons"
logo="<image x=\"92\" y=\"68\" width=\"72\" height=\"76\" xlink:href=\"data:image/png;base64,$(base64 -w0 "$t/logo.png")\"/>"
for s in "$src"/icons/*.svg; do
    n=$(basename "$s" .svg); python3 -c 'import sys; sys.stdout.write(open(sys.argv[1]).read().replace("@LOGO@", sys.argv[2]))' "$s" "$logo" > "$t/$n.svg"
    rsvg-convert -w 320 -h 320 "$t/$n.svg" -o "$t/icons/$n.png"
done
"$top/scripts/env.sh" python3 "$src/make-assets.py" "$b/stage/System/Library/Desktop Pictures/Sunset.jpg" "$b/stage/share/plymouth/themes/argon/logo.png" "$b/stage/System/Library/Fonts/Inter" "$t/icons" "$out/startup.bin"
ls -l "$out"
