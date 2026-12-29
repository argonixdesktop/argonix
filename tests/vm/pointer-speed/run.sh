#!/bin/bash
# run.sh OUTDIR: the slider in Settings changes how far a mouse moves the pointer, at once and after the compositor started again
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); b=$(mktemp -d)
"$top/scripts/env.sh" clang -Wall -Wno-unused-result -o "$b/mouse" "$t/mouse.c" || exit 1
timeout 300 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --file "$t/root.sh" --file "$b/mouse" until:ready \
    click:845,1043 wait:3 click:620,298 wait:.7 type:pointer wait:1.5 click:656,393 wait:1.5 \
    move:1500,300 wait:.5 shot:go-usual until:moved-usual shot:usual \
    drag:1237,309,1345,309 wait:1 move:1500,300 wait:.5 shot:go-fast until:moved-fast shot:fast shot:go-again until:back move:1400,350 move:1500,300 wait:.5 shot:placed until:moved-again shot:again done:20
"$top/scripts/env.sh" python3 - "$o" <<'P'
import sys
from PIL import Image, ImageChops
def moved(a, b):
    a, b = (Image.open(f'{sys.argv[1]}/{n}.png').convert('RGB').crop((1450, 250, 1920, 360)) for n in (a, b))
    d = ImageChops.difference(a, b).convert('L').point(lambda v: 255 * (v > 60)); x0, _, x1, _ = d.getbbox() or (0, 0, 0, 0)
    return x1 - x0
one, two, three = moved('go-usual', 'usual'), moved('go-fast', 'fast'), moved('placed', 'again')
print('PASS:' if one and two > one + 200 else 'FAIL:', f'the slider makes the pointer faster ({one} and {two} points with it)')
print('PASS:' if abs(three - two) < 30 else 'FAIL:', f'still so after the compositor started again ({three})')
P
cat "$o/root.log"
