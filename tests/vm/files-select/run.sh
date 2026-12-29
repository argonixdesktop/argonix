#!/bin/sh
# picks files in a Files window with the keys and a band, moves, compresses and extracts them. Usage: run.sh OUTDIR, inside build/
set -e
o=$(realpath -m "$1"); cd "$(dirname "$0")/../../.."
box=888,395
timeout 100 python3 tests/vm/run.py "$o" --gl --systemd --file tests/vm/files-select/root.sh until:ready 'type:sh /tmp/o' key:ret until:opened wait:2 \
  click:999,395 wait:.6 hold:ctrl click:1221,395 wait:.6 click:999,499 wait:.6 click:1221,499 wait:.6 click:999,499 release:ctrl wait:.3 shot:control drag:1221,499,$box until:step1 wait:.6 \
  click:999,395 wait:.6 hold:shift click:1221,499 wait:.3 shot:long click:888,499 release:shift wait:.3 shot:shift drag:1110,395,$box until:step2 wait:.6 \
  click:999,395 wait:.6 hold:ctrl click:888,499 wait:.6 hold:shift click:1110,499 release:shift release:ctrl wait:.3 shot:both drag:999,499,$box until:step3 wait:.6 \
  down:943,360 glide:943,360,1290,450 wait:.3 shot:band up: wait:.3 shot:banded rclick:1110,420 wait:.7 shot:compress click:1185,461 until:step4 wait:.6 \
  rclick:999,395 wait:.7 shot:extract click:1074,458 until:step5 until:step6 shot:end > "$o.log" 2>&1 || true
grep -h "^PASS\|^FAIL" "$o/root.log" "$o.log" 2>/dev/null | sort -u
python3 tests/vm/files-select/stray.py "$o"/band.png "$o"/banded.png && echo "PASS: no background shows through" || echo "FAIL: background shows through"
[ "$(cat "$o/root.log" | grep -c '^PASS')" = 6 ]
