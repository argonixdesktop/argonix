#!/usr/bin/env python3
"""Rules and the cleaning of Junk, against a provider of its own: rules.py DOVECOT_ROOT MAILD WORKDIR"""
import json, os, pathlib, re, shutil, socket, subprocess, sys, threading, time
from email.message import EmailMessage
from server import Provider, PASSWORD
root, maild, work = sys.argv[1], os.path.abspath(sys.argv[2]), pathlib.Path(sys.argv[3]).resolve(); shutil.rmtree(work, ignore_errors=True); work.mkdir(parents=True); ok = True; me = 'jo@mail.test'
def check(what, good, more=''):
    global ok; ok &= bool(good); print('PASS' if good else 'FAIL', what, '' if good else more, flush=True)
class Refused(Exception): pass
def until(f, seconds=12):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if r := f(): return r
        except (Refused, FileNotFoundError, StopIteration): pass  # the server renames a file to change its flags
        time.sleep(.1)
n = 0
def mail(subject, sender, text='Hello', ago=0, box='', seen=False, mid=None):
    global n; n += 1; m = EmailMessage(); m['From'], m['To'], m['Subject'], m['Message-ID'] = sender, me, subject, mid or f'<r{n}@example.org>'; m['Date'] = time.strftime('%a, %d %b %Y %H:%M:%S +0000', time.gmtime()); m.set_content(text); p.deliver(me, m.as_bytes(), box, seen, time.time() - ago * 86400)
p = Provider(root, work/'server'); there = lambda box='': [re.search(rb'^Subject: (.*?)\r?$', t, re.M)[1].decode() for t in p.texts(me, box)]
for i in range(3): mail(f'Offer {i}', 'Shop <news@shop.example>', seen=True)
mail('From a friend', 'Anna <anna@example.org>', seen=True); mail('Forged date, old junk', 'x@spam.example', ago=45, box='Junk'); mail('Ten days old', 'x@spam.example', ago=10, box='Junk'); mail('New junk', 'x@spam.example', ago=1, box='Junk'); mail('Old in the inbox', 'Bob <bob@example.org>', ago=60, seen=True); mail('Old in Trash', 'x@example.org', ago=60, box='Trash')
p.start(); run = work/'run'; run.mkdir(mode=0o700); (work/'bin').mkdir(); shutil.copy(maild, work/'bin/argonix-maild'); note = work/'bin/argonix-mail-notify'; note.write_text(f'#!/bin/bash\ncat >> {work}/told\n'); note.chmod(0o755); told = lambda: (work/'told').read_text() if (work/'told').exists() else ''
env = {**os.environ, 'XDG_RUNTIME_DIR': str(run), 'XDG_DATA_HOME': str(work/'data'), 'XDG_CONFIG_HOME': str(work/'config'), 'SSL_CERT_FILE': str(p.ca), 'DBUS_SESSION_BUS_ADDRESS': 'unix:path=/nonexistent', 'HOME': str(work)}
def ask(method, **a):
    s = socket.socket(socket.AF_UNIX); s.settimeout(70)
    try: s.connect(str(run/'argonix-mail.sock'))
    except OSError: raise Refused('off')
    s.sendall((json.dumps({'id': 1, 'method': method, 'params': a}) + '\n').encode()); r = json.loads(s.makefile().readline())
    if 'error' in r: raise Refused(r['error'])
    return r['result']
def refused(method, **a):
    try: ask(method, **a)
    except Refused as e: return str(e)
