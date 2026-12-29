#!/usr/bin/python3 -I
"""Password and recovery key of an encrypted disk, on a file: disk.py [ARGONIX-DISK]. No root needed"""
import contextlib, importlib.machinery, importlib.util, io, os, pathlib, subprocess, sys, tempfile
sys.dont_write_bytecode = True
path = sys.argv[1] if len(sys.argv) > 1 else str(pathlib.Path(__file__).resolve().parent.parent/'build/src/linux/disk/argonix-disk')
l = importlib.machinery.SourceFileLoader('disk', path); m = importlib.util.module_from_spec(importlib.util.spec_from_loader('disk', l)); l.exec_module(m)
bad = 0
def check(what, ok):
    global bad; print('PASS' if ok else 'FAIL', what); bad |= not ok
def refused(f, *a):
    try:
        with contextlib.redirect_stderr(io.StringIO()): f(*a)
    except SystemExit as e: return bool(e.code)
    return False
def new_key(d, k):
    o = io.StringIO()
    with contextlib.redirect_stdout(o): m.recovery(d, k)
    return o.getvalue().strip()
with tempfile.TemporaryDirectory() as t:
    d = t + '/disk'
    with open(d, 'wb') as f: f.truncate(64 << 20)
    subprocess.run(['cryptsetup', 'luksFormat', '--batch-mode', '--type', 'luks2', '--pbkdf-memory', '65536', '--iter-time', '200', '--key-file=-', d], input=b'first pass', check=True)
    r = new_key(d, 'first pass')
    check('the recovery key opens it, small and without hyphens too', m.opens(d, r) and m.opens(d, r.lower().replace('-', '')) and m.opens(d, r.replace('-', ' ')))
    check('a wrong password changes nothing', refused(m.recovery, d, 'nope') and refused(m.password, d, 'nope', 'x') and refused(m.password, d, 'first pass', ''))
    m.password(d, 'first pass', 'zweites ä')
    check('a new password takes the place of the old one', not m.opens(d, 'first pass') and m.opens(d, 'zweites ä') and m.opens(d, r))
    m.password(d, r, 'third')
    check('the recovery key sets a new password', not m.opens(d, 'zweites ä') and m.opens(d, 'third') and m.opens(d, r))
    r2 = new_key(d, 'third')
    check('a new recovery key takes the place of the old one', not m.opens(d, r) and m.opens(d, r2) and m.opens(d, 'third'))
    a = m.about(d); check('nothing else is left on it', len(a['keyslots']) == 2 and len(a['tokens']) == 1)
sys.exit(bad)
