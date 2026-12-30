#!/bin/bash
# run.sh OUTDIR: a folder on the desktop is shared with the mouse, print.png shows what Print says where there is no printer
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 90 python3 "$top/tests/vm/run.py" "$o" --systemd --file "$t/root.sh" --file "$top/linux/sharing/argonix-sharing.service" until:ready wait:1 \
    rclick:1860,65 wait:.8 click:1726,193 wait:1.5 type:word1 wait:.4 shot:dialog key:ret wait:3 type:first-pass key:ret until:shared wait:1 shot:result key:ret wait:.6 \
    rclick:1860,175 wait:.8 click:1716,303 wait:4 shot:print key:esc wait:.6 shot:end done:15
cat "$o/root.log"; ! grep -q FAIL "$o/root.log" && grep -q '^done' "$o/root.log"
