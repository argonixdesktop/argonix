#!/bin/bash
# run.sh OUTDIR: the Dock goes away with Option-Command-D, comes back at the bottom edge, for a menu and Launchpad, and stays when it is switched off
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 400 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --file "$t/root.sh" until:1 move:900,300 wait:1 shot:kept \
    key:meta_l+alt+d wait:1.5 shot:hidden move:300,1079 wait:.8 shot:back move:900,1040 wait:1 shot:used move:900,300 wait:1.5 shot:gone \
    move:900,1079 wait:.6 rclick:900,1045 wait:1.5 move:900,900 wait:1.5 shot:menu click:1500,500 wait:1.5 shot:closed \
    move:300,1079 wait:.05 move:300,900 wait:1 shot:passed key:meta_l+alt+d wait:1.5 shot:again done:20
"$top/scripts/env.sh" python3 - "$o" <<'P'
import sys, pathlib
from PIL import Image, ImageChops
o = pathlib.Path(sys.argv[1]); box = (560, 1000, 1360, 1080)
part = lambda n: Image.open(o/f'{n}.png').convert('RGB').crop(box)
def far(a, b):
    d = ImageChops.difference(part(a), part(b)).convert('L'); return sum(d.histogram()[24:]) / (800 * 80)
say = lambda what, good, v: print('PASS:' if good else 'FAIL:', what, f'({v:.2f})')
for what, n, there in (('Option-Command-D hides it', 'hidden', False), ('the bottom edge brings it back', 'back', True), ('it stays while it is used', 'used', True),
                       ('it goes when the pointer has left', 'gone', False), ('it stays for its menu', 'menu', True), ('and goes after it', 'closed', False),
                       ('passing the edge does not bring it', 'passed', False), ('Option-Command-D keeps it again', 'again', True)):
    v = far(n, 'gone' if there else 'kept'); say(what, v > .15, v)
P
cat "$o/root.log"
