#!/bin/bash
# run.sh OUTDIR: each display shows one logo at a shutdown, whatever the others measure. ARGON_STAGE for another build
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 100 python3 "$top/tests/vm/run.py" "$o" --login --outputs 2 --gpus 2 --size 1920x1080 --others 1024x768 --file "$t/root.sh" wait:14 type:first-pass key:ret until:up shot:one shot2:two until:ask shot:three shot2:four done:10
python3 - "$o" <<'P'
# the rows and columns with anything bright, as runs: one run each is one logo in its place
import subprocess, sys
for n in 'one', 'two':
    f = f'{sys.argv[1]}/{n}.png'; w, h = map(int, subprocess.check_output(['ffprobe', '-v', 'error', '-show_entries', 'stream=width,height', '-of', 'csv=p=0', f], text=True).strip().split(','))
    d = subprocess.check_output(['ffmpeg', '-v', 'error', '-i', f, '-f', 'rawvideo', '-pix_fmt', 'gray', '-'])
    ys = [y for y in range(h) if max(d[y * w:y * w + w]) > 24]; xs = [x for x in range(w) if max(d[x::w]) > 24]
    if not ys: print(f'FAIL: {n} ({w}x{h}) is black'); continue
    side, wide = ys[-1] - ys[0] + 1, xs[-1] - xs[0] + 1; mx, my = (xs[0] + xs[-1]) / 2 / w, (ys[0] + ys[-1]) / 2 / h
    ok = side <= h * .135 and wide <= h * .135 and abs(mx - .5) < .02 and abs(my - .45) < .03
    print('PASS' if ok else 'FAIL', f'{n} {w}x{h}: {wide}x{side} around {mx:.3f},{my:.3f}')
P
