#!/usr/bin/env python3
# compare.py A.png B.png: whether the Terminal windows in both pictures are the same
import sys
from PIL import Image, ImageChops
a, b = [Image.open(f).convert('RGB').crop((80, 528, 720, 960)) for f in sys.argv[1:3]]
box = ImageChops.difference(a, b).getbbox()
print('PASS: the same picture' if not box else f'FAIL: different in {box}'); sys.exit(bool(box))
