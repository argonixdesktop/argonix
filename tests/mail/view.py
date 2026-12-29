#!/usr/bin/env python3
"""Drive argonix-mailview as Mail does: a message in, pictures and what it reports out.
usage: view.py PROGRAM OUTDIR. A small web server counts what the message fetches."""
import http.server, mmap, os, re, subprocess, sys, threading, time
from PIL import Image
prog, out = sys.argv[1], sys.argv[2]; os.makedirs(out, exist_ok=True)
hits = []
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self): hits.append(self.path); self.send_response(200); self.send_header('Content-Type', 'image/png'); self.end_headers(); self.wfile.write(PNG)
    def log_message(self, *a): pass
import io; b = io.BytesIO(); Image.new('RGB', (120, 60), (40, 160, 80)).save(b, 'PNG'); PNG = b.getvalue()
srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H); port = srv.server_port
threading.Thread(target=srv.serve_forever, daemon=True).start()
U = f'http://127.0.0.1:{port}'
HTML = f'''<!doctype html><html><head><meta charset="utf-8"><link rel="stylesheet" href="{U}/css"><link rel="dns-prefetch" href="{U}/dns"><meta http-equiv="refresh" content="1;url={U}/refresh">
<style>body{{font-family:sans-serif;margin:24px}} .b{{background:#0a66ff;color:#fff;padding:12px 22px;border-radius:8px;display:inline-block;text-decoration:none}} td{{background:url({U}/bg)}}</style></head>
<body><h1>Your order is on its way</h1><p>Hello, the <b>parcel</b> left today.</p><img src="{U}/pixel" width="120" height="60" alt="picture"><p><a class="b" href="https://example.org/track?id=1">Track parcel</a></p>
<script>document.body.innerHTML='SCRIPT RAN';new Image().src='{U}/script'</script><img src="x" onerror="fetch('{U}/onerror')"><iframe src="{U}/frame"></iframe>
<table><tr><td>cell</td></tr></table><div style="height:1500px"></div><p>The end</p></body></html>'''.encode()
fd = os.memfd_create('mail'); p = subprocess.Popen([prog, str(fd)], stdin=-1, stdout=-1, pass_fds=[fd]); said = []; frames = []
def read():
    while (l := p.stdout.readline()):
        l = l.decode().rstrip('\n')
        if l.startswith('text '): said.append('text:' + p.stdout.read(int(l[5:])).decode())
        elif l.startswith('frame '): frames.append([int(x) for x in l.split()[1:]])
        else: said.append(l)
threading.Thread(target=read, daemon=True).start()
def send(s, extra=b''): p.stdin.write(s.encode() + b'\n' + extra); p.stdin.flush()
def shot(n):
    o, w, h, st = frames[-1]
    with mmap.mmap(fd, 0) as m: Image.frombuffer('RGBA', (w, h), m[o:o + st * h], 'raw', 'BGRA', st, 1).convert('RGB').save(f'{out}/{n}.png')
    return w, h
ok = True
def check(what, good, more=''):
    global ok; ok &= bool(good); print('PASS' if good else 'FAIL', what, more)
t = time.time(); send('size 640 420 1'); send(f'load {len(HTML)} 0 0', HTML)
while 'loaded' not in said and time.time() - t < 15: time.sleep(.02)
print(f'loaded after {time.time() - t:.2f} s'); time.sleep(2.5)
check('a picture arrives', frames and shot('blocked') == (640, 420)); check('nothing is fetched until pictures are asked for', not hits, hits)
send('move 100 225'); time.sleep(.3); send('down 100 225 1'); send('up 100 225'); time.sleep(.5)
check('a click on a link is reported', any(s.startswith('link https://example.org/track') for s in said), said[-4:])
send('all'); send('copy'); time.sleep(.6); check('text can be copied', any(s.startswith('text:') and 'parcel' in s for s in said)); check('scripts do not run', not any('SCRIPT RAN' in s for s in said))
send('scroll 300 200 0 -2000'); time.sleep(.8); shot('scrolled')
said.clear(); send(f'load {len(HTML)} 1 0', HTML); time.sleep(2.5); shot('pictures')
check('pictures come when asked for, and only pictures', '/pixel' in hits and not [h for h in hits if h in ('/script', '/onerror', '/frame', '/css', '/refresh')], hits)
send('size 500 300 2'); time.sleep(.8); check('it follows the window and the scale', shot('scaled') == (1000, 600), frames[-1])
p.stdin.close(); check('it ends with Mail', p.wait(5) == 0); sys.exit(not ok)
