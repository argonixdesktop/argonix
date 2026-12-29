#!/usr/bin/env python3
"""argonix-maild against a provider of its own: service.py DOVECOT_ROOT MAILD WORKDIR"""
import json, os, pathlib, re, shutil, socket, subprocess, sys, tempfile, threading, time
from email.message import EmailMessage
from server import Provider, PASSWORD
root, maild, work = sys.argv[1], os.path.abspath(sys.argv[2]), pathlib.Path(sys.argv[3]).resolve()
shutil.rmtree(work, ignore_errors=True); work.mkdir(parents=True)
ok = True
def check(what, good, more=''):
    global ok; ok &= bool(good); print('PASS' if good else 'FAIL', what, '' if good else more, flush=True)
def until(f, seconds=12):
    end = time.time() + seconds
    while time.time() < end:
        try:
            try:
                if (r := f()): return r
            except FileNotFoundError: pass  # the server renames a file to change its flags
        except Refused: pass
        time.sleep(.1)
class Refused(Exception): pass
def mail(subject, text, sender='Anna Berg <anna@example.org>', to='jo@mail.test', markup=None, files=(), **h):
    m = EmailMessage(); m['From'] = sender; m['To'] = to; m['Subject'] = subject; m['Date'] = h.pop('date', time.strftime('%a, %d %b %Y %H:%M:%S +0000', time.gmtime())); m['Message-ID'] = h.pop('mid', f'<{abs(hash((subject, text)))}@example.org>')
    for k, v in h.items(): m[k.replace('_', '-')] = v
    m.set_content(text)
    if markup: m.add_alternative(markup, subtype='html')
    for n, d in files: m.add_attachment(d, maintype='application', subtype='pdf', filename=n)
    return m.as_bytes()
p = Provider(root, work/'server', listen='127.0.0.1, 127.0.0.2')
for i in range(60): p.deliver('jo@mail.test', mail(f'Old letter {i}', f'Body number {i} about gardening', date=f'Mon, {1 + i % 28:02d} Jun 2026 10:00:00 +0000'), seen=True)
p.deliver('jo@mail.test', mail('Grüße aus Köln', 'Der Zug fährt um neun.', sender='=?utf-8?q?J=C3=BCrgen?= <juergen@example.org>'))
p.deliver('jo@mail.test', mail('Your invoice', 'plain part', markup='<p onclick="x()">Total <b>42 zebras</b></p><script>bad()</script><img src="https://track.example/p.png"><a href="javascript:x()">no</a><a href="https://example.org/pay">pay</a><form action="https://evil.example"><input name=a></form>', files=[('Invoice März.pdf', b'%PDF-1.4 test')]))
p.start()
run = work/'run'; run.mkdir(mode=0o700)
env = {**os.environ, 'XDG_RUNTIME_DIR': str(run), 'XDG_DATA_HOME': str(work/'data'), 'XDG_CONFIG_HOME': str(work/'config'), 'SSL_CERT_FILE': str(p.ca), 'DBUS_SESSION_BUS_ADDRESS': 'unix:path=/nonexistent', 'HOME': str(work)}
def start(): d = subprocess.Popen([maild], env=env, stderr=open(work/'maild.log', 'a')); until(lambda: (run/'argonix-mail.sock').exists()); time.sleep(.3); return d
d = start()
def ask(method, **a):
    s = socket.socket(socket.AF_UNIX); s.settimeout(70); s.connect(str(run/'argonix-mail.sock')); s.sendall((json.dumps({'id': 1, 'method': method, 'params': a}) + '\n').encode()); r = json.loads(s.makefile().readline())
    if 'error' in r: raise Refused(r['error'])
    return r['result']
def refused(method, **a):
    try: ask(method, **a)
    except Refused as e: return str(e)
events = []
def listen():
    s = socket.socket(socket.AF_UNIX); s.connect(str(run/'argonix-mail.sock')); s.sendall(b'{"id":0,"method":"subscribe"}\n')
    for l in s.makefile(): events.append(json.loads(l))
