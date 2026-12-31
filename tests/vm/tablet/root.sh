# a switch for tablet mode, a touchscreen and a motion sensor that do not exist. Read root.log and the pictures
python3 - <<'P'
import fcntl, os, struct, subprocess, time, glob
W, H = 1920, 1080
os.system('modprobe uinput'); 
def device(name, types, abs_=(), prop=None):
    f = os.open('/dev/uinput', os.O_WRONLY)
    sets = {1: 0x40045565, 3: 0x40045567, 5: 0x4004556d}
    for t, codes in types.items():
        fcntl.ioctl(f, 0x40045564, t)
        for c in codes: fcntl.ioctl(f, sets[t], c)
    if prop is not None: fcntl.ioctl(f, 0x4004556e, prop)
    lo, hi = [0] * 64, [0] * 64
    for c, m in abs_: hi[c] = m
    os.write(f, struct.pack('80sHHHHI', name.encode(), 3, 1, 1, 1, 0) + struct.pack('64i', *hi) + struct.pack('64i', *lo) + bytes(512))
    fcntl.ioctl(f, 0x5501); return f
def ev(f, *e):
    for t, c, v in (*e, (0, 0, 0)): os.write(f, struct.pack('qqHHi', 0, 0, t, c, v))
def shot(n):
    open(f'/out/{n}.want', 'w').close()
    for _ in range(80):
        if os.path.exists(f'/out/{n}.png'): break
        time.sleep(.1)
def check(what, ok): print('PASS' if ok else 'FAIL', what, flush=True)
while subprocess.call(['pgrep', '-x', 'Terminal'], stdout=subprocess.DEVNULL): time.sleep(.2)
time.sleep(4)
pid = subprocess.check_output(['pgrep', '-x', 'Terminal'], text=True).split()[0]
env = dict(l.split('=', 1) for l in open(f'/proc/{pid}/environ').read().split('\0') if '=' in l)
def display():
    t = subprocess.run(['setpriv', '--reuid=1000', '--regid=1000', '--clear-groups', '/argon/bin/argon-displays'], env={**{k: env[k] for k in ('WAYLAND_DISPLAY', 'XDG_RUNTIME_DIR', 'HOME')}, 'PATH': '/usr/bin'}, capture_output=True, text=True)
    return (t.stdout + t.stderr).strip()
turned = lambda: int(display().split(' turn ')[1].split()[0])
import sys; sys.path.insert(0, '/out'); import motion
sensor = motion.say; motion.start()
running = lambda: subprocess.call(['pgrep', '-x', 'argonix-tablet'], stdout=subprocess.DEVNULL) == 0
check('the helper runs', running())
switch = device('test switches', {5: [1]})
finger = device('test touchscreen', {1: [0x14a], 3: [0, 1, 0x2f, 0x35, 0x36, 0x39]}, [(0, 4095), (1, 4095), (0x2f, 9), (0x35, 4095), (0x36, 4095), (0x39, 65535)], 1)
time.sleep(2.5); shot('1-laptop')
n = 0
def tap(x, y, hold=.06, w=W, h=H):
    global n
    n += 1; X, Y = int(x * 4096 / w), int(y * 4096 / h)
    ev(finger, (3, 0x2f, 0), (3, 0x39, n), (3, 0x35, X), (3, 0x36, Y), (1, 0x14a, 1), (3, 0, X), (3, 1, Y)); time.sleep(hold)
    ev(finger, (3, 0x39, -1), (1, 0x14a, 0)); time.sleep(.06)
rows = [['esc', *'`1234567890-=', 'back'], [('tab', 1.5), *'qwertyuiop[]', ('\\', 1.5)], [('caps', 1.75), *"asdfghjkl;'", ('ret', 2.25)],
        [('shift', 2.25), *'zxcvbnm,./', ('rshift', 2.75)], [('ctrl', 1.25), ('super', 1.25), ('alt', 1.25), (' ', 5), ('altgr', 1.25), 'l<', 'd<', 'u<', 'r<', 'hide']]
where = {}
for r, row in enumerate(rows):
    at = 0
    for k in row:
        k, u = k if isinstance(k, tuple) else (k, 1)
        where[k] = (3 + (at + u / 2) * (W - 6) / 15, H - 420 + 3 + (r + .5) * (420 - 6) / 5); at += u
def text(s):
    for ch in s:
        if ch.isupper(): tap(*where['shift']); ch = ch.lower()
        tap(*where[ch])
