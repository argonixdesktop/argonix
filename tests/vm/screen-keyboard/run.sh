#!/bin/bash
# run.sh OUTDIR: the on-screen keyboard of Settings, Accessibility: turned on, typed with the mouse and turned off, there again after
# the compositor started again, on the login screen, and locked on a tablet, where it still only comes without the keyboard
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); mkdir -p "$o"
for n in type again tablet login; do mkdir -p "$o/s-$n"; { echo "case=$n"; cat "$t/root.sh"; } > "$o/s-$n/root.sh"; done
taps() { python3 - "$@" <<'P'
import sys
rows = [['esc', *'`1234567890-=', 'back'], [('tab', 1.5), *'qwertyuiop[]', ('\\', 1.5)], [('caps', 1.75), *"asdfghjkl;'", ('ret', 2.25)], [('shift', 2.25), *'zxcvbnm,./', ('rshift', 2.75)], [('ctrl', 1.25), ('super', 1.25), ('alt', 1.25), (' ', 5), ('altgr', 1.25), 'l', 'd', 'u', 'r', 'hide']]
w = {}
for r, row in enumerate(rows):
    at = 0
    for k in row:
        k, u = k if isinstance(k, tuple) else (k, 1); w.setdefault(k, (int(3 + (at + u / 2) * 127.6), int(663 + (r + .5) * 82.8))); at += u
print(*(f'click:{w[k][0]},{w[k][1]}' for k in [*sys.argv[1], *sys.argv[2:]]))
P
}
run() { timeout 100 python3 "$top/tests/vm/run.py" "$o/$1" --gl "${@:2}" --file "$o/s-$1/root.sh" > "$o/$1.log" 2>&1 & }
pane='click:845,1043 wait:3 click:620,298 wait:.7 type:screen wait:1.5 click:632,449 wait:1.2 drag:1364,340,1364,845 wait:1 shot:before click:1320,797 wait:2 shot:on'
run type --systemd --env ARGONIX_CHASSIS=3 until:ready $pane click:300,900 wait:.6 click:1872,1032 wait:1 shot:open $(IFS=; taps 'touch /tmp/typed' ret) wait:1 shot:typed $(taps '' hide) wait:1 click:1320,797 wait:1.5 shot:off shot:checked done:20
run again --systemd --env ARGONIX_CHASSIS=10 until:ready $pane shot:restart until:back shot:after done:20
run tablet --systemd --env ARGONIX_CHASSIS=31 until:ready $pane shot:restart until:back shot:after done:20
run login --login --env ARGONIX_CHASSIS=3 until:ready wait:1 shot:before click:1872,1032 wait:1 shot:open $(taps first-pass ret) wait:8 shot:after done:30
wait
"$top/scripts/env.sh" python3 - "$o" <<'P'
import sys
from PIL import Image
o = sys.argv[1]
def circle(p):
    im = Image.open(f'{o}/{p}.png').convert('RGB'); return all(sum(im.getpixel(q)) < 200 for q in ((1850, 1032), (1894, 1032), (1872, 1008)))
def keys(p):
    im = Image.open(f'{o}/{p}.png').convert('RGB'); return sum(im.getpixel((x, 1070))[2] < 90 for x in range(20, 1900, 20)) > 85
def check(what, ok): print('PASS:' if ok else 'FAIL:', what)
check('no button before', not circle('type/before')); check('its button once it is on', circle('type/on')); check('the keyboard opens with the mouse', keys('type/open'))
check('gone when it is off', not circle('type/off') and not keys('type/off'))
check('there again after a new start', circle('again/after'))
check('a tablet with its keyboard has no button', not circle('tablet/before') and not circle('tablet/on')); check('nor when a setting says so', not circle('tablet/after'))
check('the login screen has the button', circle('login/before') and not keys('login/before')); check('and the keyboard', keys('login/open'))
P
grep -hE 'PASS|FAIL|Error' "$o"/{type,again,tablet,login}/root.log; for n in type again tablet login; do grep -q '^done' "$o/$n/root.log" || echo "FAIL: $n did not end"; done
