#!/usr/bin/env python3
"""Boot Argon's session in a throwaway VM and drive it.

usage: run.py OUTDIR [--iso FILE] [--disk FILE]... [--memory GB] [--cpu NAME] [--processors N] [--net] [--plain] [--offline] [--vga] [--vars FILE] [--gl] [--vulkan] [--window] [--systemd|--login] [--gpus N] [--outputs N] [--size WxH] [--others WxH] [--env K=V]... [--sh SCRIPT] [--file FILE]... STEP...
       SCRIPT lands in the guest as /out/t.sh, type 'sh /out/t.sh' to run it. FILEs land in /out, a root.sh among them
       runs as root instead of the session
       --systemd boots systemd with logind, polkit and AccountsService and the people tester (administrator, password
       first-pass) and other (other-pass). root.sh runs beside the session then
       --login is --systemd with the startup picture and the login screen, nobody is logged in
       --others is the size of every display but the first
       --iso starts the image FILE as a USB stick in a computer with UEFI and no disk, nothing of this computer is in it.
       Pictures come from the VM's screen then, which takes a VM without --gl
       --disk adds the raw FILE as an NVMe disk that is written to. Without --iso the computer starts from the first one
       --vulkan is --gl with this computer's Vulkan in the guest too
       --memory is 4 for --iso and --disk and 3 for the others without it
       --cpu imitates an older processor, QEMU's name for it: SandyBridge is one without AVX2
       --net gives the guest the internet, a VM started from an image has it anyway, --offline takes its cable out
       --plain leaves build/deps out of the guest: for what installs packages
       --vga gives it a plain graphics card with memory the firmware can draw in, as real computers have: for the startup picker
       --vars goes on with the firmware's settings of an earlier run, its OUTDIR/vars.fd, with the start entries made there
       --window shows the VM over the whole screen and leaves it running after the steps. Ctrl+Q puts it away, closing it ends it
steps:  wait:SECONDS  done:SECONDS (until root.sh says done)  shot:NAME  shot2:NAME (the display on the second GPU)  move:X,Y  click:X,Y  rclick:X,Y  drag:X1,Y1,X2,Y2  down:X,Y  glide:X1,Y1,X2,Y2  sweep:X1,Y1,X2,Y2,SECONDS (as a fast mouse)  up:  rel:DX,DY (with a mouse, from where the pointer is, also to another display)  press: (the button, there)  key:a+b  type:text  wake: (from sleep)  plug:IMAGE  unplug:IMAGE (a USB drive)  until:FILE (in OUTDIR, made by root.sh)  touch:FILE (in OUTDIR, for root.sh)
        film:SECONDS (every picture of the screen, tests/vm/film.py tells them apart)
The guest root is the host's /usr with build/deps on top, read-only, and build/stage at /argon.
"""
import json, os, pathlib, shutil, socket, subprocess, sys, time, threading
extra = []
top = pathlib.Path(__file__).resolve().parents[2]
args = sys.argv[1:]; out = pathlib.Path(args.pop(0)).resolve()
init, gpus, window, login = 'init', 1, False, False
processors = None
iso, disks = None, []
vulkan, memory, net, vga, vars, cpu = False, None, False, False, None, None
offline = plain = False
others, gl, outputs, size, env, steps, script, files = None, False, 1, (1920, 1080), [], [], '', []
while args:
    a = args.pop(0)
    if a == '--gl': gl = True
    elif a == '--vulkan': gl = vulkan = True
    elif a == '--memory': memory = int(args.pop(0))
    elif a == '--net': net = True
    elif a == '--plain': plain = True
    elif a == '--offline': offline = True
    elif a == '--cpu': cpu = args.pop(0)
    elif a == '--vga': vga = True
    elif a == '--vars': vars = args.pop(0)
    elif a == '--window': window = True
    elif a == '--processors': processors = args.pop(0)
    elif a == '--iso': iso = str(pathlib.Path(args.pop(0)).resolve())
    elif a == '--disk': disks.append(str(pathlib.Path(args.pop(0)).resolve()))
    elif a == '--inner': extra.append(str(pathlib.Path(args.pop(0)).resolve()))
    elif a == '--systemd': init = 'init-systemd'
    elif a == '--login': init, login = 'init-systemd', True
    elif a == '--gpus': gpus = int(args.pop(0))
    elif a == '--outputs': outputs = int(args.pop(0))
    elif a == '--others': others = args.pop(0)
    elif a == '--size': size = tuple(map(int, args.pop(0).split('x')))
    elif a == '--env': env.append(args.pop(0))
    elif a == '--sh': script = args.pop(0)
    elif a == '--file': files.append(args.pop(0))
    else: steps.append(a)