ev(switch, (5, 1, 1)); time.sleep(1); shot('2-button')
check('turning the sensor needs no turn yet', turned() == 0)
tap(W - 48, H - 48); time.sleep(1); shot('3-keyboard')
# the terminal stood at 500 to 960 and the keyboard begins at 660
text('touch /tmp/Typed'); tap(*where['shift']); shot('4-shift'); tap(*where['shift']); shot('5-shift-kept'); text('ab'); tap(*where['shift']); text('c'); tap(*where['ret']); time.sleep(1)
print('  typed:', glob.glob('/tmp/T*')); check('typing with fingers', os.path.exists('/tmp/TypedABc'))
os.system('rm -f /tmp/Typed*')
text('sleep 30'); tap(*where['ret']); time.sleep(.5); tap(*where['ctrl']); tap(*where['c']); time.sleep(.3); text('touch /tmp/after'); tap(*where['ret']); time.sleep(1)
check('control-c', os.path.exists('/tmp/after'))
tap(*where['hide']); time.sleep(1); shot('6-hidden')
from PIL import Image
pixel = lambda n, x, y: Image.open(f'/out/{n}.png').convert('RGB').getpixel((x, y))
dark = lambda p: sum(p) < 150
check('the window moves up', dark(pixel('3-keyboard', 400, 300)) and dark(pixel('3-keyboard', 400, 640)))
check('and back', not dark(pixel('6-hidden', 400, 300)) and dark(pixel('6-hidden', 400, 940)))
session = subprocess.check_output("loginctl list-sessions --no-legend | awk '$3==\"tester\"{print $1; exit}'", shell=True, text=True).strip()
locked = lambda: os.path.exists(env['XDG_RUNTIME_DIR'] + '/argon/locked')
os.system('loginctl lock-session ' + session); time.sleep(3); shot('6-locked'); check('locked', locked())
text('first-pass'); time.sleep(.3); shot('6-password'); tap(*where['ret']); time.sleep(3); shot('6-unlocked'); check('the password from the on-screen keyboard unlocks', not locked())
for way, want in (('right-up', 270), ('left-up', 90), ('bottom-up', 180), ('flat', 180), ('zeros', 180)):
    sensor(way); time.sleep(1.2); t = turned(); print('  ', display()); check(f'{way}: {t}', t == want); shot('7-' + way)
sensor('right-up'); time.sleep(1.2)
# portrait: the finger is on the panel, which has not turned. Bottom right corner of what is seen
open('/out/portrait', 'w').close(); time.sleep(3)
ev(switch, (5, 1, 0)); time.sleep(1.5); check('the keyboard is back: upright', turned() == 0); shot('8-back')
check('not remembered', ' turn 270' not in (open(env['HOME'] + '/.config/argon/displays').read() if os.path.exists(env['HOME'] + '/.config/argon/displays') else ''))
sensor('left-up'); time.sleep(1.5); check('does not turn as a laptop', turned() == 0)
# nothing may hang: the sensor says nothing at rest, then the keyboard's program itself stands still
sensor('normal'); time.sleep(.5)
ev(switch, (5, 1, 1)); time.sleep(1); tap(W - 48, H - 48); time.sleep(.6)
start = time.time(); text('touch /tmp/mute-ok'); tap(*where['ret']); took = time.time() - start; time.sleep(.5)
check(f'types while the sensor is silent, {took:.1f} s', os.path.exists('/tmp/mute-ok') and took < 4)
os.system('pkill -STOP -x argonix-tablet'); start = time.time(); display(); took = time.time() - start; check(f'the desktop answers while the helper stands still, {took:.2f} s', took < 1)
ev(switch, (5, 1, 0)); time.sleep(1); check('and takes the keyboard back', turned() == 0); os.system('pkill -CONT -x argonix-tablet'); time.sleep(1); shot('9-end')
tap(400, 700); os.system('pkill -KILL -x argonix-tablet'); time.sleep(4); check('a killed helper comes back', running())
ev(switch, (5, 1, 1)); time.sleep(1); sensor('left-up'); time.sleep(1.2); check('and turns the display again', turned() == 90); ev(switch, (5, 1, 0)); time.sleep(1)
print(open('/out/logs/argonix-tablet.log').read()[-600:] if os.path.exists('/out/logs/argonix-tablet.log') else 'no log')
check('still the same compositor and helper', running() and subprocess.call(['pgrep', '-x', 'neuswc'], stdout=subprocess.DEVNULL) == 0)
P
echo done
