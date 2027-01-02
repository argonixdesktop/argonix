#!/bin/bash
# run.sh OUTDIR: windows of Android programs, pretended ones: full screen with F11, resized, as a tablet, and under others. Four VMs, a minute
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); b=$(mktemp -d); trap 'rm -rf "$b"' EXIT; mkdir -p "$o"
w=$(find "$top/build/deps" /usr/share/wayland-protocols -name xdg-shell.xml 2> /dev/null | grep 'stable/xdg-shell/xdg-shell.xml' | head -1)
wayland-scanner client-header "$w" "$b/xdg-shell-client-protocol.h" && wayland-scanner private-code "$w" "$b/a.c" && cc -w -D_GNU_SOURCE -O1 -I"$b" -o "$b/client" "$t/client.c" "$b/a.c" -lwayland-client || exit 1
touch "$b/keep-terminal"
vm() { timeout 110 python3 "$top/tests/vm/run.py" "$@"; }
( vm "$o/one" --gl --systemd --size 1280x800 --file "$t/root.sh" --file "$b/client" \
    until:org.slow.up shot:slow key:f11 wait:4 shot:slow-full key:f11 wait:4 shot:slow-back touch:org.slow.end \
    until:org.anew.up shot:anew drag:942,523,1042,623 wait:2.5 shot:anew-larger key:f11 wait:2.5 shot:anew-full key:f11 wait:2.5 shot:anew-back touch:org.anew.end \
    until:com.android.vending.up wait:1 shot:store touch:com.android.vending.end done:20 > "$o/one.log" 2>&1 ) &
# the pointer is at its places on the first display, the mouse takes it to the second: the same way twice, the first time with the Terminal
( vm "$o/two" --gl --systemd --outputs 2 --size 1280x800 --others 1280x800 --file "$t/root.sh" --file "$b/client" --file "$b/keep-terminal" \
    until:org.two.up shot:before click:200,500 wait:1 shot:front touch:again wait:2 shot:again \
    down:200,233 wait:.2 rel:1400,0 wait:.2 up: wait:1 shot:moved click:640,300 wait:.5 key:f11 wait:2 shot:full \
    move:200,233 wait:.2 rel:1400,0 wait:.5 press: wait:.2 glide:500,300,300,300 wait:.2 up: wait:1 shot:over touch:org.two.end done:20 > "$o/two.log" 2>&1 ) &
# against the top bar, which makes it fill the screen, then minimized, and made anew by Android while it is
touch "$b/only-minimize"
( vm "$o/min" --gl --systemd --size 1280x800 --file "$t/root.sh" --file "$b/client" --file "$b/only-minimize" \
    until:org.min.up shot:start down:600,108 wait:.2 rel:0,-50 wait:.1 rel:0,-300 wait:.3 up: wait:2.5 shot:top \
    click:34,40 wait:1.5 shot:gone touch:again wait:2 shot:still click:822,760 wait:2 shot:dock touch:org.min.end done:20 > "$o/min.log" 2>&1 ) &
# let go just below the top edge: the title bar stays under the menu bar, not behind it, and yellow works at the first press
( vm "$o/under" --gl --systemd --size 1280x800 --file "$t/root.sh" --file "$b/client" --file "$b/only-minimize" \
    until:org.min.up down:600,108 wait:.1 glide:600,108,600,8 wait:.3 up: wait:1 shot:top click:374,39 wait:1 shot:gone touch:org.min.end done:20 > "$o/under.log" 2>&1 ) &
wait
"$top/scripts/env.sh" python3 - "$o" <<'P'
import sys
from PIL import Image
o = sys.argv[1]; bad = 0
def check(name, ok, more=''):
    global bad; bad += not ok; print('PASS' if ok else 'FAIL', name, '' if ok else more)
def at(shot, *places): p = Image.open(f'{o}/{shot}.png').convert('RGB'); k = p.height / 800; return [p.getpixel((int(x * k), int(y * k))) for x, y in places]
green = lambda c: c[1] > 130 and c[0] < 70 and c[2] < 100
dark = lambda c: max(c) < 70
def placed(name): return [tuple(map(int, l.split()[2:])) for l in open(f'{o}/{name}.txt') if l.startswith('place ')]
corners = [(4, 10), (1270, 10), (10, 790), (1270, 790)]
for n in ('slow', 'anew'):
    c = at(f'one/{n}-full', *corners); check(f'{n}: F11 fills the display', all(map(green, c)), c); c = at(f'one/{n}-back', *corners); check(f'{n}: and back', not any(map(green, c)), c)
p = placed('one/org.anew'); check('a window made anew gets the size it was dragged to', any(abs(w - 700) < 9 and abs(h - 500) < 9 for w, h, _, _ in p), p)
c = at('one/anew-larger', *corners); check('and does not fill the display', not any(map(green, c)), c)
for n in ('one/org.anew', 'two/org.two'):
    # the very first window has no name yet when it comes, here outside of Waydroid's container
    f = [l.strip() for l in open(f'{o}/{n}.txt') if l.startswith('focus')]; check(f'{n}: the keyboard comes after the first picture', 'focus early' not in f[1:] and (n != 'one/org.anew' or 'focus' in f[1:]), f)
p = placed('one/com.android.vending'); check('the Play Store is as wide as on a tablet', p and p[-1][0] > 1000, p)
for s, n in (('two/front', 'a click brings the Terminal to the front'), ('two/again', 'one made anew stays behind it')): c = at(s, (400, 400)); check(n, dark(c[0]), c)
c = at('two/full', *corners); check('full screen with the focus', all(map(green, c)), c)
c = at('two/over', (500, 500), (1200, 400)); check('a window dragged over a full screen one is seen', dark(c[0]) and green(c[1]), c)
c = at('min/top', (640, 300), (300, 600)); check('dragged to the top bar it fills the screen', all(map(green, c)), c)
for n, w in (('gone', 'yellow minimizes it there'), ('still', 'and it stays minimized when Android makes it anew')): c = at(f'min/{n}', (640, 300), (300, 600), (640, 400)); check(w, not any(map(green, c)), c)
c = at('min/dock', (640, 300), (300, 600)); check('the Dock brings it back as large as it was', all(map(green, c)), c)
c = at('under/top', (420, 30), (420, 60)); check('dragged up, its title bar stays below the menu bar', min(c[0]) > 200 and max(c[0]) - min(c[0]) < 8 and green(c[1]), c)
c = at('under/gone', (420, 60), (640, 300)); check('and yellow works at the first press', not any(map(green, c)), c)
sys.exit(bad > 0)
P