memory = memory or (4 if iso or disks else 3)
# only a directory an earlier run made is cleared
if out.exists() and any(out.iterdir()) and not (out/'.argon-vm').exists(): sys.exit(f'{out} is not a VM run directory')
shutil.rmtree(out, ignore_errors=True); out.mkdir(parents=True); (out/'.argon-vm').touch()
(out/'t.sh').write_text(script)
if login: (out/'login').touch()
for f in files: shutil.copy(f, out)
(out/'env').write_text(''.join(f'export {e}\n' for e in env))
sock = pathlib.Path((os.environ.get('XDG_RUNTIME_DIR') or f'/run/user/{os.getuid()}'))/f'argon-vm-{os.getpid()}'; sock.mkdir()
u, d, st = '/usr', f'{top}/build/deps/usr', str(pathlib.Path(os.environ.get('ARGON_STAGE', top/'build/stage')).resolve())
g = '/tmp/guest'
bw = ['bwrap', '--dev-bind', '/', '/', '--overlay-src', u, '--overlay-src', d, '--ro-overlay', u, '--tmpfs', '/tmp', '--dir', g,
      *(('--ro-bind', '/usr', g + u) if plain else ('--overlay-src', u, '--overlay-src', d, '--ro-overlay', g + u)), '--ro-bind', '/etc', g + '/etc', '--ro-bind', st, g + '/argon',
      '--ro-bind', str(top/'tests/vm'/init), g + '/init']
for l, t in (('bin', 'usr/bin'), ('sbin', 'usr/bin'), ('lib', 'usr/lib'), ('lib64', 'usr/lib')): bw += ['--symlink', t, f'{g}/{l}']
for x in 'dev proc sys run tmp root home var opt out'.split(): bw += ['--dir', f'{g}/{x}']
bw += ['--die-with-parent', '--']
fs = lambda tag, path: subprocess.Popen(bw + ['/usr/lib/virtiofsd', '--sandbox', 'none', '--socket-path', f'{sock}/{tag}', '--shared-dir', path, '--cache', 'auto'],
                                        stdout=open(out/f'virtiofsd-{tag}.log', 'w'), stderr=subprocess.STDOUT)
shares = () if iso or disks else ('root', 'out')
procs = [fs(tag, g if tag == 'root' else str(out)) for tag in shares]
for tag in shares:
    for _ in range(100):
        if (sock/tag).exists(): break
        time.sleep(.05)