threading.Thread(target=listen, daemon=True).start()
try:
    A = dict(address='jo@mail.test', name='Jo Test', imap_host='localhost', imap_port=p.imap, smtp_host='localhost', smtp_port=p.smtp)
    check('a wrong password is refused in plain words', 'password' in (refused('add_account', password='wrong', **A) or ''))
    why = refused('add_account', password=PASSWORD, **{**A, 'imap_host': '127.0.0.2'}); check('a server that is not who it says gets no password', 'prove' in (why or ''), why)
    t = time.time(); acc = ask('add_account', password=PASSWORD, **A)['id']
    check('all mail arrives', until(lambda: len(ask('list', role='inbox')) == 62 and ask('accounts')[0]['state'] == 'ready'), ask('accounts')); print(f'     in {time.time() - t:.1f} s')
    check('the standard mailboxes are recognised', {b['role'] for b in ask('mailboxes')} >= {'inbox', 'sent', 'drafts', 'trash', 'junk', 'archive'}, ask('mailboxes'))
    top = ask('list', role='inbox', limit=2); check('names and subjects are decoded', {'Jürgen', 'Anna Berg'} == {m['sender'] for m in top} and 'Grüße aus Köln' in [m['subject'] for m in top], top)
    everything = b''.join(f.read_bytes() for f in work.rglob('*') if f.is_file() and 'server' not in f.parts and f.name != 'argonix-mail.sock')
    check('the password is nowhere in the clear', PASSWORD.encode() not in everything); check('only this person can read the store', all((f.stat().st_mode & 0o77) == 0 for f in (work/'data/argonix/mail').iterdir()))
    find = lambda q: [m['subject'] for m in ask('search', query=q)]
    check('search in HTML text', find('zebras') == ['Your invoice'], find('zebras')); check('search while typing, without accents', find('gru') == ['Grüße aus Köln'], find('gru')); check('search umlauts', find('koln') == ['Grüße aus Köln'], find('koln'))
    check('search by sender and unread', find('from:jürgen is:unread') == ['Grüße aus Köln'], find('from:jürgen is:unread')); check('search with attachment', find('has:attachment') == ['Your invoice']); check('odd searches do no harm', all(isinstance(find(q), list) for q in ('"', '*', 'a AND', "x' OR 1", '(', '-', 'NEAR(', ':')))
    inv = ask('search', query='zebras')[0]['id']; g = ask('get', id=inv)
    check('nothing active is left in a message', not re.search(r'script|onclick|javascript|<form|<input', g['html'].split('</style>', 1)[1]) and '42 zebras' in g['html'] and 'https://example.org/pay' in g['html'], g['html']); check('remote pictures are noticed and off', g['remote'] and not g['images'] and "img-src data:;" in g['html'] + ';' or 'img-src data:"' in g['html'])
    check('attachments are listed', [f['name'] for f in g['attachments']] == ['Invoice März.pdf'], g['attachments'])
    s1, s2 = (ask('save_attachment', id=inv, index=g['attachments'][0]['index'], folder=str(work/'dl'))['path'] for _ in 'ab'); check('and saved without overwriting', open(s1, 'rb').read() == b'%PDF-1.4 test' and s1 != s2, (s1, s2))
    n = len(events); p.deliver('jo@mail.test', mail('Lunch?', 'Shall we have lunch at noon?', mid='<lunch@example.org>')); t = time.time()
    got = until(lambda: next((e for e in events[n:] if e.get('event') == 'new'), None), 15); check('new mail is announced at once', got, events[n:]); print(f'     after {time.time() - t:.1f} s')
    slow = []
    for i in range(4):
        n = len(events); p.deliver('jo@mail.test', mail(f'One after another {i}', 'Each is announced.', mid=f'<row{i}@example.org>')); t = time.time()
        slow.append(time.time() - t if until(lambda: next((e for e in events[n:] if e.get('event') == 'new'), None), 5) else None); time.sleep(.3)
    check('and so is each that follows', all(x is not None and x < 3 for x in slow), slow)
    lunch = got['ids'][0]; ask('flag', ids=[lunch], flag='seen'); check('read here is read on the server', until(lambda: any(':2,' in f.name and 'S' in f.name.split(':2,')[1] for f in p.files('jo@mail.test') if b'Lunch?' in f.read_bytes())))
    r = ask('reply', id=lunch); check('a reply is prepared', r['to'] == 'Anna Berg <anna@example.org>' and r['subject'] == 'Re: Lunch?' and '> Shall we have lunch' in r['text'], r)
    r['text'] = 'Yes!\n' + r['text']; r['files'] = [s1]; o = ask('send', draft=r, delay=60); check('sending can be undone', ask('unsend', id=o['id'])['text'].startswith('Yes!') and not p.sent)
    ask('send', draft=r, delay=0); check('it is sent', until(lambda: p.sent), ask('outbox')); to, raw = p.sent[0]
    check('to the right person, as an answer, with the file', to == ['anna@example.org'] and b'In-Reply-To: <lunch@example.org>' in raw and b'Invoice' in raw, raw[:600]); check('and filed in Sent', until(lambda: len(p.files('jo@mail.test', 'Sent')) == 1 and len(ask('list', role='sent')) == 1)); check('the conversation is found', len(ask('thread', id=lunch)) == 2, ask('thread', id=lunch))
    check('no address, no sending', refused('send', draft={'to': ''}) and refused('send', draft={'to': 'nobody'}) and refused('send', draft={'to': 'a@example.org, bob'}))
    p.refuse = '554 no spam please'; ask('send', draft={'to': 'x@example.org', 'subject': 'Hi', 'text': 'x'}, delay=0); check('a refusal is kept and told', until(lambda: any(e.get('event') == 'unsent' for e in events)) and 'no spam' in ask('outbox')[0]['error'], ask('outbox')); p.refuse = None; ask('unsend', id=ask('outbox')[0]['id'])
    ask('move', ids=[lunch], role='archive'); check('archived at once here', 'Lunch?' not in [m['subject'] for m in ask('list', role='inbox')]); check('and on the server', until(lambda: len(p.files('jo@mail.test', 'Archive')) == 1 and [m['subject'] for m in ask('list', role='archive')] == ['Lunch?']))
    check('deleting for good only from the trash', 'Trash' in (refused('delete', ids=[ask('list', role='inbox')[0]['id']]) or '')); x = ask('list', role='archive')[0]['id']; ask('move', ids=[x], role='trash'); y = until(lambda: ask('list', role='trash')); ask('delete', ids=[y[0]['id']]); check('and then it is gone there too', until(lambda: not p.files('jo@mail.test', 'Trash')))
    old = next(f for f in p.files('jo@mail.test') if b'Old letter 7\n' in f.read_bytes().replace(b'\r', b'')); old.unlink(); ask('check'); check('deleted elsewhere is gone here', until(lambda: not find('"Old letter 7"')), find('"Old letter 7"'))
    ask('save_draft', draft={'to': 'a@example.org', 'text': 'half'}); d.terminate(); d.wait(); p.stop(); d = start()
    check('without a network the mail is there', len(ask('list', role='inbox')) == 65 and find('zebras') and until(lambda: ask('accounts')[0]['state'] == 'offline'), len(ask('list', role='inbox'))); check('drafts are kept', ask('drafts')[0]['draft']['text'] == 'half')
    ask('flag', ids=[inv], flag='flagged'); ask('send', draft={'to': 'late@example.org', 'subject': 'Later', 'text': 'x'}, delay=0); n = len(p.sent); p.start(); ask('check'); check('what was done offline is caught up', until(lambda: any('F' in f.name.split(':2,')[-1] for f in p.files('jo@mail.test') if b'zebras' in f.read_bytes()), 20))
    ask('remove_account', account=acc); check('a removed account leaves nothing', not ask('mailboxes') and not find('zebras') and not list((work/'config/argonix/mail').iterdir())); check('and the server keeps its mail', len(p.files('jo@mail.test')) == 65, len(p.files('jo@mail.test')))
finally:
    d.terminate(); p.stop()
    bad = [l for l in open(work/'maild.log') if re.search('Error|Traceback|Exception', l)]; print(*bad[-12:], sep='')
sys.exit(not ok)
