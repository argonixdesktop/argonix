# screen.py OUTDIR: on the screen itself a menu's lower left corner is where it was opened, its shadow outside of that
import os, sys
from PIL import Image
o = sys.argv[1]
def box(name, colour, area):
    im = Image.open(f'{o}/{name}.png').convert('RGB').crop(area); px = im.load()
    at = [(x, y) for y in range(im.height) for x in range(im.width) if px[x, y] == colour]
    return at and (min(x for x, y in at) + area[0], min(y for x, y in at) + area[1], max(x for x, y in at) + area[0] + 1, max(y for x, y in at) + area[1] + 1)
def say(ok, *what): print('PASS:' if ok else 'FAIL:', *what)
end = box('up', (0x40, 0x40, 0x40), (900, 0, 910, 1080))[1] + int(next(l for l in open(f'{o}/root.log') if l.startswith('expect')).split()[2])
b = box('up', (0x20, 0x60, 0xc0), (0, 0, 1920, 1080)); s = box('up', (0xc0, 0x20, 0x20), (200, 100, 700, 1000))
say(b == (300, end - 400, 560, end), 'the menu is there on the screen', b)
say(s and b and s == (276, b[1] - 12, 584, b[3] + 12), 'with its shadow around it', s)
# Chrome's is white, opened at 900 930. Its shadow and round corners are not
if os.path.exists('/opt/google/chrome'):
    # the pointer has a white edge too, so the sides are looked for above it and the end beside it
    b = box('chrome', (255, 255, 255), (700, 250, 1500, 900)); e = box('chrome', (255, 255, 255), (950, 250, 1150, 990))
    say(b and e and abs(b[0] - 900) < 3 and abs(e[3] - 931) < 3, "Chrome's menu ends at the pointer", b, e)
