#!/usr/bin/env python3
"""Whether every program and library of ours carries the protections the build asks for, and runs on every x86_64 processor: hardening.py [FOLDER]"""
import pathlib, subprocess, sys, concurrent.futures as f
root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else 'build/stage')
def look(p):
    t = subprocess.run(['readelf', '-W', '-l', '-d', '-h', '-n', p], capture_output=True, text=True).stdout; s = subprocess.run(['readelf', '-W', '--dyn-syms', p], capture_output=True, text=True).stdout
    miss = [n for n, ok in (('relocations read-only', 'GNU_RELRO' in t), ('bound at start', 'BIND_NOW' in t or ' NOW' in t), ('no executable stack', 'GNU_STACK' in t and 'RWE' not in t), ('any address', 'DYN (' in t), ('older processors', 'x86-64-v' not in t)) if not ok]
    return p, miss, '_chk@' in s, '__stack_chk_fail' in s
E = [p for p in root.rglob('*') if p.is_file() and not p.is_symlink() and p.open('rb').read(4) == b'\x7fELF' and p.suffix != '.o']
with f.ThreadPoolExecutor(8) as x: R = list(x.map(look, E))
bad = [(p, m) for p, m, _, _ in R if m]
for p, m in bad: print(p.relative_to(root), 'without', ', '.join(m))
print(f'{len(R)} files, {len(bad)} lacking something, {sum(c for *_, c, _ in R)} with checked copies, {sum(s for *_, s in R)} with a guarded stack'); sys.exit(bool(bad))
