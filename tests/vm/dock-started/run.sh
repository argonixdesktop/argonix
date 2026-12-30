#!/bin/bash
# Disks started by a click in the Dock lists its drive, Open With offers what is made for a file, and ended apps are collected. run.sh OUTDIR
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); mkdir -p "$(dirname "$o")"; truncate -s 2G "$o.raw"
timeout 110 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --inner "$o.raw" --file "$t/root.sh" until:ready wait:1 click:1008,1042 until:disks-up shot:disks \
    rclick:1860,169 wait:.8 click:1703,209 wait:1 shot:list key:right wait:.4 key:down wait:.3 shot:with key:ret wait:1 \
    click:1860,65 wait:.1 click:1860,65 until:all shot:end > "$o.log" 2>&1
rm -f "$o.raw"; grep '^PASS\|^FAIL\|Z' "$o/root.log"; [ "$(grep -c '^PASS' "$o/root.log")" = 6 ]
