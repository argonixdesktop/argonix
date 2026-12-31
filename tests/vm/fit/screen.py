# where the coloured part of each window is in the pictures, and what is left of the wallpaper around it
import sys
from PIL import Image
o = sys.argv[1]; bad = 0
def box(n, c):
    p = Image.open(f'{o}/{n}.png').convert('RGB'); w, h = p.size; q = p.load()
    at = [(x, y) for y in range(0, h) for x in range(0, w, 2) if all(abs(a - b) < 6 for a, b in zip(q[x, y], c))]
    # rows with little of it are icons in the Dock
    rows = {}
    for _, y in at: rows[y] = rows.get(y, 0) + 1
    at = [(x, y) for x, y in at if rows[y] > 180]
    return at and (min(x for x, _ in at), min(y for _, y in at), max(x for x, _ in at) + 1, max(y for _, y in at) + 1), (w, h)
green, blue = (0x20, 0xa0, 0x40), (0x30, 0x60, 0xb0)
for n, c, size in (('big', green, None), ('bigstrip', green, None), ('tall', green, None), ('usual', green, (500, 400)), ('grown', green, (500, 400)), ('grown2', green, None), ('xbig', blue, None), ('xedge', blue, (600, 400)), ('xownbig', blue, None), ('xownedge', blue, (600, 400)), ('appkit', green, None)):
    b, (w, h) = box(n, c)
    # below the menu bar, above the Dock: the Dock is not hidden by it and its place at the bottom shows no window
    ok = b and b[1] >= 26 and b[3] <= h - 60 and b[2] <= w and b[0] >= 0 and (not size or abs(b[2] - b[0] - size[0]) <= 2 and abs(b[3] - b[1] - size[1]) <= 2)
    print('PASS' if ok else 'FAIL', n, b); bad += not ok
sys.exit(bad != 0)
