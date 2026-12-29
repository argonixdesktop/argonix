#!/usr/bin/env python3
# run.py [FOLDER WITH argonix-assistant] [ROUNDS]: the assistant ends at once when everything of its session is told to, as at a shutdown:
# TERM and HUP to it, its window and its voice together. In a folder of its own, with stand-ins for window and voice
import json, os, pathlib, shutil, signal, socket, subprocess, sys, tempfile, time
top = pathlib.Path(__file__).resolve().parents[2]; bins = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else top/'build/stage/bin'); rounds = int(sys.argv[2]) if len(sys.argv) > 2 else 12
bad = 0
for n in range(rounds):
    t = pathlib.Path(tempfile.mkdtemp(prefix='aq')); (t/'bin').mkdir(); (t/'run').mkdir(mode=0o700); shutil.copy(bins/'argonix-assistant', t/'bin')
    app = t/'System/Library/CoreServices/Argonix.app/Contents/MacOS'; app.mkdir(parents=True); (t/'data/argonix/voice').mkdir(parents=True); (t/'conf/argonix/assistant').mkdir(parents=True)
    who = 'claude' if n % 3 else 'own'
    (t/'.local/bin').mkdir(parents=True); c = t/'.local/bin/claude'; c.write_text(f'#!/bin/sh\necho $$ >> {t}/pids\ntrap "" TERM HUP\nwhile read -r l; do :; done\nexec sleep 60\n'); c.chmod(0o755)
    for p in (app/'Argonix', t/'bin/argonix-voice'): p.write_text(f'#!/bin/sh\necho $$ >> {t}/pids\nwhile read -r l; do :; done\nexec sleep 60\n'); p.chmod(0o755)
    (t/'conf/argonix/assistant/config.json').write_text(json.dumps({'on': True, 'wake': True, 'service': who, 'address': 'localhost:9'}))
    env = {'HOME': str(t), 'PATH': f"{t}/.local/bin:{os.environ['PATH']}", 'XDG_RUNTIME_DIR': str(t/'run'), 'XDG_CONFIG_HOME': str(t/'conf'), 'XDG_DATA_HOME': str(t/'data'), 'WAYLAND_DISPLAY': 'none'}
    p = subprocess.Popen([t/'bin/argonix-assistant'], env=env, stdout=subprocess.DEVNULL, stderr=open(t/'log', 'w'))
    for _ in range(100):
        if (t/'pids').exists() and len((t/'pids').read_text().split()) >= 2: break
        time.sleep(.05)
    # a question is on its way
    if who == 'claude':
        s = socket.socket(socket.AF_UNIX); s.connect(str(t/'run/argonix-assistant.sock')); s.sendall(b'{"id": 1, "method": "ask", "params": {"text": "hello"}}\n'); time.sleep(.5)
    time.sleep(.3 + n * .05); pids = [int(x) for x in (t/'pids').read_text().split()] if (t/'pids').exists() else []; began = time.time()
    for s in (signal.SIGTERM, signal.SIGHUP):
        for q in (*pids, p.pid) if n % 2 else (p.pid, *pids):
            try: os.kill(q, s)
            except ProcessLookupError: pass
    try: p.wait(6); took = time.time() - began
    except subprocess.TimeoutExpired:
        took = None; bad += 1
        if bad == 1: print(subprocess.run(['gdb', '-p', str(p.pid), '-batch', '-ex', 'thread apply all bt 12'], capture_output=True, text=True).stdout[-6000:])
        p.kill(); p.wait()
    print(f'{who}, {len(pids)} programs, ' + (f'{took:.2f} s' if took is not None else 'STUCK'))
    for q in ((t/'pids').read_text().split() if (t/'pids').exists() else []):
        try: os.kill(int(q), signal.SIGKILL)
        except ProcessLookupError: pass
    shutil.rmtree(t, ignore_errors=True)
print('FAIL' if bad else 'PASS', f'the assistant ends when told, {rounds - bad} of {rounds}'); sys.exit(bool(bad))
