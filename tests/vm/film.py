#!/usr/bin/env python3
"""What a film of run.py shows: film.py OUTDIR. Lists each stretch of the start by brightness and whether the logo is in its place,
and joins pictures from the changes into film.png"""
import pathlib, sys
from PIL import Image, ImageStat
out = pathlib.Path(sys.argv[1]); files = sorted((out/'film').glob('*.ppm')); rows = []; last = None
for f in files:
    try: p = Image.open(f).convert('L')
    except Exception: continue
    w, h = p.size; side = int(h * .13); x, y = (w - side) // 2, int(h * .45 - side / 2)
    whole = ImageStat.Stat(p).mean[0]; logo = ImageStat.Stat(p.crop((x, y, x + side, y + side))).mean[0]
    edge = ImageStat.Stat(p.crop((0, h // 8, w // 4, h // 3))).mean[0]
    rows.append((int(f.stem), f, w, h, round(whole, 1), round(logo, 1), round(edge, 1)))
seen = None; picks = []
for i, r in enumerate(rows):
    key = r[2:]
    if seen is None or r[2:4] != seen[2:4] or any(abs(a - b) > 1.5 for a, b in zip(r[4:], seen[4:])):
        print(f'{r[0]:6} ms  {r[2]}x{r[3]}  all {r[4]:6}  logo {r[5]:6}  edge {r[6]:6}'); picks.append(r); seen = r
print(len(rows), 'pictures', len(picks), 'changes')
picks = picks[::max(1, len(picks) // 40 + 1)] if len(picks) > 40 else picks
n = 8; W, H = 320, 200; sheet = Image.new('RGB', (n * W, (len(picks) + n - 1) // n * H))
for i, r in enumerate(picks): sheet.paste(Image.open(r[1]).convert('RGB').resize((W - 4, H - 4)), (i % n * W, i // n * H))
sheet.save(out/'film.png')
