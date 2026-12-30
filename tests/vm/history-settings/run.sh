#!/bin/bash
# the file history's settings with the mouse and the password, on a real btrfs. Usage: run.sh OUTDIR, inside build/
o=$(realpath -m "$1"); cd "$(dirname "$0")/../../.." || exit; mkdir -p "$(dirname "$o")"; rm -f "$o.raw"; truncate -s 3G "$o.raw"
timeout 110 python3 tests/vm/run.py "$o" --gl --systemd --inner "$o.raw" --file linux/fans/org.argonix.policy --file tests/vm/history-settings/root.sh until:ready \
  click:845,1043 wait:2 click:620,298 wait:.5 type:startup wait:1 click:656,393 wait:1 \
  click:1270,380 wait:.6 key:down wait:.2 key:ret wait:1.5 type:first-pass wait:.3 key:ret until:step1 wait:.6 shot:often \
  click:1265,742 wait:1.5 click:1159,454 wait:.5 click:1303,734 wait:1 shot:ask key:ret wait:1.5 shot:out-pw until:step2 wait:.6 shot:out \
  click:1285,742 until:step3 wait:.6 click:1281,582 until:step4 wait:.6 shot:again \
  click:1320,337 wait:1 click:960,629 until:step5 wait:.6 shot:off click:1320,337 until:step6 wait:.6 shot:on done:5 > "$o.log" 2>&1
rm -f "$o.raw"; grep "^PASS\|^FAIL" "$o/root.log"; [ "$(grep -c '^PASS' "$o/root.log")" = 6 ]