gpu = f'virtio-gpu{"-gl" if gl else ""}-pci,max_outputs={outputs},xres={size[0]},yres={size[1]}' + (',blob=true,venus=true,hostmem=4G' if vulkan else '')
# the firmware's picture first, as on a real computer, until udev brings the driver
late = any(pathlib.Path(f).name == 'late-gpu' for f in files)
if late: gpu = gpu.replace('virtio-gpu-pci', 'virtio-vga')
if vga: gpu = f'VGA,vgamem_mb=64,xres={size[0]},yres={size[1]}'
q = ['qemu-system-x86_64', '-enable-kvm', '-cpu', 'host', '-smp', processors or ('8' if window else '4'), '-m', f'{memory}G', '-nodefaults', '-no-reboot',
     '-object', f'memory-backend-memfd,id=mem,size={memory}G,share=on', '-machine', 'q35,memory-backend=mem',
     '-kernel', f'/usr/lib/modules/{os.uname().release}/vmlinuz', '-append', 'rootfstype=virtiofs root=root ro init=/init console=ttyS0 loglevel=4 panic=1'
     # displays after the first count as unplugged until a viewer opens them, so the guest is told they are there
     # the VM's log is a serial console, which Plymouth would take for the only screen
     + (' vga=0x38f' if late else '')
     + (' quiet splash vt.global_cursor_default=0 plymouth.ignore-serial-consoles' if login else '')
     + ''.join(f' video=Virtual-{i}:{others or f"{size[0]}x{size[1]}"}e' for i in range(1 if window else 2, outputs + 1)),
     '-serial', f'file:{out}/serial.log', '-qmp', f'unix:{sock}/qmp,server=on,wait=off', '-device', gpu,
     '-device', 'virtio-tablet-pci', *(['-device', 'virtio-mouse-pci'] if any(s.startswith('rel:') for s in steps) else []), '-device', 'virtio-keyboard-pci', '-display',
     f'sdl,full-screen=on,gl={"on" if gl else "off"}' if window else 'egl-headless,rendernode=/dev/dri/renderD128' if gl else 'none']
for tag in shares: q += ['-chardev', f'socket,id={tag},path={sock}/{tag}', '-device', f'vhost-user-fs-pci,chardev={tag},tag={tag}']
if net and not (iso or disks): q += ['-nic', 'user,model=virtio-net-pci']
if iso or disks:
    i = q.index('-kernel'); q[i:i + 4] = []
    shutil.copy(vars or next(p for p in (f'{r}/share/edk2/x64/OVMF_VARS.4m.fd' for r in (d, u)) if os.path.exists(p)), out/'vars.fd')
    q.remove('-no-reboot')
    q += ['-drive', 'if=pflash,format=raw,readonly=on,file=/usr/share/edk2/x64/OVMF_CODE.4m.fd', '-drive', f'if=pflash,format=raw,file={out}/vars.fd',
          '-device', 'qemu-xhci', '-nic', 'user,model=virtio-net-pci', '-audiodev', 'none,id=snd', '-device', 'intel-hda', '-device', 'hda-duplex,audiodev=snd']
    if offline: q[q.index('user,model=virtio-net-pci') - 1:q.index('user,model=virtio-net-pci') + 1] = ['-nic', 'none']
    if iso: q += ['-drive', f'if=none,id=stick,format=raw,readonly=on,file={iso}', '-device', 'usb-storage,drive=stick,bootindex=0']
    for i, d in enumerate(disks): q += ['-drive', f'if=none,id=disk{i},format=raw,discard=unmap,file={d}', '-device', f'nvme,drive=disk{i},serial=argon{i},bootindex={i + 1}']
if cpu: q[q.index('-cpu') + 1] = cpu
if window:
    # QEMU has no key of its own for putting its window away
    subprocess.run(['cc', '-shared', '-fPIC', '-O2', '-Wall', '-D_GNU_SOURCE', '-o', str(out/'ctrl-q.so'), str(top/'tests/vm/ctrl-q.c'), '-lSDL2'], check=True)
    q[:1] = ['env', f'LD_PRELOAD={out}/ctrl-q.so', q[0], '-name', 'Argon']
