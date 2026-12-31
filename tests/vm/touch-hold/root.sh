# a finger held still is a right click, on any computer with a touchscreen. The window comes up in the middle: is found by its colour
python3 - <<'P'
import fcntl, os, struct, subprocess, time
W, H = 1920, 1080
os.system('modprobe uinput'); f = os.open('/dev/uinput', os.O_WRONLY)
for t, codes in {1: [0x14a], 3: [0, 1, 0x2f, 0x35, 0x36, 0x39]}.items():
    fcntl.ioctl(f, 0x40045564, t)
    for c in codes: fcntl.ioctl(f, {1: 0x40045565, 3: 0x40045567}[t], c)
fcntl.ioctl(f, 0x4004556e, 1); hi = [0] * 64
for c, m in ((0, 4095), (1, 4095), (0x2f, 9), (0x35, 4095), (0x36, 4095), (0x39, 65535)): hi[c] = m
os.write(f, struct.pack('80sHHHHI', b'test touchscreen', 3, 1, 1, 1, 0) + struct.pack('64i', *hi) + bytes(256 + 512)); fcntl.ioctl(f, 0x5501)
def ev(*e):
    for t, c, v in (*e, (0, 0, 0)): os.write(f, struct.pack('qqHHi', 0, 0, t, c, v))
n = 0
def place(x, y): X, Y = int(x * 4096 / W), int(y * 4096 / H); return (3, 0x35, X), (3, 0x36, Y)
def down(x, y, slot=0):
    global n
    n += 1; ev((3, 0x2f, slot), (3, 0x39, n), *place(x, y), (1, 0x14a, 1))
def to(x, y, slot=0): ev((3, 0x2f, slot), *place(x, y))
def up(slot=0, last=True): ev((3, 0x2f, slot), (3, 0x39, -1), *([(1, 0x14a, 0)] if last else []))
def shot(n):
    open(f'/out/{n}.want', 'w').close()
    for _ in range(80):
        if os.path.exists(f'/out/{n}.png'): break
        time.sleep(.1)
while subprocess.call(['pgrep', '-x', 'Terminal'], stdout=subprocess.DEVNULL): time.sleep(.2)
time.sleep(5); pid = subprocess.check_output(['pgrep', '-x', 'Terminal'], text=True).split()[0]
env = dict(l.split('=', 1) for l in open(f'/proc/{pid}/environ').read().split('\0') if '=' in l)
from PIL import Image
def run(kind):
    log = f'/tmp/{kind}.log'; p = subprocess.Popen(['setpriv', '--reuid=1000', '--regid=1000', '--clear-groups', '/out/client', kind, log], env={k: env[k] for k in ('WAYLAND_DISPLAY', 'XDG_RUNTIME_DIR', 'HOME')})
    time.sleep(2.5); shot('window-' + kind); im = Image.open(f'/out/window-{kind}.png').convert('RGB')
    spots = [(x, y) for y in range(40, 1000, 20) for x in range(20, 1900, 20) if im.getpixel((x, y)) == (0x40, 0x40, 0x40)]
    x, y = [sum(v) // len(spots) for v in zip(*spots)]; print(kind, 'window around', x, y)
    def does(what, want, act):
        os.truncate(log, 0); act(); time.sleep(.3); got = open(log).read().replace('\0', '').split()
        got = [g for i, g in enumerate(got) if i == 0 or g != got[i - 1] or g not in ('move', 'slide')]
        ok = got in want; print('PASS' if ok else 'FAIL', kind + ':', what, '' if ok else f'got {got}', flush=True)
    def tap(): down(x, y); time.sleep(.08); up()
    def slow(): down(x, y); time.sleep(.38); up()
    def hold(): down(x, y); time.sleep(.2); to(x + 4, y + 3); time.sleep(.5); to(x + 60, y); time.sleep(.1); up()
    def drag(): down(x, y); time.sleep(.1); to(x + 30, y); time.sleep(.6); to(x + 60, y); time.sleep(.1); up()
    def two(): down(x, y); time.sleep(.1); down(x + 90, y, 1); time.sleep(.7); up(1, False); time.sleep(.05); up()
    if kind == 'mouse':
        m = lambda *l: [list(l), ['move', *l]]
        does('a tap is a click', m('left+', 'left-'), tap); does('a slow tap too', m('left+', 'left-'), slow)
        does('held is a right click, and nothing after it', m('right+', 'right-'), hold)
        does('moved it drags', m('left+', 'move', 'left-'), drag); does('two fingers are no right click', m('left+', 'left-'), two)
        does('a tap after all that', m('left+', 'left-'), tap)
    else:
        does('a tap stays a touch', [['down', 'up']], tap); does('a slow tap too', [['down', 'up']], slow)
        does('held is a right click', [['down', 'slide', 'cancel', 'right+', 'right-'], ['down', 'slide', 'cancel', 'move', 'right+', 'right-']], hold)
        does('moved it slides', [['down', 'slide', 'up']], drag); does('two fingers are no right click', [['down', 'down', 'up', 'up']], two)
        does('a tap after all that', [['down', 'up']], tap)
    p.terminate(); p.wait(); time.sleep(.7)
run('mouse'); run('touch')
down(1500, 500); time.sleep(.1); up(); time.sleep(.5); shot('desktop-tap'); down(1500, 500); time.sleep(.6); up(); time.sleep(.8); shot('desktop-held')
from PIL import ImageChops
d = ImageChops.difference(*(Image.open(f'/out/desktop-{k}.png').convert('RGB').crop((1300, 300, 1900, 900)) for k in ('tap', 'held'))).getbbox()
print('PASS' if d and d[2] - d[0] > 80 and d[3] - d[1] > 60 else 'FAIL', 'the desktop shows its menu', d)
P
echo done
