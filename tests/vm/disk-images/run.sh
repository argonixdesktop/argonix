#!/bin/bash
# run.sh OUTDIR: argonix-disks makes images and restores them in VMs. The drives are empty files made here, no real one is in a VM.
# xorriso comes from pacman's cache, or from the folder in ISO_PACKAGES
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); f=()
for n in libisoburn libburn libisofs; do p=$(ls "${ISO_PACKAGES:-/var/cache/pacman/pkg}"/$n-[0-9]*.pkg.tar.zst 2> /dev/null | tail -1); [ -r "$p" ] || { echo "the package of $n is not there"; exit 1; }; f+=(--file "$p"); done
mkdir -p "$top/build/run"; w=$(mktemp -d -p "$top/build/run"); trap 'rm -rf "${w:?}"' EXIT
for n in one two three; do
    mkdir "$w/$n"; echo $n > "$w/$n/part"; truncate -s 3G "$w/$n/a.raw"; truncate -s 2G "$w/$n/b.raw"; truncate -s 1G "$w/$n/c.raw"
    timeout 110 python3 "$top/tests/vm/run.py" "$o-$n" --memory 8 --systemd --file "$t/root.sh" "${f[@]}" --file "$w/$n/part" --inner "$w/$n/a.raw" --inner "$w/$n/b.raw" --inner "$w/$n/c.raw" done:100 > "$w/$n/said" 2>&1 &
done; wait
bad=0
for n in one two three; do cat "$o-$n/root.log"; if grep -q '^FAIL' "$o-$n/root.log" || ! grep -q '^done' "$o-$n/root.log"; then bad=1; fi; done
exit $bad
