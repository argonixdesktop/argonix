#!/bin/bash
# run.sh OUTDIR [SECONDS]: a graphics driver that comes SECONDS late, 11 without, and takes the display from the firmware. The login
# screen comes at the first try, and the logo is there when the driver takes over and until the login screen. ARGON_STAGE for another build
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); f=$(mktemp -d); trap 'rm -rf "$f"' EXIT
echo "${2:-$(cat "$t/late-gpu")}" > "$f/late-gpu"
timeout 75 python3 "$top/tests/vm/run.py" "$o" --login --file "$f/late-gpu" --file "$t/root.sh" film:20 done:22
cat "$o/root.log"
python3 - "$o" <<'P'
import pathlib, sys
from PIL import Image, ImageStat
rows = []
for f in sorted((pathlib.Path(sys.argv[1])/'film').glob('*.ppm')):
    p = Image.open(f).convert('L'); w, h = p.size
    rows.append((int(f.stem), w == 1920, ImageStat.Stat(p.crop((int(w * .46), int(h * .38), int(w * .54), int(h * .52)))).mean[0] > 20))
# the driver's own size, the firmware's picture is smaller
came = next((t for t, own, _ in rows if own), None)
if came is None: sys.exit('FAIL: the driver never had the display')
before = [logo for t, own, logo in rows if came - 500 < t < came]; gone = [t for t, own, logo in rows if t >= came and not logo]
print('PASS' if before and sum(before) > len(before) * .8 else 'FAIL', f'the logo is there before the driver takes over: {sum(before)} of {len(before)} pictures')
# one or two pictures while the display changes its size
print('PASS' if len(gone) < 4 else 'FAIL', f'and stays: gone in {len(gone)} of {sum(t >= came for t, *_ in rows)} pictures')
P
rm -rf "$o/film"
