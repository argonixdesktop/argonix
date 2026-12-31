#!/bin/bash
# Fetch build/test dependencies that are not installed, verify their signatures, and unpack them
# into build/deps. Nothing is installed on the host; scripts/env.sh overlays the result on /usr.
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd); cache=$top/build/pkgcache; deps=$top/build/deps
mkdir -p "$cache" "$deps"
pkgs=(extra/rust librsvg clang cmake ninja meson patchelf ccache libdispatch robin-map wayland-protocols seatd libvterm
      wlr-randr grim wtype wl-clipboard swayidle foot weston sway adobe-source-code-pro-fonts
      qemu-system-x86 qemu-hw-display-virtio-gpu qemu-hw-display-virtio-gpu-pci qemu-hw-display-virtio-gpu-gl
      qemu-hw-display-virtio-gpu-pci-gl qemu-hw-display-virtio-vga qemu-ui-opengl qemu-ui-egl-headless virtiofsd python-numpy python-pillow greetd archiso arch-install-scripts erofs-utils squashfs-tools dosfstools git-lfs
      vulkan-virtio vulkan-tools vulkan-headers
      wpewebkit edk2-ovmf efibootmgr ntfsprogs ntfs-3g nasm lld mtools
      cifs-utils smbclient samba espeak-ng)     # rust from Arch: its library is for all x86_64 processors
# the lists of today, in a folder of their own: with older ones the mirrors no longer have what they name
db=$top/build/pacman; mkdir -p "$db"; ln -sfn /var/lib/pacman/local "$db/local"
# pacman's own user for downloads may not look into a home folder
sed '/^ *DownloadUser/d' /etc/pacman.conf > "$db/pacman.conf"
unshare --map-auto --map-root-user pacman --config "$db/pacman.conf" --dbpath "$db" --logfile /dev/null -Sy > /dev/null || { echo "deps.sh: the package lists could not be fetched" >&2; exit 1; }
mapfile -t urls < <(pacman --config "$db/pacman.conf" --dbpath "$db" -Sp --needed --print-format '%l' "${pkgs[@]}")
printf '%s\n' "${urls[@]}" > "$top/build/deps.urls"
fetch() {
    f=$1/${2##*/}
    # a mirror may lack a file it lists, the second one is asked then
    for u in "$2" "${2/cdn77.cachyos.org/us.cachyos.org}"; do
        [ -s "$f" ] || { curl -fsSL --retry 3 -o "$f.part" "$u" && mv "$f.part" "$f"; } || continue
        [ -s "$f.sig" ] || curl -fsSL --retry 3 -o "$f.sig" "$u.sig" || continue
        break
    done
    pacman-key --verify "$f.sig" "$f" >/dev/null 2>&1 || { echo "BAD SIGNATURE $f" >&2; exit 1; }
}
export -f fetch
printf '%s\n' "${urls[@]}" | xargs -P 8 -I{} bash -c 'fetch "$1" "$2"' _ "$cache" {}
for u in "${urls[@]}"; do bsdtar -xf "$cache/${u##*/}" -C "$deps" --exclude='.*'; done
# the startup objects every program gets, for all x86_64 processors: CachyOS has them for newer ones only
# dd: only the file is wanted. What is installed here may need another version, lib32-glibc wants exactly its own
u=$(pacman --config "$db/pacman.conf" --dbpath "$db" -Sddp --print-format %l core/glibc | tail -1); fetch "$cache" "$u"
mkdir -p "$top/build/crt"; bsdtar -xf "$cache/${u##*/}" -C "$top/build/crt" --strip-components 2 usr/lib/crt1.o usr/lib/Scrt1.o
# and the compiler's own library, a few of its functions end up inside ours
u=$(pacman --config "$db/pacman.conf" --dbpath "$db" -Sddp --print-format %l core/gcc | tail -1); fetch "$cache" "$u"
bsdtar -xf "$cache/${u##*/}" -C "$top/build/crt" --strip-components 5 'usr/lib/gcc/x86_64-pc-linux-gnu/*/libgcc.a' 'usr/lib/gcc/x86_64-pc-linux-gnu/*/libgcc_eh.a' 'usr/lib/gcc/x86_64-pc-linux-gnu/*/crtbegin*.o' 'usr/lib/gcc/x86_64-pc-linux-gnu/*/crtend*.o'
echo "deps: ${#urls[@]} packages unpacked into $deps"
