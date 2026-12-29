#!/bin/sh
# picks files on the desktop with the keys and a band and compresses them. Usage: run.sh OUTDIR, inside build/
o=$(realpath -m "$1"); cd "$(dirname "$0")/../../.." || exit
x=1860
timeout 100 python3 tests/vm/run.py "$o" --gl --systemd --file tests/vm/desktop-select/root.sh until:ready wait:1 shot:icons \
  click:$x,65 wait:.6 hold:ctrl click:$x,273 release:ctrl wait:.3 shot:control rclick:$x,273 wait:.7 shot:menu click:1780,314 until:step1 wait:2.6 \
  click:$x,169 wait:.6 hold:shift click:$x,377 release:shift wait:.3 shot:shift rclick:$x,377 wait:.7 shot:menu2 click:1780,418 until:step2 wait:2.6 \
  down:1700,40 glide:1700,40,1900,290 wait:.3 shot:band wait:3 shot:band2 up: wait:.6 hold:ctrl click:$x,585 release:ctrl wait:.3 shot:both rclick:$x,585 wait:.7 click:1780,626 until:step3 wait:2.6 click:$x,481 wait:.6 key:ret wait:.8 shot:rename key:ctrl+a type:renamed.txt key:ret until:step4 click:400,512 wait:.5 'type:echo yes > /tmp/typed' key:ret until:step5 shot:end > "$o.log" 2>&1
grep "^PASS\|^FAIL" "$o/root.log"; [ "$(grep -c '^PASS' "$o/root.log")" = 5 ]
