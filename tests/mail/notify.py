#!/usr/bin/env python3
"""Drive argonix-mail-notify on a bus of its own, with a notification server that answers for the person.
usage: dbus-run-session -- notify.py PROGRAM"""
import pathlib, subprocess, sys, tempfile, threading, time
seen = []; said = []; ok = True; d = tempfile.TemporaryDirectory(); subprocess.run(['cc', '-Wall', '-D_GNU_SOURCE', '-o', d.name + '/server', pathlib.Path(__file__).with_name('notify.c'), '-lsystemd'], check=True)
s = subprocess.Popen([d.name + '/server'], stdin=-1, stdout=-1, text=True, bufsize=1); assert s.stdout.readline() == 'ready\n'
def shown():
    for l in s.stdout: a = l.rstrip('\n').split('\t'); seen.append((*a[:5], a[5].split(',')[:-1], dict(x.split('=') for x in a[6].split(',')[:-1]), int(a[7])))
threading.Thread(target=shown, daemon=True).start()
p = subprocess.Popen([sys.argv[1], '/a/Mail.app', '/a/Calendar.app'], stdin=-1, stdout=-1, text=True, bufsize=1); threading.Thread(target=lambda: [said.append(l.rstrip('\n')) for l in p.stdout], daemon=True).start()
def until(f, t=4):
    e = time.time() + t
    while not f() and time.time() < e: time.sleep(.02)
    return f()
def check(what, good, more=''):
    global ok; ok &= bool(good); print('PASS' if good else 'FAIL', what, '' if good else more)
def signal(name, i, text): s.stdin.write(f'{name} {i} {text}'); s.stdin.flush(); time.sleep(.1)
p.stdin.write('m7\tmail\tTom Ökafor\tThe <b>train</b> & bus\nc9\tevent\tGarage\tat 9\nbroken line\nc10\tinvite\tDinner\tFriday\nm8\topen\tMail\t12 new\n'); p.stdin.flush()
check('every line that is whole is shown', until(lambda: len(seen) == 4), seen); a = seen + [()] * 4
check('mail: name, icon, marks taken off', a[0][:5] == ('Mail', '0', '/a/Mail.app/Contents/Resources/AppIcon.png', 'Tom Ökafor', 'The &lt;b&gt;train&lt;/b&gt; &amp; bus'), a[0])
check('mail: what can be done', a[0][5] == ['default', 'Open', 'inline-reply', 'Reply', 'read', 'Mark as Read', 'trash', 'Move to Trash'] and a[0][6] == {'category': 'email.arrived', 'sound-name': 'message-new-email'} and a[0][7] == -1, a[0])
check('what is due stays and can wait', a[1][0] == 'Calendar' and 'Calendar.app' in a[1][2] and a[1][5][2:] == ['snooze', 'Snooze'] and a[1][6]['sound-name'] == 'appointment-soon' and a[1][7] == 0, a[1]); check('an invitation is answered', a[2][5][2:] == ['accept', 'Accept', 'decline', 'Decline'] and a[3][5] == ['default', 'Open'], a[2:])
signal('ActionInvoked', 41, 'trash'); signal('ActionInvoked', 42, 'snooze'); signal('ActionInvoked', 999, 'trash'); signal('ActionInvoked', 41, 'inline-reply'); signal('NotificationReplied', 41, 'On my way|Jo')
check('the person\'s answers arrive, others do not', until(lambda: len(said) >= 3) and not time.sleep(.3) and said == ['m7\ttrash', 'c9\tsnooze', 'm7\tinline-reply\tOn my way\\nJo'], said)
p.stdin.close(); check('it ends with the service', p.wait(3) == 0); s.kill(); print('ALL PASS' if ok else 'SOME FAILED'); sys.exit(not ok)