# QEMU has one GPU with GL to give: the others draw in software, and their frames are copied, as those of a real second GPU
if any(s.startswith('plug:') for s in steps) and not (iso or disks): q += ['-device', 'qemu-xhci']
for f in extra: q += ['-drive', f'if=none,id=inner{extra.index(f)},format=raw,file={f}', '-device', f'nvme,drive=inner{extra.index(f)},serial=inner{extra.index(f)}']
for i in range(1, gpus): q += ['-device', f'virtio-gpu-pci,id=gpu{i}']
# several of these once took the memory the person's own session needed, and the kernel ended parts of that. One at a time looks and
# starts, it waits until 4 GB are left beside what it can take, and the kernel would end the VM before anything else
import fcntl
free = lambda: next(int(l.split()[1]) for l in open('/proc/meminfo') if l.startswith('MemAvailable')) >> 20
need = memory + 4
gate = open(pathlib.Path((os.environ.get('XDG_RUNTIME_DIR') or f'/run/user/{os.getuid()}'))/'argon-vm.lock', 'w'); fcntl.flock(gate, fcntl.LOCK_EX)
for _ in range(600):
    if free() >= need: break
    time.sleep(1)
else: sys.exit(f'not enough memory for another VM: {free()} GB free, {need} needed')
vm = subprocess.Popen(bw + q, stdout=open(out/'qemu.log', 'w'), stderr=subprocess.STDOUT,
                      preexec_fn=lambda: open('/proc/self/oom_score_adj', 'w').write('1000'))
