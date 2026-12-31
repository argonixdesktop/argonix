# an ordinary computer: a switch that says tablet changes nothing
python3 - <<'P'
import fcntl, os, struct, subprocess, time
os.system('modprobe uinput')
f = os.open('/dev/uinput', os.O_WRONLY)
fcntl.ioctl(f, 0x40045564, 5); fcntl.ioctl(f, 0x4004556d, 1)
os.write(f, struct.pack('80sHHHHI', b'test switches', 3, 1, 1, 1, 0) + bytes(1024)); fcntl.ioctl(f, 0x5501)
while subprocess.call(['pgrep', '-x', 'Terminal'], stdout=subprocess.DEVNULL): time.sleep(.2)
time.sleep(6)
def shot(n):
    open(f'/out/{n}.want', 'w').close()
    for _ in range(80):
        if os.path.exists(f'/out/{n}.png'): break
        time.sleep(.1)
shot('before'); os.write(f, struct.pack('qqHHi', 0, 0, 5, 1, 1) + bytes(24)); time.sleep(4); shot('after')
ok = lambda what, v: print('PASS' if v else 'FAIL', what)
ok('no helper runs', subprocess.call(['pgrep', '-x', 'argonix-tablet'], stdout=subprocess.DEVNULL) != 0)
pid = subprocess.check_output(['pgrep', '-x', 'Terminal'], text=True).split()[0]
env = dict(l.split('=', 1) for l in open(f'/proc/{pid}/environ').read().split('\0') if '=' in l)
as_user = ['setpriv', '--reuid=1000', '--regid=1000', '--clear-groups']; e = {k: env[k] for k in ('WAYLAND_DISPLAY', 'XDG_RUNTIME_DIR', 'HOME')} | {'PATH': '/usr/bin'}
h = subprocess.Popen([*as_user, '/argon/bin/argonix-tablet'], env=e); time.sleep(2); shot('by-hand'); ok('started by hand it waits', h.poll() is None)
ok('there is only one', subprocess.run(['timeout', '3', *as_user, '/argon/bin/argonix-tablet'], env=e).returncode == 0); h.kill()
ok('the display stays', ' turn 0 ' in subprocess.run([*as_user, '/argon/bin/argon-displays'], env=e, capture_output=True, text=True).stdout)
from PIL import Image, ImageChops
a, b = (Image.open(f'/out/{n}.png').convert('RGB').crop((0, 30, 1920, 1080)) for n in ('before', 'after'))
c = Image.open('/out/by-hand.png').convert('RGB').crop((0, 30, 1920, 1080))
for n, x in (('the picture stays', b), ('nothing shows started by hand', c)):
    d = ImageChops.difference(a, x).getbbox(); ok(f'{n} {d}', d is None or (d[2] - d[0] < 20 and d[3] - d[1] < 30))
P
echo done
