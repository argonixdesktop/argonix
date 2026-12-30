#!/usr/bin/env python3
"""A computer as argonix-migrate finds it: UEFI, one SATA disk, a processor without AVX2, 4 GB. It stays on between the calls.
vm.py DIR start [ISO KERNEL INITRD 'CMDLINE']   DIR has disk.raw and vars.fd, both are made when missing
vm.py DIR stop | cut (as if the plug was pulled) | reset | shot FILE.png | STEP...   steps: click:X,Y type:TEXT key:NAME wait:S
PLAIN=1 gives a card without 3D, with which Argonix cannot show anything. SSH of the guest is at port 2222 of this computer, PORT=... for another one. --smbios and the like come from QEMU_MORE"""
import json, os, pathlib, shlex, shutil, signal, socket, struct, subprocess, sys, time, zlib
top = pathlib.Path(__file__).resolve().parents[3]; deps = top/'build/deps/usr'; d = pathlib.Path(sys.argv[1]).resolve(); what = sys.argv[2:]; W, H = 1920, 1080
u = '/usr'; bw = ['bwrap', '--dev-bind', '/', '/', '--overlay-src', u, '--overlay-src', str(deps), '--ro-overlay', u, '--']
def qmp(*all):
    s = socket.socket(socket.AF_UNIX); s.settimeout(20); s.connect(str(d/'qmp')); f = s.makefile('rw'); f.readline(); r = None
    for c, a in (('qmp_capabilities', {}), *all):
        f.write(json.dumps({'execute': c, 'arguments': a}) + '\n'); f.flush()
        while 'event' in (r := json.loads(f.readline())): pass
        if 'error' in r: sys.exit(str(r['error']))
    return r
def start(iso=None, kernel=None, initrd=None, line=''):
    d.mkdir(parents=True, exist_ok=True)
    if not (d/'disk.raw').exists():
        with open(d/'disk.raw', 'wb') as f: f.truncate(500107862016)
    if not (d/'vars.fd').exists(): shutil.copy(deps/'share/edk2/x64/OVMF_VARS.4m.fd', d/'vars.fd')
    q = ['qemu-system-x86_64', '-enable-kvm', '-cpu', os.environ.get('CPU', 'SandyBridge'), '-smp', '4', '-m', '4G', '-machine', 'q35', '-nodefaults',
         '-smbios', f'type=1,manufacturer=Apple Inc.,product={os.environ.get("MODEL", "iMac12,,1")}',
         '-drive', f'if=pflash,format=raw,readonly=on,file={deps}/share/edk2/x64/OVMF_CODE.4m.fd', '-drive', f'if=pflash,format=raw,file={d}/vars.fd',
         '-drive', f'if=none,id=a,format=raw,discard=unmap,cache={os.environ.get("CACHE", "writeback")},file={d}/disk.raw', '-device', 'ide-hd,bus=ide.0,drive=a,rotation_rate=7200' + ('' if iso else ',bootindex=1'),
         '-nic', f'user,id=net0,model=e1000e,hostfwd=tcp:127.0.0.1:{os.environ.get("PORT", "2222")}-:22', *(['-device', f'VGA,vgamem_mb=64,xres={W},yres={H}', '-display', 'none'] if os.environ.get('PLAIN') else ['-device', f'virtio-gpu-gl-pci,xres={W},yres={H}', '-display', 'egl-headless,rendernode=' + os.environ.get('NODE', '/dev/dri/renderD128'), '-vnc', f'unix:{d}/vnc']), '-device', 'qemu-xhci',
         '-device', 'usb-tablet', '-device', 'usb-kbd', '-serial', f'file:{d}/serial.log', '-qmp', f'unix:{d}/qmp,server=on,wait=off', *shlex.split(os.environ.get('QEMU_MORE', ''))]
    if iso: q += ['-drive', f'if=none,id=c,media=cdrom,readonly=on,file={iso}', '-device', 'ide-cd,bus=ide.1,drive=c', '-kernel', kernel, '-initrd', initrd, '-append', line, '-no-reboot']
    (d/'vnc').unlink(missing_ok=True)
    p = subprocess.Popen(bw + q, stdout=open(d/'qemu.log', 'w'), stderr=subprocess.STDOUT, start_new_session=True); (d/'pid').write_text(str(p.pid)); time.sleep(1)
    if p.poll() is not None: sys.exit((d/'qemu.log').read_text())
