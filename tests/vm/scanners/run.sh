#!/bin/bash
# run.sh OUTDIR: Settings > Printers & Scanners with an imitated scanner. SANE comes from pacman's cache, or from the folder in SANE_PACKAGES
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); f=()
if [ -n "${SANE_PACKAGES:-}" ]; then for p in "$SANE_PACKAGES"/*.pkg.tar.zst; do f+=(--file "$p"); done
else for n in sane sane-airscan; do p=$(ls /var/cache/pacman/pkg/$n-[0-9]*.pkg.tar.zst 2> /dev/null | tail -1); [ -r "$p" ] || { echo "the package of $n is not in the cache"; exit 1; }; f+=(--file "$p"); done; fi
timeout 118 python3 "$top/tests/vm/run.py" "$o" --systemd --file "$t/root.sh" --file "$t/scanner.py" "${f[@]}" until:near click:846,1042 wait:6 shot:pane \
    click:1308,337 wait:3 key:ret wait:4 shot:one key:ret wait:4 shot:two click:1205,772 wait:3 until:saved click:594,260 wait:1 shot:closed done:60
cat "$o/root.log"; ! grep -q FAIL "$o/root.log" && grep -q '^done' "$o/root.log"
