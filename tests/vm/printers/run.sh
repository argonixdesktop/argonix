#!/bin/bash
# run.sh OUTDIR: Settings > Printers with an imitated printer: found, added, printed on, removed
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
p=$(ls /var/cache/pacman/pkg/cups-[0-9]*.pkg.tar.zst | tail -1); [ -r "$p" ] || { echo "the package of cups is not in the cache"; exit 1; }
timeout 118 python3 "$top/tests/vm/run.py" "$o" --systemd --file "$t/root.sh" --file "$p" until:near click:846,1042 wait:6 shot:nearby until:added wait:3 shot:shown until:queued wait:4 shot:queue done:40
cat "$o/root.log"; ! grep -q FAIL "$o/root.log" && grep -q '^done' "$o/root.log"
