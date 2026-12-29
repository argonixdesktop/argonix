#!/usr/bin/env python3
"""Mail in the VM with a provider on this computer: mail.py DOVECOT_ROOT OUTDIR [--dark] [--wall NAME] [--size WxH] [--blank] [--new SECONDS] STEPS...
--blank: no account yet. --new: another message arrives so many seconds after the start. STEPS as for run.py"""
import argparse, os, pathlib, shutil, subprocess, sys, threading, time
from email.message import EmailMessage
here = pathlib.Path(__file__).resolve().parent; sys.path.insert(0, str(here.parent/'mail'))
from server import Provider, PASSWORD
a = argparse.ArgumentParser(); a.add_argument('root'); a.add_argument('out'); a.add_argument('--dark', action='store_true'); a.add_argument('--wall', help='a wallpaper by its name'); a.add_argument('--size', default='1280x800')
a.add_argument('--blank', action='store_true'); a.add_argument('--ports', default='0,0', help='IMAP,SMTP'); a.add_argument('--new', type=float); a.add_argument('--file', action='append', default=[]); a.add_argument('steps', nargs='+'); o = a.parse_args()
work = pathlib.Path(o.out + '-server').resolve(); shutil.rmtree(work, ignore_errors=True); me = 'jo@mail.test'
p = Provider(o.root, work, *map(int, o.ports.split(','))); now = time.time(); ids = 0
def mail(subject, text, sender, ago, markup=None, files=(), box='', seen=True, to=f'Jo Example <{me}>', **h):
    global ids; ids += 1; m = EmailMessage(); m['From'] = sender; m['To'] = to; m['Subject'] = subject; m['Message-ID'] = h.pop('mid', f'<m{ids}@example.org>')
    m['Date'] = time.strftime('%a, %d %b %Y %H:%M:%S +0000', time.gmtime(now - ago * 3600))
    for k, v in h.items(): m[k.replace('_', '-')] = v
    m.set_content(text)
    if markup: m.add_alternative(markup, subtype='html')
    for n, d in files: m.add_attachment(d, maintype='application', subtype=n.rpartition('.')[2], filename=n)
    p.deliver(me, m.as_bytes(), box, seen, now - ago * 3600)
NEWS = '''<html><body style="margin:0;background:#eef1f6"><table width="100%" cellpadding="0" cellspacing="0"><tr><td align="center" style="padding:28px">
<table width="560" cellpadding="0" cellspacing="0" style="background:#ffffff;border-radius:14px;overflow:hidden;font-family:Helvetica,Arial,sans-serif">
<tr><td style="background:linear-gradient(120deg,#ff8a5c,#e0457b);padding:34px;color:#fff;font-size:28px;font-weight:bold">The Garden Letter</td></tr>
<tr><td style="padding:28px;font-size:15px;line-height:1.6;color:#333"><p>Hello Jo,</p><p>the <b>first frost</b> is close. Three things to do this week:</p><ul><li>Bring the lemon tree inside</li><li>Cover the roses</li><li>Plant garlic</li></ul>
<img src="https://pictures.example/roses.jpg" width="500" height="120" alt="Roses in autumn" style="background:#dfe5ee"><p><a href="https://garden.example/frost" style="display:inline-block;background:#e0457b;color:#fff;padding:12px 22px;border-radius:8px;text-decoration:none">Read the guide</a></p></td></tr>
<tr><td style="padding:18px 28px;background:#f6f7fa;color:#888;font-size:12px">You get this because you like gardens. <a href="https://garden.example/off">Unsubscribe</a></td></tr></table></td></tr></table></body></html>'''
mail('Autumn in the garden: what to do before the frost', 'Plain words of the letter', 'The Garden Letter <letter@garden.example>', .4, NEWS, seen=False)
mail('Photos from the lake', 'Hi Jo,\n\nhere are the pictures from Saturday. The one with the heron is my favourite.\n\nSee you on Friday?\n\nAnna', 'Anna Berg <anna@example.org>', 2, files=[('lake-pictures.zip', os.urandom(24000)), ('Map of the lake.pdf', b'%PDF-1.4 test' * 900)], seen=False)
mail('Friday', 'Friday at seven works for me.\n\nTom', 'Tom Okafor <tom@example.org>', 30, mid='<f1@example.org>')
mail('Re: Friday', 'Great, I bring the salad.\n\nOn Friday Tom wrote:\n> Friday at seven works for me.', 'Anna Berg <anna@example.org>', 27, mid='<f2@example.org>', In_Reply_To='<f1@example.org>', References='<f1@example.org>')
for i, (who, s) in enumerate([('Library <desk@library.example>', 'Two books are due on Monday'), ('Jürgen Weiß <juergen@example.org>', 'Grüße aus Köln'), ('Bike Shop <hello@bikes.example>', 'Your bike is ready'), ('Priya Nair <priya@example.org>', 'Notes from the meeting'),
                              ('Travel Desk <desk@travel.example>', 'Your train to Hamburg'), ('Mei Lin <mei@example.org>', 'Recipe for the dumplings'), ('Water Works <info@water.example>', 'Meter reading in October')] * 3):
    mail(s, f'Hello Jo,\n\nthis is about {s.lower()}. There is a little more to read here.\n\nRegards', who, 40 + i * 31)
