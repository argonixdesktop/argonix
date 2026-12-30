#!/bin/bash
# run.sh OUTDIR: something written in the Feedback window, opened from the menu, is kept and put on a stand-in for GitHub, once, and so are hangs and crashes
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 118 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --file "$t/root.sh" --file "$t/github.py" until:ready click:24,12 wait:.8 shot:menu until:open wait:1.5 shot:empty 'type:dock is gone' wait:.4 shot:written \
    until:send click:${SEND:-1170,608} wait:1.5 shot:sent until:collected wait:.3 shot:received done:40 > "$o.log" 2>&1
grep '^PASS\|^FAIL' "$o/root.log"; ! grep -q '^FAIL' "$o/root.log" && grep -q '^done' "$o/root.log"
