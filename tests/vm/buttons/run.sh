#!/bin/bash
# The three buttons of a window: also hit next to them, green there and back, and the first press on a window behind another only brings it
# to the front. Seen in the pictures of a VM, about half a minute
top=$(cd "$(dirname "$0")/../../.." && pwd); o=$top/build/run/buttons; t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
echo 'sleep 50; echo done' > "$t/root.sh"; rm -rf "$o"
# the Terminal is at 80,500 with its buttons at 94, 114 and 134, maximized they are at 14, 34 and 54. The Calculator opens from the Dock
timeout 110 python3 "$top/tests/vm/run.py" "$o" --systemd --size 1920x1080 --file "$t/root.sh" wait:13 shot:start \
	click:142,520 wait:1 shot:large click:300,40 wait:1 down:300,40 wait:.1 move:302,42 wait:.1 up: wait:1 shot:missed click:54,40 wait:1 shot:back \
	click:792,1042 wait:3 shot:behind click:114,514 wait:1 shot:front click:114,514 wait:1 shot:small \
	click:900,1042 wait:1.5 shot:again click:134,514 wait:1 drag:300,40,900,300 wait:1 shot:dragged shot:closed wait:1 shot:closed > "$t/log" 2>&1
"$top/scripts/env.sh" python3 - "$o" <<'P'
import sys
from PIL import Image
bad = 0
def check(name, ok, more=''):
    global bad; bad += not ok; print('PASS' if ok else 'FAIL', name, '' if ok else more)
def at(shot, x, y): return Image.open(f'{sys.argv[1]}/{shot}.png').convert('RGB').getpixel((x, y))
dark = lambda c: max(c) < 60
def colours(shot, x, y):
    r, g = at(shot, x, y), at(shot, x + 40, y)
    return r[0] > r[1] + 60 and g[1] > g[0] + 60
grey = lambda shot, x, y: max(at(shot, x, y)) - min(at(shot, x, y)) < 25
window = lambda shot: dark(at(shot, 90, 900)) and dark(at(shot, 700, 900)) and not dark(at(shot, 740, 900))
check('at first', window('start') and colours('start', 94, 514))
check('green next to its dot maximizes', dark(at('large', 1900, 600)) and colours('large', 14, 40))
check('a press beside the buttons changes nothing', dark(at('missed', 1900, 600)) and colours('missed', 14, 40))
check('green goes back to the place from before', window('back') and colours('back', 94, 514))
check('behind another window they are grey', window('behind') and grey('behind', 94, 514), at('behind', 94, 514))
check('the first press on yellow only brings it to the front', window('front') and colours('front', 94, 514))
check('the second one minimizes', not dark(at('small', 90, 900)))
check('back from the Dock', window('again') and colours('again', 94, 514))
check('red closes', not dark(at('closed', 90, 900)))
sys.exit(bad > 0)
P
