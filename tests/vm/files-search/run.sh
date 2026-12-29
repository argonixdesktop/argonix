#!/bin/bash
# run.sh OUTDIR: Files finds by name, and duplicates and throws away from what it found
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 100 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --size 1280x800 --file "$t/root.sh" done:30 click:418,762 wait:1.5 key:ctrl+f wait:.3 \
    type:invoice wait:1 shot:found click:700,350 wait:.3 key:meta_l+d wait:1 shot:duplicate click:700,350 wait:.3 rclick:700,350 wait:.6 click:760,468 wait:1.2 shot:trash wait:12
grep PASS "$o/root.log"; ! grep FAIL "$o/root.log"
