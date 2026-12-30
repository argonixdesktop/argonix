#!/usr/bin/env python3
"""The Rust reader of messages beside the Python one, on real mail: parts.py MAIL-PARTS MAILD MAIL.DB
Says only how many differ and in what, never what is in a message"""
import collections, json, re, runpy, sqlite3, struct, subprocess, sys, time, zlib, email.utils, html
tool, maild, db = sys.argv[1:4]; sys.argv = ['argonix-maild']
m = runpy.run_path(maild, run_name='compare'); flat = lambda t: re.sub(r'\s+', ' ', t or '').strip()
c = sqlite3.connect(f'file:{db}?mode=ro', uri=True); rows = [(i, zlib.decompress(d)) for i, d in c.execute('select id,data from raw')]
t = time.perf_counter(); r = subprocess.run([tool], input=b''.join(struct.pack('<I', len(d)) + d for _, d in rows), stdout=subprocess.PIPE); rust = time.perf_counter() - t
new = [json.loads(l) for l in r.stdout.splitlines()]; print('messages', len(rows), 'answered', len(new), 'exit', r.returncode)
class Better(m['Cleaner']):
    # where a browser and the Rust one agree against Python's parser: of two attributes the first, <a/> is <a>, and &state= is no entity
    def attributes(self, tag, attrs):
        first = {}
        for k, v in attrs: first.setdefault(k, v)
        return super().attributes(tag, first.items())
    def handle_startendtag(self, tag, attrs): self.handle_starttag(tag, attrs); self.inside = [t for t in self.inside if t not in ('svg', 'math', 'embed', 'frame')] if tag in m['DROP'] else self.inside
def old(raw):
    msg, plain, markup, inline, files = m['take_apart'](raw); e = m['email'].message_from_bytes(raw, policy=m['email'].policy.compat32)
    # -0000 is UTC from somebody who does not say where they are, Python takes it for the time here
    try: when = int(email.utils.parsedate_to_datetime(re.sub(r'-0000', '+0000', e.get('Date'))).timestamp())
    except Exception: when = None
    k = Better(inline)
    if markup: k.feed(markup); k.close()
    who = lambda h: [[p['name'], p['address']] for p in m['people'](e.get(h))]
    return {'subject': m['words'](e.get('Subject')), 'from': who('From'), 'to': who('To'), 'date': when, 'msgid': (e.get('Message-ID') or '').strip(), 'plain': None if plain is None else flat(plain), 'words': flat(m['text_of'](markup or '')),
            'remote': k.remote, 'page': ''.join(k.out), 'inline': len(inline), 'files': [[f['index'], f['name'], f['type'], f['size']] for f in files]}
t = time.perf_counter(); was = [old(d) for _, d in rows]; python = time.perf_counter() - t
# the same letters may be written in two ways in HTML
same = lambda p: re.sub(r'\s+', ' ', html.unescape(html.unescape(re.sub(r'(&\w+);(?==)', r'\1', p.replace('&amp;', '&')))))
n, bad = collections.Counter(), collections.defaultdict(list)
for (i, _), a, b in zip(rows, was, new):
    for k in a:
        if (same(a[k]) != same(b[k])) if k == 'page' else a[k] != b[k]: n[k] += 1; bad[k].append(i)
    if re.search(r'<\s*(script|iframe|object|embed|form|meta|svg)\b|<[^>]*\son\w+\s*=\s*"', b['page'], re.I): n['ACTS'] += 1; bad['ACTS'].append(i)
print('differ in:', dict(n) or 'nothing'); print(f'seconds: Rust {rust:.2f}, Python {python:.2f}')
