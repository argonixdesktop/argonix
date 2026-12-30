#!/bin/bash
# run.sh OUTDIR: copying in Terminal by programs and with the mouse, pasting in the same and in another window, before and after a crash
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 118 python3 "$top/tests/vm/run.py" "$o" --systemd --size 1280x800 --file "$t/root.sh" until:up click:400,500 \
    'type:sh /tmp/a; sh /tmp/q; sh /tmp/p; sh /tmp/x' key:ret wait:1 key:ctrl+v wait:.7 key:ret \
    'type:sh /tmp/h' key:ret wait:.7 key:ctrl+v wait:.7 shot:first key:ret 'type:clear; cat /tmp/m' key:ret wait:1 \
    drag:110,256,320,256 wait:.5 shot:chosen key:meta_l+c wait:.5 key:ctrl+u key:ctrl+v wait:.7 key:ret wait:.5 shot:before \
    until:back click:400,500 wait:.5 key:ret 'type:sh /tmp/b' key:ret wait:.7 key:ctrl+v wait:.7 key:ret \
    'type:clear; echo "      touch /tmp/ok-shift"; sleep 60; touch /tmp/bad-interrupt' key:ret wait:1 drag:110,256,320,256 wait:.5 key:ctrl+shift+c wait:.5 \
    key:ctrl+c wait:.7 key:ctrl+v wait:.7 shot:shift key:ret wait:.5 'type:touch /tmp/ok-interrupt' key:ret wait:.5 \
    'type:clear; echo "      touch /tmp/ok-window"' key:ret wait:1 drag:110,256,320,256 wait:.5 key:ctrl+c wait:.5 key:meta_l+n wait:2 \
    key:ctrl+v wait:.7 shot:other key:ret wait:1 \
    shot:end done:15
cat "$o/root.log"; ! grep -q FAIL "$o/root.log" && grep -q "^done" "$o/root.log"