mail('Lunch', 'Shall we?', f'Jo Example <{me}>', 50, to='Tom Okafor <tom@example.org>', box='Sent'); mail('Plans for the shed', 'Wood, nails, paint.', 'Tom Okafor <tom@example.org>', 90, box='Projects.House', seen=True)
mail('You won', 'Click now', 'Prize <prize@spam.example>', 5, box='Junk', seen=False); p.start()
root = work/'root.sh'; root.write_text(f'''while [ ! -d /home/tester ] || ! pgrep -x MenuBar > /dev/null; do sleep .2; done
mkdir -p /usr/vmkey /run/systemd/system/systemd-creds@.service.d
# systemd keeps no key in memory, where /var of the VM is
printf '[Service]\\nEnvironment=SYSTEMD_CREDENTIAL_SECRET=/usr/vmkey/credential.secret\\n' > /run/systemd/system/systemd-creds@.service.d/vm.conf; systemctl daemon-reload
i=$(ls /sys/class/net | grep -v lo | head -1); ip link set lo up; ip link set $i up; ip addr add 10.0.2.15/24 dev $i; ip route add default via 10.0.2.2
echo "10.0.2.2 mail.test" >> /etc/hosts
t=$(pgrep -x MenuBar); u=$(stat -c %u /proc/$t); export $(tr '\\0' '\\n' < /proc/$t/environ | grep -E '^(HOME|XDG_|WAYLAND_|DBUS_|ARGON_ROOT|FONTCONFIG|SSL_)' | tr '\\n' ' ')
as() {{ setpriv --reuid $u --regid $u --clear-groups "$@"; }}
cd /; {'' if o.blank else f"""as "$ARGON_ROOT/bin/argonix-maild" > /out/maild.log 2>&1 & sleep 1.5
as "$ARGON_ROOT/bin/argonix-mail" call add_account '{{"address":"{me}","name":"Jo Example","password":"{PASSWORD}","imap_host":"mail.test","imap_port":{p.imap},"smtp_host":"mail.test","smtp_port":{p.smtp}}}' > /out/result 2>&1
sleep 2"""}
# the session's own Terminal comes first, so that Mail is in front
while ! pgrep -x Terminal > /dev/null; do sleep .2; done; sleep 2
as "$ARGON_ROOT/Applications/Mail.app/Contents/MacOS/Mail" > /out/mail.log 2>&1 &
[ -f /out/more.sh ] && . /out/more.sh
sleep 600
''')
extra = []
if o.dark:
    (work/'dark.sh').write_text('while [ ! -d /home/tester ]; do sleep .1; done\nmkdir -p /home/tester/.config; python3 -I -c "import plistlib; plistlib.dump({\'AppleInterfaceStyle\':\'Dark\'},open(\'/home/tester/.config/.GlobalPreferences.plist\',\'wb\'))"; chown -R tester: /home/tester/.config\n')
    root.write_text((work/'dark.sh').read_text() + root.read_text())
if o.wall: root.write_text(f'while [ ! -d /home/tester ]; do sleep .1; done\nmkdir -p /home/tester/.config; python3 -I -c "import plistlib; plistlib.dump({{\'DesktopPicture\':\'{o.wall}\'}},open(\'/home/tester/.config/org.puredarwin.Dock.plist\',\'wb\'))"; chown -R tester: /home/tester/.config\n' + root.read_text())
def later():
    time.sleep(o.new); global now; now = time.time(); mail('The train is late', 'I am at the station at 18:40, not before.\n\nTom', 'Tom Okafor <tom@example.org>', 0, seen=False)
if o.new: threading.Thread(target=later, daemon=True).start()
try: r = subprocess.run([sys.executable, here/'run.py', o.out, '--net', '--gl', '--systemd', '--size', o.size, '--env', 'SSL_CERT_FILE=/out/ca.pem', '--file', p.ca, '--file', root, *(x for f in o.file for x in ('--file', f)), *o.steps]).returncode
finally:
    p.stop()
    for to, d in p.sent: print('sent to', to, d.decode('utf-8', 'replace')[:1500])
print('ports', p.imap, p.smtp); sys.exit(r)
