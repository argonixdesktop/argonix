#!/usr/bin/env python3
"""Calendar in the VM with two CalDAV accounts on this computer: calendar.py OUTDIR [--dark] [--wall NAME] [--size WxH] [--blank] [--file F] STEPS...
STEPS as for run.py. /out/more.sh, when given, runs in the guest once Calendar is open. What the servers hold at the end is printed"""
import argparse, datetime as dt, pathlib, shutil, subprocess, sys
here = pathlib.Path(__file__).resolve().parent; sys.path.insert(0, str(here.parent/'calendar'))
from server import Server, Calendar, event, PASSWORD
a = argparse.ArgumentParser(); a.add_argument('out'); a.add_argument('--dark', action='store_true'); a.add_argument('--wall', help='a wallpaper by its name'); a.add_argument('--size', default='1280x800'); a.add_argument('--blank', action='store_true'); a.add_argument('--app', default='Calendar')
a.add_argument('--file', action='append', default=[]); a.add_argument('steps', nargs='+'); o = a.parse_args(); work = pathlib.Path(o.out + '-server').resolve(); shutil.rmtree(work, ignore_errors=True)
one = Server(work/'one'); two = Server(work/'two', me='anna.berg@work.test', ca=one.ca); two.calendars = {'cal': Calendar('Team', '#cc73e1'), 'hol': Calendar('Holidays', '#a2845e', readonly=True)}; one.calendars.pop('tasks'); one.calendars.pop('team')
today = dt.date.today(); monday = today - dt.timedelta(today.weekday()); n = 0
def put(c, title, day, start, end, *more):
    global n; n += 1; d = monday + dt.timedelta(day)
    if start is None: x = (d.strftime('%Y%m%d'), (d + dt.timedelta(end)).strftime('%Y%m%d'))
    else: x = tuple(d.strftime('%Y%m%dT') + t.replace(':', '') + '00' for t in (start, end))
    c.put(f'e{n}.ics', event(f'e{n}', title, *x, *more, tz='America/Chicago'))
H, W, T, X = one.calendars['home'], one.calendars['work'], two.calendars['cal'], two.calendars['hol']
put(W, 'Standup', 0, '09:00', '09:15', 'RRULE:FREQ=WEEKLY;BYDAY=MO,TU,WE,TH,FR', 'LOCATION:Room 5'); put(H, 'Dentist', 1, '14:00', '15:00', 'LOCATION:Main Street 12'); put(W, 'Design review', 2, '10:00', '11:30', 'LOCATION:Studio', 'DESCRIPTION:Bring the drafts.')
put(T, 'Lunch with Tom', 2, '10:30', '12:00'); put(T, 'Budget', 2, '11:00', '12:30'); put(H, 'Yoga', 3, '18:00', '19:00', 'RRULE:FREQ=WEEKLY'); put(H, 'Trip to the lake', 4, None, 3); put(X, 'New Year', (dt.date(today.year + (today.month > 6), 1, 1) - monday).days, None, 1)
put(T, 'Board meeting', 3, '13:00', '14:00', 'ORGANIZER;CN=Priya Nair:mailto:priya@example.org', 'ATTENDEE;CN=Anna Berg;PARTSTAT=NEEDS-ACTION:mailto:anna.berg@work.test', 'ATTENDEE;CN=Tom Okafor;PARTSTAT=ACCEPTED:mailto:tom@example.org', 'ATTENDEE;CN=Priya Nair;PARTSTAT=ACCEPTED:mailto:priya@example.org', 'DESCRIPTION:The numbers of the last quarter and the plan for spring.')
put(W, 'Release', 4, '15:00', '17:30'); put(H, 'Dinner at Luna', 5, '19:30', '22:00'); put(H, 'Rent', 7, None, 1, 'RRULE:FREQ=MONTHLY'); put(W, 'Workshop', 8, None, 2)
root = work/'root.sh'; add = lambda s, me, name: f"""as "$ARGON_ROOT/bin/argonix-mail" call cal_connect '{{"url":"https://mail.test:{s.port}","login":"{me}","password":"{PASSWORD}","name":"{name}"}}' >> /out/result 2>&1"""
root.write_text(f'''while [ ! -d /home/tester ] || ! pgrep -x MenuBar > /dev/null; do sleep .2; done
mkdir -p /usr/vmkey /run/systemd/system/systemd-creds@.service.d
# systemd keeps no key in memory, where /var of the VM is
printf '[Service]\\nEnvironment=SYSTEMD_CREDENTIAL_SECRET=/usr/vmkey/credential.secret\\n' > /run/systemd/system/systemd-creds@.service.d/vm.conf; systemctl daemon-reload
i=$(ls /sys/class/net | grep -v lo | head -1); ip link set lo up; ip link set $i up; ip addr add 10.0.2.15/24 dev $i; ip route add default via 10.0.2.2
echo "10.0.2.2 mail.test" >> /etc/hosts
t=$(pgrep -x MenuBar); u=$(stat -c %u /proc/$t); export $(tr '\\0' '\\n' < /proc/$t/environ | grep -E '^(HOME|XDG_|WAYLAND_|DBUS_|ARGON_ROOT|FONTCONFIG|SSL_)' | tr '\\n' ' ')
as() {{ setpriv --reuid $u --regid $u --clear-groups "$@"; }}
cd /; as "$ARGON_ROOT/bin/argonix-maild" > /out/maild.log 2>&1 & sleep 1.5
{'' if o.blank else add(one, 'jo@mail.test', 'Jo Example') + chr(10) + add(two, 'anna.berg@work.test', 'Anna Berg')}
while ! pgrep -x Terminal > /dev/null; do sleep .2; done; sleep 2
as "$ARGON_ROOT/Applications/{o.app}.app/Contents/MacOS/{o.app}" > /out/calendar.log 2>&1 &
[ -f /out/more.sh ] && . /out/more.sh
sleep 600
''')
if o.dark: root.write_text('while [ ! -d /home/tester ]; do sleep .1; done\nmkdir -p /home/tester/.config; python3 -I -c "import plistlib; plistlib.dump({\'AppleInterfaceStyle\':\'Dark\'},open(\'/home/tester/.config/.GlobalPreferences.plist\',\'wb\'))"; chown -R tester: /home/tester/.config\n' + root.read_text())
if o.wall: root.write_text(f'while [ ! -d /home/tester ]; do sleep .1; done\nmkdir -p /home/tester/.config; python3 -I -c "import plistlib; plistlib.dump({{\'DesktopPicture\':\'{o.wall}\'}},open(\'/home/tester/.config/org.puredarwin.Dock.plist\',\'wb\'))"; chown -R tester: /home/tester/.config\n' + root.read_text())
r = subprocess.run([sys.executable, here/'run.py', o.out, '--net', '--gl', '--systemd', '--size', o.size, '--env', 'SSL_CERT_FILE=/out/ca.pem', '--file', one.ca, '--file', root, *(x for f in o.file for x in ('--file', f)), *o.steps]).returncode
for s in (one, two):
    for k, c in s.calendars.items(): print('==', s.me, c.name, '\n' + '\n'.join(' | '.join(l for l in d.replace('\r\n ', '').split('\r\n') if l.startswith(('SUMMARY', 'DTSTART', 'DTEND', 'RRULE', 'LOCATION', 'EXDATE', 'RECUR', 'TRIGGER', 'ATTENDEE'))) for _, d in c.items.values()))
sys.exit(r)
