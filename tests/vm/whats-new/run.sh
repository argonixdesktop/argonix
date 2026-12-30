#!/bin/bash
# run.sh OUTDIR: What's New after an update: comes once, turns pages, shows the thing itself, closes
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 100 python3 "$top/tests/vm/run.py" "$o" --systemd --file "$t/root.sh" until:ready wait:1 shot:first key:right wait:.7 shot:second key:left wait:.5 key:esc wait:1.5 shot:gone done:20
cat "$o/root.log"; ! grep -q FAIL "$o/root.log" && grep -q '^done' "$o/root.log"
