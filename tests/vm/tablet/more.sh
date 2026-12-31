#!/bin/bash
# more.sh OUTDIR: a start without the keyboard, the panel's own picture, and the login screen. Look at the pictures
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); mkdir -p "$o"
run() { timeout 100 python3 "$top/tests/vm/run.py" "$o/$1" "${@:2}" --env ARGONIX_CHASSIS=${chassis:-32}; }
mkdir -p "$o/a" "$o/b" "$o/c"; cp "$t/other.sh" "$o/c/root.sh"; cp "$t/raw.sh" "$o/a/root.sh"; cp "$t/login.sh" "$o/b/root.sh"
# 10 is a laptop, 3 a desktop
for n in 10 3; do chassis=$n run other-$n --systemd --gl --file "$o/c/root.sh" done:50 & done
run raw --systemd --file "$o/a/root.sh" --file "$t/motion.py" --env ARGONIX_TABLET_SENSOR=/tmp/accel until:left shot:left until:right shot:right done:20 &
# the keys of first-pass on 1920x1080
taps=$(python3 - <<'P'
rows = [['esc', *'`1234567890-=', 'back'], [('tab', 1.5), *'qwertyuiop[]', ('\\', 1.5)], [('caps', 1.75), *"asdfghjkl;'", ('ret', 2.25)], [('shift', 2.25), *'zxcvbnm,./', ('rshift', 2.75)]]
w = {}
for r, row in enumerate(rows):
    at = 0
    for k in row:
        k, u = k if isinstance(k, tuple) else (k, 1); w[k] = (int(3 + (at + u / 2) * 127.6), int(663 + (r + .5) * 82.8)); at += u
print(*(f'click:{w[k][0]},{w[k][1]}' for k in [*'first-pass', 'ret']))
P
)
run login --login --gl --file "$o/b/root.sh" until:ready shot:login $taps wait:8 shot:after done:30 &
wait; tail -n 20 "$o"/{raw,login,other-10,other-3}/root.log; ! grep -h '^FAIL' "$o"/*/root.log