def pointer(x, y, b=None):
    e = [{'type': 'abs', 'data': {'axis': a, 'value': int(v * 32767 / (m - 1))}} for a, v, m in (('x', x, W), ('y', y, H))]
    if b is not None: e = [{'type': 'btn', 'data': {'button': 'left', 'down': b}}]
    return 'input-send-event', {'events': e}
def picture(to):
    # with 3D QEMU's own screenshot finds nothing, its VNC server does
    s = socket.socket(socket.AF_UNIX); s.settimeout(20); s.connect(str(d/'vnc'))
    def get(n):
        b = b''
        while len(b) < n:
            if not (c := s.recv(n - len(b))): sys.exit('no picture')
            b += c
        return b
    get(12); s.sendall(b'RFB 003.008\n'); get(get(1)[0]); s.sendall(b'\x01'); get(4); s.sendall(b'\x01'); w, h = struct.unpack('>HH', get(4)); get(16); get(struct.unpack('>I', get(4))[0])
    s.sendall(struct.pack('>BxH', 2, 1) + struct.pack('>i', 0)); s.sendall(struct.pack('>BBHHHH', 3, 0, 0, 0, w, h)); a = bytearray(w * h * 4); left = w * h
    while left > 0:
        k = get(1)[0]
        if k == 0:
            for _ in range(struct.unpack('>xH', get(3))[0]):
                x, y, rw, rh, _e = struct.unpack('>HHHHi', get(12)); b = get(rw * rh * 4); left -= rw * rh
                for r in range(rh): a[((y + r) * w + x) * 4:((y + r) * w + x + rw) * 4] = b[r * rw * 4:(r + 1) * rw * 4]
        elif k == 3: get(3); get(struct.unpack('>I', get(4))[0])
    rows = b''.join(b'\0' + bytes(v for i in range(y * w * 4, (y + 1) * w * 4, 4) for v in (a[i + 2], a[i + 1], a[i])) for y in range(h)); c = lambda t, b: struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b))
    pathlib.Path(to).write_bytes(b'\x89PNG\r\n\x1a\n' + c(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + c(b'IDAT', zlib.compress(rows, 3)) + c(b'IEND', b''))
KEYS = {' ': 'spc', '-': 'minus', '.': 'dot', '/': 'slash', '\n': 'ret', '=': 'equal', ',': 'comma', ';': 'semicolon'}
def step(s):
    n, _, a = s.partition(':')
    if n == 'wait': time.sleep(float(a))
    elif n in ('click', 'double'):
        x, y = map(int, a.split(',')); qmp(pointer(x, y)); time.sleep(.15)
        for _ in range(2 if n == 'double' else 1): qmp(pointer(x, y, True)); time.sleep(.05); qmp(pointer(x, y, False)); time.sleep(.08)
    elif n == 'link': qmp(('set_link', {'name': 'net0', 'up': a == 'on'}))
    elif n == 'key': qmp(('send-key', {'keys': [{'type': 'qcode', 'data': k} for k in a.split('+')]})); time.sleep(.1)
    elif n == 'type':
        for c in a: qmp(('send-key', {'keys': ([{'type': 'qcode', 'data': 'shift'}] if c.isupper() else []) + [{'type': 'qcode', 'data': KEYS.get(c, c.lower())}]})); time.sleep(.04)
    elif n == 'shot' and (d/'vnc').exists(): picture(a)
    elif n == 'shot': qmp(('screendump', {'filename': str(pathlib.Path(a).resolve()), 'format': 'png'})); time.sleep(.3)
    else: sys.exit('unknown step ' + s)
if what[0] == 'start': start(*what[1:])
elif what[0] == 'cut': os.killpg(int((d/'pid').read_text()), signal.SIGKILL)
elif what[0] == 'stop': qmp(('quit', {}))
elif what[0] == 'reset': qmp(('system_reset', {}))
else: [step(s) for s in what]
