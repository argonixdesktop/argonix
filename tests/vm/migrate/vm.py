#!/usr/bin/env python3
"""A computer as argonix-migrate finds it: UEFI, one SATA disk, a processor without AVX2, 4 GB. It stays on between the calls.
vm.py DIR start [ISO KERNEL INITRD 'CMDLINE']   DIR has disk.raw and vars.fd, both are made when missing
vm.py DIR stop | cut (as if the plug was pulled) | reset | shot FILE.png | STEP...   steps: click:X,Y type:TEXT key:NAME wait:S
SSH of the guest is at port 2222 of this computer, PORT=... for another one. --smbios and the like come from QEMU_MORE"""
import json, os, pathlib, shlex, shutil, signal, socket, subprocess, sys, time
top = pathlib.Path(__file__).resolve().parents[3]; deps = top/'build/deps/usr'; d = pathlib.Path(sys.argv[1]).resolve(); what = sys.argv[2:]; W, H = 1920, 1080
env = {**os.environ, 'PATH': f'{deps}/bin:' + os.environ['PATH'], 'LD_LIBRARY_PATH': f'{deps}/lib'}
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
    q = ['qemu-system-x86_64', '-L', f'{deps}/share/qemu', '-enable-kvm', '-cpu', os.environ.get('CPU', 'SandyBridge'), '-smp', '4', '-m', '4G', '-machine', 'q35', '-nodefaults',
         '-smbios', f'type=1,manufacturer=Apple Inc.,product={os.environ.get("MODEL", "iMac12,,1")}',
         '-drive', f'if=pflash,format=raw,readonly=on,file={deps}/share/edk2/x64/OVMF_CODE.4m.fd', '-drive', f'if=pflash,format=raw,file={d}/vars.fd',
         '-drive', f'if=none,id=a,format=raw,discard=unmap,cache={os.environ.get("CACHE", "writeback")},file={d}/disk.raw', '-device', 'ide-hd,bus=ide.0,drive=a,bootindex=1' if not iso else 'ide-hd,bus=ide.0,drive=a',
         '-nic', f'user,model=e1000e,hostfwd=tcp:127.0.0.1:{os.environ.get("PORT", "2222")}-:22', '-device', f'VGA,vgamem_mb=64,xres={W},yres={H}', '-display', 'none', '-device', 'qemu-xhci',
         '-device', 'usb-tablet', '-device', 'usb-kbd', '-serial', f'file:{d}/serial.log', '-qmp', f'unix:{d}/qmp,server=on,wait=off', *shlex.split(os.environ.get('QEMU_MORE', ''))]
    if iso: q += ['-drive', f'if=none,id=c,media=cdrom,readonly=on,file={iso}', '-device', 'ide-cd,bus=ide.1,drive=c', '-kernel', kernel, '-initrd', initrd, '-append', line, '-no-reboot']
    p = subprocess.Popen(q, env=env, stdout=open(d/'qemu.log', 'w'), stderr=subprocess.STDOUT, start_new_session=True); (d/'pid').write_text(str(p.pid)); time.sleep(1)
    if p.poll() is not None: sys.exit((d/'qemu.log').read_text())
def pointer(x, y, b=None):
    e = [{'type': 'abs', 'data': {'axis': a, 'value': int(v * 32767 / (m - 1))}} for a, v, m in (('x', x, W), ('y', y, H))]
    if b is not None: e = [{'type': 'btn', 'data': {'button': 'left', 'down': b}}]
    return 'input-send-event', {'events': e}
KEYS = {' ': 'spc', '-': 'minus', '.': 'dot', '/': 'slash', '\n': 'ret', '=': 'equal', ',': 'comma', ';': 'semicolon'}
def step(s):
    n, _, a = s.partition(':')
    if n == 'wait': time.sleep(float(a))
    elif n in ('click', 'double'):
        x, y = map(int, a.split(',')); qmp(pointer(x, y)); time.sleep(.15)
        for _ in range(2 if n == 'double' else 1): qmp(pointer(x, y, True)); time.sleep(.05); qmp(pointer(x, y, False)); time.sleep(.08)
    elif n == 'key': qmp(('send-key', {'keys': [{'type': 'qcode', 'data': k} for k in a.split('+')]})); time.sleep(.1)
    elif n == 'type':
        for c in a: qmp(('send-key', {'keys': ([{'type': 'qcode', 'data': 'shift'}] if c.isupper() else []) + [{'type': 'qcode', 'data': KEYS.get(c, c.lower())}]})); time.sleep(.04)
    elif n == 'shot': qmp(('screendump', {'filename': str(pathlib.Path(a).resolve()), 'format': 'png'})); time.sleep(.3)
    else: sys.exit('unknown step ' + s)
if what[0] == 'start': start(*what[1:])
elif what[0] == 'cut': os.kill(int((d/'pid').read_text()), signal.SIGKILL)
elif what[0] == 'stop': qmp(('quit', {}))
elif what[0] == 'reset': qmp(('system_reset', {}))
else: [step(s) for s in what]