def start(): d = subprocess.Popen([work/'bin/argonix-maild'], env=env, stderr=open(work/'maild.log', 'a')); until(lambda: ask('help')); return d
d = start(); names = lambda role: [m['subject'] for m in ask('list', role=role)]
try:
    ask('add_account', address=me, name='Jo', password=PASSWORD, imap_host='localhost', imap_port=p.imap, smtp_host='localhost', smtp_port=p.smtp); until(lambda: ask('accounts')[0]['state'] == 'ready' and len(names('inbox')) == 5 and len(names('junk')) == 3)
    check('nothing is on at first', ask('rules') == [] and ask('mail_settings') == {'junk_days': 0}); shop = dict(field='sender', value='news@shop.example', act='delete')
    t = ask('try_rule', **shop); check('a rule can be tried', t['count'] == 3 and len(names('inbox')) == 5, t); r = ask('add_rule', **shop); check('made, it leaves what is there', r['count'] == 0 and len(names('inbox')) == 5)
    check('the same once more is the same one', ask('add_rule', **{**shop, 'value': 'News@Shop.example'})['id'] == r['id'] and len(ask('rules')) == 1); check('what fits everything is refused', refused('add_rule', field='sender', value=' a ', act='delete') and refused('add_rule', field='sender', value='', act='delete') and refused('add_rule', field='x', value='abcd', act='delete'))
    ask('add_rule', field='subject', value='receipt', act='archive'); ask('add_rule', field='words', value='unsubscribe', act='read'); ask('add_rule', field='sender', value='@lists.example', act='move', mailbox=next(b['id'] for b in ask('mailboxes') if b['role'] == 'drafts'))
    check('into the inbox itself makes no sense', refused('add_rule', field='sender', value='abcd', act='move', mailbox=next(b['id'] for b in ask('mailboxes') if b['role'] == 'inbox')))
    mail('Offer 3', 'Shop <news@shop.example>', mid='<offer3@shop.example>'); mail('Your receipt', 'Store <s@store.example>'); mail('Digest', 'List <a@b.lists.example>'); mail('Weekly', 'W <w@w.example>', 'words\n\nUnsubscribe here'); mail('Not that shop', 'Shop <news@shop.example.org>'); mail('A real one', 'Tom <tom@example.org>')
    check('each goes where it belongs', until(lambda: there('Trash').count('Offer 3') == 1 and 'Your receipt' in there('Archive') and 'Digest' in there('Drafts')), (there('Trash'), there('Archive'), there('Drafts'), there()))
    check('the rest stays', until(lambda: set(names('inbox')) == {'Offer 0', 'Offer 1', 'Offer 2', 'From a friend', 'Old in the inbox', 'Weekly', 'Not that shop', 'A real one'}), names('inbox')); check('what is to be read is read', until(lambda: next(m for m in ask('list', role='inbox') if m['subject'] == 'Weekly')['seen'] == 1))
    check('only the rest is announced', until(lambda: 'A real one' in told() and 'Not that shop' in told()) and not re.search('Offer 3|receipt|Digest|Weekly', told()), told()); check('it is counted', {x['value']: x['hits'] for x in ask('rules')} == {'news@shop.example': 1, 'receipt': 1, 'unsubscribe': 1, '@lists.example': 1}, ask('rules'))
    back = next(m['id'] for m in ask('list', role='trash') if m['subject'] == 'Offer 3'); ask('move', ids=[back], role='inbox'); until(lambda: 'Offer 3' in there()); time.sleep(1.5); check('what the person takes back stays back', 'Offer 3' in names('inbox') and 'Offer 3' in there(), names('inbox'))
    ask('edit_rule', id=r['id'], active=False); mail('Offer 4', 'Shop <news@shop.example>'); check('one that is off does nothing', until(lambda: 'Offer 4' in told()) and 'Offer 4' in names('inbox'))
    d.terminate(); d.wait(); mail('Offer 5', 'Shop <news@shop.example>'); mail('Receipt two', 'x@store.example'); d = start(); check('what came while the computer was off is sorted too', until(lambda: 'Receipt two' in there('Archive') and 'Offer 5' in names('inbox')), (names('inbox'), there('Archive')))
    x = ask('add_rule', **shop, now=True); check('on wish also what is there already', x['count'] == 6 and until(lambda: sum(s.startswith('Offer') for s in there('Trash')) == 6) and not any(s.startswith('Offer') for s in names('inbox')), (x, there('Trash')))
    check('rules never delete for good', len(there()) + len(there('Trash')) + len(there('Archive')) + len(there('Drafts')) == 15, (there(), there('Trash'), there('Archive'), there('Drafts')))
    # junk
    moved = next(m['id'] for m in ask('list', role='inbox') if m['subject'] == 'Old in the inbox'); ask('move', ids=[moved], role='junk'); until(lambda: 'Old in the inbox' in there('Junk') and 'Old in the inbox' in names('junk')); check('all junk is still there', len(there('Junk')) == 4)
    check('odd numbers are refused', refused('mail_settings', junk_days=-1) and refused('mail_settings', junk_days=9999)); ask('mail_settings', junk_days=30); check('junk of more than 30 days goes', until(lambda: 'Forged date, old junk' not in there('Junk') and 'Forged date, old junk' not in names('junk')), there('Junk'))
    time.sleep(.5); check('newer junk, and old mail that came there today, stays', set(there('Junk')) == {'Ten days old', 'New junk', 'Old in the inbox'} == set(names('junk')), there('Junk')); check('other mailboxes are not touched', 'Old in Trash' in there('Trash'))
    ask('mail_settings', junk_days=7); check('or of more than 7', until(lambda: set(there('Junk')) == {'New junk', 'Old in the inbox'}), there('Junk')); ask('mail_settings', junk_days=0)
    e = ask('empty', role='junk'); check('Junk is emptied at once', e['count'] == 2 and names('junk') == []); mail('Too late for that', 'x@spam.example', box='Junk'); check('on the server too, but not what came after', until(lambda: there('Junk') == ['Too late for that']), there('Junk')); ask('check'); check('which is shown', until(lambda: names('junk') == ['Too late for that']), names('junk'))
    check('the inbox cannot be emptied', refused('empty', role='inbox')); k = len(there()); ask('empty', role='trash'); check('Trash can', until(lambda: there('Trash') == [] and names('trash') == []) and len(there()) == k, there('Trash'))
    p.stop(); a = names('inbox'); mail('Offline junk', 'x@spam.example', box='Junk'); y = ask('empty', role='junk'); check('without a network it waits', y['count'] == 1 and names('junk') == [] and 'Too late for that' in there('Junk')); p.start(); ask('check'); check('and is done later', until(lambda: there('Junk') == ['Offline junk']), there('Junk'))
    # a server that numbers its messages anew: the old numbers mean other messages now
    p.stop(); ask('move', ids=[next(m['id'] for m in ask('list', role='inbox') if m['subject'] == 'A real one')], role='trash'); [f.unlink(missing_ok=True) for f in (p.dir/'mail'/me).glob('dovecot*')]; mail('Another one', 'Eve <eve@example.org>'); k = len(there()); p.start(); ask('check'); until(lambda: 'Another one' in names('inbox')); time.sleep(1.5); check('no message is mistaken for another', len(there()) == k and there('Trash') in ([], ['A real one']), (there(), there('Trash')))
finally: d.terminate(); d.wait(); p.stop(); print(*[l for l in open(work/'maild.log') if not re.search('ready|refused .os error 111|hung up', l)][-12:], sep='')
print('ALL PASS' if ok else 'SOME FAILED'); sys.exit(not ok)
