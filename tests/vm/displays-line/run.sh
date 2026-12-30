#!/bin/bash
# run.sh OUTDIR: Settings > Displays puts two displays of different height on one middle with a click, and to the bottom
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 100 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --outputs 2 --size 2048x1152 --others 1920x1080 --file "$t/root.sh" \
    until:ready click:910,1114 wait:4 down:1000,885 glide:1000,885,1000,1060 up: wait:1 shot:start click:1299,882 wait:2.5 shot:center click:1371,882 wait:2.5 shot:end done:20
cat "$o/root.log"; grep -q '^done' "$o/root.log"
