#!/bin/bash
# Arch packages of what is in build/stage, with a repository for pacman beside them: build/packages. Installs nothing.
set -euo pipefail
export ARGON_TOP=$(cd "$(dirname "$0")/.." && pwd); src=$ARGON_TOP/build/src; out=$ARGON_TOP/build/packages
version=$(sed -n 's/^ *version = "\(.*\)";/\1/p' "$src/nix/version.nix" | head -1)
# this history started over after r87, and pacman only takes a higher number for a newer one
export ARGON_VERSION=$version.r$((100 + $(git -C "$ARGON_TOP" rev-list --count HEAD))).g$(git -C "$ARGON_TOP" rev-parse --short HEAD)
# what is not compiled into its place is copied there: programs in Rust, scripts, pictures. Without it a package had an old updater
"$ARGON_TOP/scripts/stage.sh"
"$ARGON_TOP/scripts/old-processors.sh"
rm -rf "$out" "$ARGON_TOP/build/makepkg"; mkdir -p "$out" "$ARGON_TOP/build/makepkg"
cp "$ARGON_TOP"/packaging/argon/{PKGBUILD,argonix-keyring.install} "$ARGON_TOP/build/makepkg/"
"$ARGON_TOP/scripts/sign.sh" keyring
cd "$ARGON_TOP/build/makepkg"
# what the packages need is checked when they are installed, the build is over by now
# neutral places, as the packages record where they were made
bwrap --dev-bind / / --tmpfs /mnt --dir /mnt/argon --dir /mnt/build --dir /mnt/packages --ro-bind "$ARGON_TOP" /mnt/argon --bind "$PWD" /mnt/build \
    --bind "$out" /mnt/packages --chdir /mnt/build --setenv ARGON_TOP /mnt/argon --setenv PACKAGER 'Argon <argon-linux@localhost>' \
    --setenv PKGDEST /mnt/packages --setenv BUILDDIR /mnt/build -- makepkg -f --nodeps --noconfirm
# nothing of the computer it was built on may be in there
for p in "$out"/*.pkg.tar.zst; do
    t=$(mktemp -d); bsdtar -xf "$p" -C "$t"; found=$(grep -rlaF "$HOME" "$t" || true); rm -rf "$t"
    if [ -n "$found" ]; then echo "package.sh: these name $HOME:" "$found" >&2; exit 1; fi
done
"$ARGON_TOP/scripts/sign.sh" "$out"; repo-add -q "$out/argon.db.tar.zst" "$out"/*.pkg.tar.zst; "$ARGON_TOP/scripts/sign.sh" "$out"
ls -lh "$out"/*.pkg.tar.zst
