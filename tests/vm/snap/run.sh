#!/bin/bash
# Windows dropped at the edges of the screen, and dragged away again, seen in the pictures of a VM. About half a minute.
top=$(cd "$(dirname "$0")/../../.." && pwd); o=$top/build/run/snap; t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
echo 'sleep 45; echo done' > "$t/root.sh"; rm -rf "$o"
# the Terminal's title bar is at 400,633 and in a snapped window at the top
timeout 400 python3 "$top/tests/vm/run.py" "$o" --systemd --size 1920x1200 --file "$t/root.sh" wait:15 \
	drag:400,633,0,600 wait:1 shot:left drag:480,40,960,400 wait:1 shot:free drag:960,400,1919,600 wait:1 shot:right \
	drag:1440,40,900,400 wait:1 drag:900,400,960,0 wait:1 shot:full drag:960,40,900,400 wait:1 drag:900,400,0,40 wait:1 shot:corner > "$t/log" 2>&1
"$top/scripts/env.sh" python3 - "$o" <<'P'
import sys
from PIL import Image
# places inside the black part of the Terminal, and places that show the wallpaper
want = { 'left': ([(5, 600), (950, 1000)], [(970, 600), (1900, 600)]), 'free': ([(900, 700)], [(5, 600), (1900, 600)]),
         'right': ([(970, 600), (1910, 1000)], [(950, 600), (5, 600)]), 'full': ([(5, 600), (1910, 600)], []),
         'corner': ([(5, 500), (950, 500)], [(500, 800), (970, 500)]) }
bad = 0
for name, (inside, outside) in want.items():
    p = Image.open(f'{sys.argv[1]}/{name}.png').convert('RGB')
    ok = all(max(p.getpixel(at)) < 60 for at in inside) and all(max(p.getpixel(at)) > 100 for at in outside)
    print('PASS' if ok else 'FAIL', name); bad += not ok
sys.exit(bad != 0)
P
