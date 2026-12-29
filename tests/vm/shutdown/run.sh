#!/bin/bash
# run.sh OUTDIR: a restart from the desktop does not wait for its programs. ARGON_STAGE for another build
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); l=$top/build/src/linux/power; NEW=${NEW-1}
timeout 118 python3 "$top/tests/vm/run.py" "$o" --login --gl --outputs 2 --size 1920x1080 --others 1024x768 --file "$t/root.sh" ${NEW:+--file "$l/argonix-session-stop.conf" --file "$l/argonix-user-stop.conf" --file "$l/argonix-stop.conf"} --file "$top/tests/vm/assistant/ai.py" wait:14 type:first-pass key:ret done:60 wait:${WAIT:-20} 2> /dev/null
last=$(grep -s -E ': .*[a-z]' "$o/left.txt" | tail -1); echo "last seen (tenths of a second: programs) $last"
[ "$(cat "$o/last")" -lt 140 ] && echo "PASS: the session ends in time" || echo "FAIL: the session ends in time"
