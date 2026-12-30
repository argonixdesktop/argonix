#!/bin/bash
# file history on a real btrfs with two people, in a VM with an empty drive. run.sh OUTDIR
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); mkdir -p "$(dirname "$o")"; truncate -s 3G "$o.raw"
timeout 110 python3 "$top/tests/vm/run.py" "$o" --systemd --inner "$o.raw" --file "$t/root.sh" --file "$top/build/stage/bin/argonix-history" --file "$top/linux/history/argonix-history.service" --file "$top/linux/history/argonix-history.timer" done:80 > "$o.log" 2>&1
rm -f "$o.raw"; cat "$o/root.log"; grep -q '^done' "$o/root.log" && ! grep -q '^FAIL' "$o/root.log"