# the memory counts once the guest has touched it
threading.Timer(12, gate.close).start()
rc = 0
try:
    s = socket.socket(socket.AF_UNIX)
    for _ in range(100):
        try: s.connect(f'{sock}/qmp'); break
        except OSError: time.sleep(.05)
    f = s.makefile('rw')
    def cmd(name, **a):
        f.write(json.dumps({'execute': name, 'arguments': a}) + '\n'); f.flush()
        while True:
            line = f.readline()
            if not line: raise EOFError
            r = json.loads(line)
            if 'return' in r: return r['return']
            if 'error' in r: print(name, r['error']['desc']); return None
    f.readline(); cmd('qmp_capabilities')
    ev = lambda *e: (cmd('input-send-event', events=list(e)), time.sleep(.04))
    pos = lambda x, y: ev(*({'type': 'abs', 'data': {'axis': a, 'value': int(v) * 32767 // (m - 1)}} for a, v, m in (('x', x, size[0]), ('y', y, size[1]))))
    btn = lambda b, down: ev({'type': 'btn', 'data': {'button': b, 'down': down}})
    def keys(names):
        for down in (True, False):
            for k in names if down else reversed(names): ev({'type': 'key', 'data': {'down': down, 'key': {'type': 'qcode', 'data': k}}})
    names = {' ': 'spc', '\n': 'ret', '-': 'minus', '.': 'dot', '/': 'slash', '=': 'equal', ',': 'comma', ';': 'semicolon'}
    shifted = {'!': '1', '>': 'dot', '|': 'backslash', '&': '7', ':': 'semicolon', '_': 'minus', '"': 'apostrophe', '~': 'grave_accent', '$': '4', '@': '2', '?': 'slash', '(': '9', ')': '0'}
    for step in steps:
        op, _, v = step.partition(':')
        if op == 'wait': time.sleep(float(v))
        elif op == 'done':
            # root.sh says done when it is, SECONDS are the most it gets
            for _ in range(int(v) * 5):
                if (out/'root.log').exists() and (out/'root.log').read_text(errors='replace').rstrip().endswith('done'): break
                time.sleep(.2)
            else: print(f'root.sh was not done after {v} s')
        elif op == 'touch': (out/v).touch()
        elif op == 'until':
            # root.sh makes the file when it is ready for the next step
            for _ in range(200):
                if (out/v).exists(): break
                time.sleep(.2)
            else: print(f'{v} did not come')
        elif op == 'shot' and gl:
            # QEMU cannot read what the guest's GPU shows, grim in the guest can, through the compositor
            (out/f'{v}.want').touch()
            for _ in range(80):
                if (out/f'{v}.png').exists(): break
                time.sleep(.1)
            else: print(f'no picture {v}')
        elif op == 'film':
            # every picture of the VM's screen for so many seconds, film/MILLISECONDS.ppm. Not with --gl
            (out/'film').mkdir(exist_ok=True); began = globals().setdefault('began', time.time()); end = time.time() + float(v)
            while time.time() < end: cmd('screendump', filename=f'{out}/film/{int((time.time() - began) * 1000):06}.ppm'); time.sleep(.012)
        elif op == 'shot': cmd('screendump', filename=f'{out}/{v}.png', format='png')
        elif op == 'shot2': cmd('screendump', filename=f'{out}/{v}.png', format='png', device='gpu1')
        elif op == 'move': pos(*v.split(','))
        elif op in ('click', 'rclick'):
            pos(*v.split(',')); b = 'left' if op == 'click' else 'right'; btn(b, True); btn(b, False)
        elif op == 'drag':
            x1, y1, x2, y2 = map(int, v.split(',')); pos(x1, y1); btn('left', True)
            for i in range(1, 13): pos(x1 + (x2 - x1) * i // 12, y1 + (y2 - y1) * i // 12)
            btn('left', False)
        elif op == 'down': pos(*v.split(',')); btn('left', True)
        elif op == 'up': btn('left', False)
        elif op == 'press': btn('left', True)
        elif op == 'rel':
            # in small steps, so that how far it gets is the same every time
            x, y = map(int, v.split(',')); n = max(abs(x), abs(y)) // 8 or 1
            for i in range(n):
                ev(*({'type': 'rel', 'data': {'axis': a, 'value': d * (i + 1) // n - d * i // n}} for a, d in (('x', x), ('y', y)))); time.sleep(.01)
        elif op == 'glide':
            # from where the pointer is said to be, slowly enough to be seen as a drag
            x1, y1, x2, y2 = map(int, v.split(','))
            for i in range(1, 13): pos(x1 + (x2 - x1) * i // 12, y1 + (y2 - y1) * i // 12)
        elif op == 'sweep':
            # X1,Y1,X2,Y2,SECONDS as a fast mouse does it, up to a thousand places a second
            x1, y1, x2, y2, secs = map(float, v.split(',')); start = time.time(); n = 0
            while (part := (time.time() - start) / secs) < 1:
                cmd('input-send-event', events=[{'type': 'abs', 'data': {'axis': a, 'value': int((p + (q - p) * part) * 32767 / (m - 1))}} for a, p, q, m in (('x', x1, x2, size[0]), ('y', y1, y2, size[1]))]); n += 1
                time.sleep(max(0, start + n * .001 - time.time()))
            print(f'sweep: {n} places in {secs} s')
        elif op == 'key': keys(v.split('+'))
        elif op in ('hold', 'release'): ev({'type': 'key', 'data': {'down': op == 'hold', 'key': {'type': 'qcode', 'data': v}}})
        elif op == 'plug':
            f_ = str(pathlib.Path(v).resolve()); n = 'plug' + pathlib.Path(v).stem
            cmd('blockdev-add', **{'driver': 'raw', 'node-name': n, 'file': {'driver': 'file', 'filename': f_}}); cmd('device_add', driver='usb-storage', id=n, drive=n, removable=True)
        elif op == 'unplug': cmd('device_del', id='plug' + pathlib.Path(v).stem); time.sleep(1); cmd('blockdev-del', **{'node-name': 'plug' + pathlib.Path(v).stem})
        elif op == 'wake': cmd('system_wakeup')
        elif op == 'type':
            for c in v.replace('\\n', '\n'): keys((['shift'] if c.isupper() or c in shifted else []) + [shifted.get(c) or names.get(c, c.lower())])
        else: sys.exit(f'unknown step {step}')
    if window: vm.wait()
    else: cmd('quit')
except (EOFError, BrokenPipeError): print('the VM stopped early'); rc = 1
finally:
    for p in [vm] + procs:
        try: p.wait(3)
        except subprocess.TimeoutExpired: p.terminate()
    shutil.rmtree(sock, ignore_errors=True)
sys.exit(rc)
