#!/bin/bash
# run.sh OUTDIR: a computer whose keyboard comes off: the on-screen keyboard and the display that turns, with made up devices
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 110 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --env ARGONIX_CHASSIS=31 --env ARGONIX_TABLET_SENSOR=/tmp/accel --file "$t/root.sh" --file "$t/motion.py" \
    until:portrait shot:portrait done:100
cat "$o/root.log"; grep -q '^done' "$o/root.log" && ! grep -q '^FAIL' "$o/root.log"
