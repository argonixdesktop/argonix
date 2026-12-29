#!/usr/bin/python3 -I
"""What argonix-update accepts as Chrome and Firefox: their makers' lists as they are, and nothing that was changed on the way.
usage: browsers.py [make]     make also builds the packages from the 250 MB and looks at it. Needs the internet, changes nothing"""
import os, subprocess, sys, tempfile
top = os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(__file__)))); p = top + '/build/src/linux/update/argonix-update'
bad = 0
def load(change=lambda s: s, spoil=None):
    m = {'__name__': 'u'}; exec(compile(change(open(p).read()).replace('\nsys.exit(main())', ''), p, 'exec'), m)
    m['HERE'] = m['CACHE'] = T; fetch = m['fetch']
    def got(url, to, seconds=60):
        fetch(url, to, seconds)
        if spoil and url.endswith(spoil[0]): b = open(to, 'rb').read(); assert spoil[1] in b, spoil; open(to, 'wb').write(b.replace(*spoil[1:]))
    m['fetch'] = got; return m
def say(what, ok): global bad; bad += not ok; print('ok  ' if ok else 'BAD ', what)
def ask(b, what, want, had=None, **k):
    m = load(**k)
    try: r = m['newest'](b, had); r = 'new' if r else 'nothing'
    except m['Trouble']: r = 'refused'
    say(f'{b}: {what} -> {r}', r == want)
with tempfile.TemporaryDirectory(dir='/var/tmp') as T:
    for b, signer, name in (('chrome', "'signer': 'EB4C", b'google-chrome-stable_'), ('firefox', "'signer': '35BA", b'firefox_')):
        ask(b, 'none is there', 'new'); ask(b, 'an older one is there', 'new', had='1.0-1'); ask(b, 'a newer one is there', 'nothing', had='999.0-1')
        ask(b, 'signed by somebody else', 'refused', change=lambda s: s.replace(signer, "'signer': 'AAAA"))
        ask(b, 'another file in the list', 'refused', spoil=('/Packages', name, name[:-1] + b'-'))
        ask(b, 'another sum in what is signed', 'refused', spoil=('/InRelease', b'main/binary-amd64/Packages\n', b'main/binary-amd64/Packager\n'))
        ask(b, 'text before what is signed is not read', 'new', spoil=('/InRelease', b'-----BEGIN PGP SIGNED', b'SHA256:\n ' + b'0' * 64 + b' 1 main/binary-amd64/Packages\n-----BEGIN PGP SIGNED'))
        if 'make' in sys.argv:
            m = load(); g = m['newest'](b); d = T + '/' + b; os.mkdir(d); f = m['make'](g, d); l = subprocess.run(['bsdtar', '-tvf', f], capture_output=True, text=True).stdout; print('    ', os.path.basename(f), l.count('\n'), 'files')
            if b == 'chrome': say('the helper has its right', any(x.startswith('-rwsr-xr-x') and x.endswith('chrome-sandbox') for x in l.splitlines())); say('no Debian updater', 'cron' not in l)
            else: say('it starts by its name', 'usr/bin/firefox' in l); say('no mail for Firefox', 'mailto' not in subprocess.run(['bsdtar', '-xOf', f, 'usr/share/applications/firefox.desktop'], capture_output=True, text=True).stdout)
            say('all of it belongs to root', all(x.split()[2:4] == ['0', '0'] or x.split()[2:4] == ['root', 'root'] for x in l.splitlines()))
            os.mkdir(d + '2'); g['sum'] = '0' * 64
            try: m['make'](g, d + '2'); say('another file than the signed one is refused', False)
            except m['Trouble']: say('another file than the signed one is refused', True)
sys.exit(bad > 0)
