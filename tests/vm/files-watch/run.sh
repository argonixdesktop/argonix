#!/bin/sh
# other programs change the folder a Files window shows. Usage: run.sh OUTDIR, inside build/. Pictures: picked, changed, many, home
o=$(realpath -m "$1"); cd "$(dirname "$0")/../../.." || exit
timeout 110 python3 tests/vm/run.py "$o" --gl --systemd --file tests/vm/files-watch/root.sh until:ready 'type:sh /tmp/o' key:ret until:opened wait:2 \
  click:1110,395 wait:.6 hold:ctrl click:1221,395 release:ctrl wait:.3 shot:picked until:changed wait:2.6 shot:changed rclick:1110,395 wait:.7 shot:menu click:1185,436 until:step1 wait:.5 shot:zipped \
  until:full until:busy wait:1 shot:many until:removed wait:2.6 shot:home > "$o.log" 2>&1
grep -v "^done" "$o/root.log"; cat "$o.log"; grep -q "^PASS" "$o/root.log"
