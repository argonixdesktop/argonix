#!/bin/bash
# run.sh OUTDIR: see root.sh
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 90 python3 "$top/tests/vm/run.py" "$o" --systemd --file "$t/root.sh" until:ready wait:1 click:712,1042 wait:1.5 type:logs wait:.6 key:ret wait:4 shot:all click:602,373 wait:1 shot:errors done:15
grep -q '^done' "$o/root.log"
