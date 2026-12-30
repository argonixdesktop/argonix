#!/bin/bash
# run.sh OUTDIR: the Dock at the left and right, moved with Settings, hidden since login at the bottom and beside another display, and programs opened at login
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); w=$(mktemp -d); trap 'rm -rf "${w:?}"' EXIT
vm() { local n=$1 e=$2; shift 2; mkdir "$w/$n"; echo "$e" > "$w/$n/edge"; timeout 100 python3 "$top/tests/vm/run.py" "$o-$n" --gl --systemd --file "$t/root.sh" --file "$w/$n/edge" "$@" > "$w/$n/said" 2>&1 & }
vm left left until:ready wait:1 shot:rest move:37,372 wait:1 shot:wave rclick:37,372 wait:1 shot:list click:130,429 wait:1 shot:menu until:settings wait:.5 click:1293,348 wait:.6 click:1293,392 wait:2 shot:last done:10
vm bottom bottom until:ready wait:1 shot:gone move:900,1079 wait:1.5 shot:back move:900,300 wait:1.5 shot:left wait:.2 shot:last done:10
vm right right --outputs 2 until:ready wait:1 shot:gone move:1916,500 wait:1.5 shot:back move:900,300 wait:1.5 shot:left wait:.2 shot:last done:10
wait
"$top/scripts/env.sh" python3 - "$o" <<'P'
import sys
from PIL import Image, ImageChops
o = sys.argv[1]
def part(n, box):
    p = Image.open(f'{o}-{n}.png').convert('RGB'); k = p.height / 1080 if p.width < 4000 else p.width / (1920 + 1706.67)
    return p.crop([round(x * k) for x in box]).resize((200, 200))
def far(a, b, box): return sum(ImageChops.difference(part(a, box), part(b, box)).convert('L').histogram()[24:]) / 40000
l, r, b = (6, 240, 66, 840), (1854, 240, 1914, 840), (560, 1000, 1360, 1070)
bad = False
for what, good in (('Settings moves it from the left', far('left/rest', 'left/last', l) > .5), ('to the right', far('left/rest', 'left/last', r) > .5),
                   ('hidden at login it comes at the bottom', far('bottom/gone', 'bottom/back', b) > .3), ('and goes', far('bottom/gone', 'bottom/left', b) < .05),
                   ('and at the right, beside another display', far('right/gone', 'right/back', r) > .3), ('and goes there', far('right/gone', 'right/left', r) < .05)):
    print('PASS:' if good else 'FAIL:', what); bad |= not good
sys.exit(bad)
P
bad=$?
for n in left bottom right; do grep '^PASS\|^FAIL' "$o-$n/root.log"; if grep -q '^FAIL' "$o-$n/root.log" || ! grep -q '^done' "$o-$n/root.log"; then bad=1; fi; done
exit $bad
