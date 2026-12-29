#!/bin/bash
# The live image: build/iso/argonix-DATE-x86_64.iso, from build/packages and the CachyOS and Arch repositories.
# Runs without root and installs nothing: mkarchiso works in a user namespace, its tools come from build/deps.
# The system on it runs on every x86_64 processor. Beside it, in argonix/fast, lie the packages that differ for newer ones
# (x86_64_v3), the installer puts them on where the processor can run them.
# usage: iso.sh [quick] [offline]   quick packs less tightly, for trying things out
#        offline takes the packages scripts/restore-inputs.sh brought back, not those of today
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd); b=$top/build; work=$b/iso-work; profile=$b/iso-profile
[ -f "$b/packages/argon.db" ] || { echo "run scripts/package.sh first" >&2; exit 1; }
export PATH=$b/deps/usr/bin:$PATH LD_LIBRARY_PATH=$b/deps/usr/lib
offline=; [[ " $* " != *" offline "* ]] || offline=1
# Chrome was on older images, now the installer gets the browser that is chosen
rm -f "$b"/packages/google-chrome-*
"$top/scripts/sign.sh" "$b/packages"
[[ " $* " != *" quick "* ]] || export ARGON_ISO_LEVEL=3
# the work folder belongs to the namespace's people
[ ! -e "$work" ] || unshare --map-auto --map-root-user rm -rf "$work"
rm -rf "$profile"; cp -r "$top/packaging/iso" "$profile"; mkdir -p "$b/iso" "$b/iso-cache"
# a package made again under the same name would be taken from the cache
rm -f "$b"/iso-cache/{argonix,google-chrome}-*
# what this computer has downloaded already need not come again, its signatures are checked like the others'
[ -n "$offline" ] || cp -n --reflink=auto /var/cache/pacman/pkg/*.pkg.tar.zst{,.sig} "$b/iso-cache/" 2> /dev/null || true
sed -i "s|@repo@|$b/packages|;s|@cache@|$b/iso-cache|;s|@keys@|$b/iso-keys|" "$profile/pacman.conf"
# whom to believe: the keys of Arch, CachyOS and Argonix, not what this computer has collected
if [ ! -f "$b/iso-keys/argonix" ]; then
    [ ! -e "$b/iso-keys" ] || unshare --map-auto --map-root-user rm -rf "$b/iso-keys"
    unshare --map-auto --map-root-user bash -c 'pacman-key --gpgdir "$1" --init && pacman-key --gpgdir "$1" --populate archlinux cachyos && pacman-key --gpgdir "$1" --populate-from "$2" --populate argonix && touch "$1/argonix"; gpgconf --homedir "$1" --kill all' _ "$b/iso-keys" "$b/keyring"
fi
{ sed '/^\[cachyos\]/,$d;s/^Architecture = .*/& x86_64_v3/' "$profile/pacman.conf"; cat "$profile/fast.conf"; sed -n '/^\[cachyos\]/,$p' "$profile/pacman.conf"; } > "$profile/both.conf"
if [ -n "$offline" ]; then
    o=$b/inputs-repo; mkdir -p "$o"; cp --reflink=auto "$b"/inputs/packages/* "$o/" 2> /dev/null || true; rm -f "$o"/inputs.*; repo-add -q "$o/inputs.db.tar.zst" "$o"/*.pkg.tar.zst
    f=$b/fast-repo; mkdir -p "$f"; cp --reflink=auto "$b"/inputs/packages/fast/* "$f/"; rm -f "$f"/fast.*; repo-add -q "$f/fast.db.tar.zst" "$f"/*.pkg.tar.zst
    sed -i '/^\[cachyos\]/,$d' "$profile/pacman.conf"; { sed 's/^Architecture = .*/& x86_64_v3/' "$profile/pacman.conf"; printf '[fast]\nServer = file://%s\n[inputs]\nServer = file://%s\n' "$f" "$o"; } > "$profile/both.conf"
    printf '[inputs]\nServer = file://%s\n' "$o" >> "$profile/pacman.conf"
fi
# add-ons lie on the image as packages, only computers they are for install them
for a in "$b"/src/linux/addons/*/about; do
    n=$(basename "$(dirname "$a")"); d=$profile/airootfs/usr/share/argonix/addons/$n; db=$b/iso-addons-db
    mkdir -p "$d" "$db"
    unshare --map-auto --map-root-user pacman --config "$profile/pacman.conf" --dbpath "$db" --cachedir "$b/iso-cache" --logfile /dev/null --noconfirm -Syw --nodeps --nodeps $(sed -n 's/^packages=//p' "$a")
    for p in $(sed -n 's/^packages=//p' "$a"); do
        f=$(pacman --config "$profile/pacman.conf" --dbpath "$db" -Sp --nodeps --nodeps --print-format %f "$p"); cp "$b/iso-cache/$f" "$b/iso-cache/$f.sig" "$d/"
    done
done
# what a newer processor gets in place of the image's own: every package that comes as another file
names=$(grep -v '^#' "$profile/packages.x86_64" | grep .)
for c in pacman both; do
    mkdir -p "$b/iso-db-$c"
    unshare --map-auto --map-root-user pacman --config "$profile/$c.conf" --dbpath "$b/iso-db-$c" --logfile /dev/null --noconfirm -Syw $names
    pacman --config "$profile/$c.conf" --dbpath "$b/iso-db-$c" --noconfirm -Sp --print-format '%n %f' $names | sort > "$b/iso-$c.list"
done
# all of them take the place of one that is there, otherwise the installer could meet a choice it cannot make
more=$(join -v1 <(cut -d' ' -f1 "$b/iso-both.list") <(cut -d' ' -f1 "$b/iso-pacman.list") | tr '\n' ' ')
[ -z "$more" ] || echo "iso.sh: only newer processors get: $more"
rm -rf "$b/iso-fast"; mkdir "$b/iso-fast"
comm -23 "$b/iso-both.list" "$b/iso-pacman.list" | while read -r _ f; do cp --reflink=auto "$b/iso-cache/$f" "$b/iso-cache/$f.sig" "$b/iso-fast/"; done
du -sh "$b/iso-fast"
# mkarchiso knows systemd-boot, the picker takes its place
sed "/^_make_common_bootmode_uefi.systemd-boot_copy_files() {/,/^}/{/install -m 0644 -- .*systemd-boot/{N;s|.*|    '$top/scripts/iso-loader.sh' \"\${work_dir}/loader\" \"\${isofs_dir}/EFI/BOOT\"|}}" "$b/deps/usr/bin/mkarchiso" > "$b/mkarchiso"
grep -q iso-loader.sh "$b/mkarchiso" || { echo "mkarchiso has changed, the boot loader would be missing" >&2; exit 1; }
bash "$b/mkarchiso" -v -r -w "$work" -o "$b/iso" "$profile"
cd "$b/iso"; f=$(ls -t argonix-*.iso | head -1); sha256sum "$f" > "$f.sha256"; ls -lh "$f"
