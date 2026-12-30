#!/bin/bash
# earlier versions and deleted files in Finder, with the mouse. Usage: run.sh OUTDIR, inside build/
o=$(realpath -m "$1"); cd "$(dirname "$0")/../../.." || exit
timeout 80 python3 tests/vm/run.py "$o" --gl --systemd --file tests/vm/history-window/root.sh until:ready wait:1 \
  rclick:1860,65 wait:.7 click:1719,215 wait:1.2 key:down wait:.5 shot:versions click:1147,755 until:step1 wait:.5 shot:copied click:1251,755 until:step2 until:step3 wait:.8 shot:restored key:esc wait:.5 \
  rclick:1200,700 wait:.7 click:1260,774 wait:1.2 shot:deleted click:1251,755 until:step4 wait:.6 shot:end > "$o.log" 2>&1
grep "^PASS\|^FAIL" "$o/root.log"; [ "$(grep -c '^PASS' "$o/root.log")" = 4 ]
