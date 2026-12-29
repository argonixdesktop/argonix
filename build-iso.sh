#!/bin/bash
# Argonix from its source to an image for a USB stick, in one go: build/iso/argonix-DATE-x86_64.iso
# usage: ./build-iso.sh [quick]     quick packs less tightly: ready sooner, and larger
# Installs nothing on this computer and needs no administrator. It can be stopped and started again, what is done stays
set -euo pipefail
cd "$(dirname "$0")"; mkdir -p build
stop() { printf '\n%s\n' "$1" >&2; exit 1; }
[ "$(id -u)" != 0 ] || stop "Please run this as yourself, not as root."
[ "$(uname -m)" = x86_64 ] || stop "Argonix is for x86_64 computers."
command -v pacman > /dev/null || stop "This needs CachyOS or Argonix: the parts come through pacman."
pacman-conf --repo-list | grep -q '^cachyos' || stop "This needs CachyOS's package sources, so it runs on CachyOS and on Argonix."
need=(); for p in base-devel git bubblewrap librsvg; do pacman -T "$p" > /dev/null || need+=("$p"); done
[ ${#need[@]} = 0 ] || stop "Some tools are missing. Install them with:  sudo pacman -S --needed ${need[*]}"
grep -q "^$(id -un):" /etc/subuid && grep -q "^$(id -un):" /etc/subgid || stop "Your account may not make namespaces yet. Allow it with:  sudo usermod --add-subuids 100000-165535 --add-subgids 100000-165535 $(id -un)"
free=$(df --output=avail -BG . | tail -1 | tr -dc 0-9); [ "$free" -ge 20 ] || stop "This takes about 20 GB of room, there are $free GB."
git rev-parse HEAD > /dev/null 2>&1 || stop "Get this folder with git clone, the version is taken from there."
n=0
step() {
    local said=$1; shift; n=$((n + 1)); printf '%d of 8  %s... ' "$n" "$said"; local s=$SECONDS
    if "$@" > "build/step-$n.log" 2>&1; then echo "done ($((SECONDS - s)) s)"; else echo "failed"; tail -15 "build/step-$n.log" >&2; stop "All it said is in build/step-$n.log"; fi
}
step "Fetching the source it grew from" scripts/fetch.sh
step "Fetching the tools for building" scripts/deps.sh
if [ -d build/src ]; then step "The source is there" true; else step "Putting Argonix's changes on" scripts/prepare.sh; fi
step "Building the desktop" env JOBS="$(nproc)" scripts/build.sh
step "Putting it together" scripts/stage.sh
step "Making the packages" scripts/package.sh
step "Checking the packages" bash -c 'for f in build/packages/*.pkg.tar.zst; do gpgv --keyring "$PWD/build/keyring/argonix.gpg" "$f.sig" "$f" || exit 1; done'
step "Making the image, this fetches a whole system" scripts/iso.sh "$@"
image=$(ls -t build/iso/argonix-*.iso | head -1); printf '\nReady: %s\nWrite it to a USB stick, or copy it onto a Ventoy stick.\n' "$PWD/$image"
