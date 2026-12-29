#!/bin/bash
# Limine with the startup picker for the live image, called by the copy of mkarchiso that iso.sh makes
# usage: iso-loader.sh LOADER EFI   LOADER: the loader folder mkarchiso filled in, its entries become the picker's. EFI: the folder EFI/BOOT
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd); s=$top/build/stage/share/boot
# the packages for newer processors, iso.sh
mkdir -p "$2/../../argonix"; cp -rT --reflink=auto "$top/build/iso-fast" "$2/../../argonix/fast"
install -Dm644 "$s/argonix.efi" "$2/BOOTX64.EFI"; install -m644 "$s/startup.bin" "$2/startup.bin"
value() { sed -n "s/^$2  *//p" "$1"; }
{
    printf 'timeout: %s\npicker: boot():/EFI/BOOT/startup.bin\npicker_hidden: no\ndefault_entry: 1\nterse: yes\ninterface_branding: Argonix\n' "$(value "$1/loader.conf" timeout)"
    n=0
    for e in "$1"/entries/*.conf; do
        n=$((n + 1)); d=/ icon=argonix
        [ $n -gt 1 ] && { d=// icon=tools; }
        [ $n != 2 ] || printf '/Repair\n    icon: tools\n    comment: For when Argonix does not start as it should\n'
        printf '%s%s\n    icon: %s\n    protocol: linux\n    path: boot():%s\n    module_path: boot():%s\n    cmdline: %s\n' "$d" "$(value "$e" title)" "$icon" "$(value "$e" linux)" "$(value "$e" initrd)" "$(value "$e" options)"
    done
} > "$2/limine.conf"
