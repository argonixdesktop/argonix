#!/usr/bin/env python3
"""The calendars of argonix-maild against a server of their own: service.py MAILD WORKDIR [plain]"""
import datetime as dt, json, os, pathlib, re, shutil, socket, subprocess, sys, threading, time, zoneinfo
from server import Server, Calendar, event, PASSWORD
maild, work, plain = os.path.abspath(sys.argv[1]), pathlib.Path(sys.argv[2]).resolve(), 'plain' in sys.argv[3:]
shutil.rmtree(work, ignore_errors=True); work.mkdir(parents=True); ok = True
def check(what, good, more=''):
    global ok; ok &= bool(good); print('PASS' if good else 'FAIL', what, '' if good else more, flush=True)
class Refused(Exception): pass
def until(f, seconds=8):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if r := f(): return r
        except (Refused, KeyError, IndexError, StopIteration): pass
        time.sleep(.05)
s = Server(work/'server', plain=plain); Z = zoneinfo.ZoneInfo('America/Chicago'); T = lambda *a: int(dt.datetime(*a, tzinfo=Z).timestamp())
home, workc = s.calendars['home'], s.calendars['work']
for i in range(90): home.put(f'e{i}.ics', event(f'e{i}', f'Old thing {i}', f'2025{1 + i % 12:02d}{1 + i % 28:02d}T100000', f'2025{1 + i % 12:02d}{1 + i % 28:02d}T110000'))
workc.put('stand.ics', event('stand', 'Standup', '20270104T090000', '20270104T091500', 'RRULE:FREQ=WEEKLY;BYDAY=MO,WE,FR', 'EXDATE;TZID=America/Chicago:20270106T090000', 'X-KEEP;P="a:b":me', 'LOCATION:Room 5'))
home.put('trip.ics', event('trip', 'Trip to the lake', '20270108', '20270111')); s.calendars['team'].put('t.ics', event('t', 'All hands', '20270105T150000Z', '20270105T160000Z')); s.calendars['tasks'].put('x.ics', event('x', 'A task', '20270105'))
run = work/'run'; run.mkdir(mode=0o700); note = work/'bin'; note.mkdir()
# in place of the notification helper: what it is told is written down, and answers come from a file
shutil.copytree(pathlib.Path(maild).parent, note, dirs_exist_ok=True) if not (pathlib.Path(maild).parent/'neuswc').exists() else [shutil.copy(pathlib.Path(maild).parent/n, note/n) for n in ('argonix-maild', 'argonix-ical.py', 'argonix-calendar.py')]
for f in (pathlib.Path(maild).parent.parent/'calendar').glob('*.py') if (pathlib.Path(maild).parent.parent/'calendar').exists() else (): shutil.copy(f, note)
(note/'argonix-mail-notify').write_text(f'#!/bin/bash\n(touch {work}/answers; tail -n +1 -f {work}/answers) & while IFS= read -r l; do echo "$l" >> {work}/told; done; kill $!\n'); (note/'argonix-mail-notify').chmod(0o755)
env = {**os.environ, 'XDG_RUNTIME_DIR': str(run), 'XDG_DATA_HOME': str(work/'data'), 'XDG_CONFIG_HOME': str(work/'config'), 'SSL_CERT_FILE': str(s.ca), 'HOME': str(work), 'TZ': 'America/Chicago'}
def start(): d = subprocess.Popen([note/'argonix-maild'], env=env, stderr=open(work/'maild.log', 'a')); time.sleep(.2); until(lambda: ask('cal_settings') is not None); return d
def ask(method, **a):
    c = socket.socket(socket.AF_UNIX); c.settimeout(70)
    try: c.connect(str(run/'argonix-mail.sock'))
    except OSError: raise Refused('off')
    c.sendall((json.dumps({'id': 1, 'method': method, 'params': a}) + '\n').encode()); r = json.loads(c.makefile().readline())
    if 'error' in r: raise Refused(r['error'])
    return r['result']
def refused(m, **a):
    try: ask(m, **a)
    except Refused as e: return str(e)
def told(): return (work/'told').read_text() if (work/'told').exists() else ''
d = start()
ev = lambda a, b, **k: ask('cal_events', start=a, end=b, **k); names = lambda a, b: [e['title'] for e in ev(a, b)]; day = lambda t: dt.datetime.fromtimestamp(t, Z).strftime('%m%d%H%M')
cals = lambda: {c['name']: c for a in ask('cal_calendars')['accounts'] for c in a['calendars']}; week = (T(2027, 1, 4), T(2027, 1, 18))
try:
    a = ask('cal_calendars')['accounts']; check('without an account there are two calendars on this computer', [c['name'] for c in a[0]['calendars']] == ['Home', 'Work'] and a[0]['id'] == 0, a)
    check('a wrong password is refused in plain words', 'password' in (refused('cal_connect', url=s.url, login='jo@mail.test', password='no') or '')); check('an address that is not encrypted gets nothing', 'https' in (refused('cal_connect', url='http://localhost', login='a', password='b') or ''))
    acc = ask('cal_connect', url=f'localhost:{s.port}', login='jo@mail.test', password=PASSWORD, name='Jo Test')['id']; t = time.time()
    ready = until(lambda: next(a for a in ask('cal_calendars')['accounts'] if a['id'] == acc and a['state'] == 'ready')); check('the calendars are found, task lists not', ready and {c['name'] for c in ready['calendars']} == {'Home', 'Work', 'Team'}, ask('cal_calendars')); print(f'     in {time.time() - t:.1f} s')
    check('Mail does not show an account without mail', ask('accounts') == [] and len(ask('accounts', all=True)) == 1); C = {c['name']: c for c in ready['calendars']}
    check('one that is only for reading is known as such', C['Team']['readonly'] and not C['Home']['readonly'] and C['Home']['colour'] == '#1badf8', C)
    check('everything arrives', len(ev(T(2025, 1, 1), T(2026, 1, 1))) == 90 and 'All hands' in names(*week))
    st = [day(e['start']) for e in ev(*week) if e['title'] == 'Standup']; check('a repeating one without its exception', st == ['01040900', '01080900', '01110900', '01130900', '01150900'], st)
    st = [e for e in ev(T(2027, 7, 5), T(2027, 7, 6))]; check('nine stays nine in summer', day(st[0]['start']) == '07050900', st)
    trip = next(e for e in ev(*week) if e['title'].startswith('Trip')); check('whole days', trip['allday'] and (trip['start'], trip['end']) == (T(2027, 1, 8), T(2027, 1, 11)), trip)
    # changes from here
    n = ask('cal_save', fields={'title': 'Zahnarzt, Köln; früh\nzweite', 'start': T(2027, 1, 5, 14), 'end': T(2027, 1, 5, 15), 'calendar': C['Home']['id'], 'notes': 'x' * 300 + 'ü' * 80, 'place': 'Café'})
    up = until(lambda: next(v[1] for k, v in home.items.items() if 'Zahnarzt' in v[1])); check('a new one gets to the server, with its zone and an alert', up and 'BEGIN:VTIMEZONE' in up and 'TRIGGER:-PT15M' in up and r'Zahnarzt\, Köln\; früh\nzweite' in up.replace('\r\n ', ''), up)
    g = ask('cal_get', item=n['item']); check('and is read back whole', g['title'] == 'Zahnarzt, Köln; früh\nzweite' and g['notes'].endswith('ü' * 80) and g['alarms'] == [15] and not g['repeats'], g)
    std = next(e for e in ev(*week) if e['title'] == 'Standup' and day(e['start']) == '01110900'); data = lambda: workc.items['stand.ics'][1].replace('\r\n ', '')
    ask('cal_save', item=std['item'], key=std['key'], scope='this', fields={'start': T(2027, 1, 11, 10), 'end': T(2027, 1, 11, 10, 30), 'title': 'Standup, later'})
    st = [(e['title'], day(e['start'])) for e in ev(*week) if 'Standup' in e['title']]; check('one time of a series alone moves', st == [('Standup', '01040900'), ('Standup', '01080900'), ('Standup, later', '01111000'), ('Standup', '01130900'), ('Standup', '01150900')], st)
    check('the server has it, and what it did not understand', until(lambda: 'RECURRENCE-ID;TZID=America/Chicago:20270111T090000' in data() and 'X-KEEP;P="a:b":me' in data()), data())
    std = next(e for e in ev(*week) if day(e['start']) == '01130900'); r = ask('cal_save', item=std['item'], key=std['key'], scope='all', fields={'start': T(2027, 1, 13, 8), 'end': T(2027, 1, 13, 8, 15)})
    st = [day(e['start']) for e in ev(*week) if 'Standup' in e['title']]; check('the whole series moves, its exceptions with it', st == ['01040800', '01080800', '01111000', '01130800', '01150800'], st)
    ask('cal_undo'); st = [day(e['start']) for e in ev(*week) if 'Standup' in e['title']]; check('undo', st == ['01040900', '01080900', '01111000', '01130900', '01150900'], st)
    ask('cal_redo'); st = [day(e['start']) for e in ev(*week) if 'Standup' in e['title']]; check('redo', st == ['01040800', '01080800', '01111000', '01130800', '01150800'], st); ask('cal_undo')
    std = next(e for e in ev(*week) if day(e['start']) == '01130900'); r = ask('cal_save', item=std['item'], key=std['key'], scope='future', fields={'title': 'Sync', 'start': T(2027, 1, 13, 11), 'end': T(2027, 1, 13, 11, 15)})
    st = [(e['title'], day(e['start'])) for e in ev(T(2027, 1, 4), T(2027, 1, 23)) if e['title'][:4] in ('Stan', 'Sync')]; check('from one time on', st == [('Standup', '01040900'), ('Standup', '01080900'), ('Standup, later', '01111000'), ('Sync', '01131100'), ('Sync', '01151100'), ('Sync', '01181100'), ('Sync', '01201100'), ('Sync', '01221100')], st)
    check('the server has two series', until(lambda: len(workc.items) == 2 and 'UNTIL=20270113T145959Z' in data()), (len(workc.items), data()))
    ask('cal_delete', item=r['item'], key=r['key'], scope='this'); sy = [day(e['start']) for e in ev(*week) if e['title'] == 'Sync']; check('one time taken out', sy == ['01151100'], sy)
    ask('cal_undo'); ask('cal_undo'); st = [day(e['start']) for e in ev(T(2027, 1, 4), T(2027, 1, 23)) if e['title'][:4] in ('Stan', 'Sync')]; check('undo joins the series again', st == ['01040900', '01080900', '01111000', '01130900', '01150900', '01180900', '01200900', '01220900'], st); check('also on the server', until(lambda: len(workc.items) == 1 and 'UNTIL' not in data()), workc.items.keys())
    ask('cal_save', item=trip['item'], fields={'start': T(2027, 1, 9), 'end': T(2027, 1, 12), 'allday': True}); check('whole days stay whole days', until(lambda: 'DTSTART;VALUE=DATE:20270109' in home.items['trip.ics'][1] and 'DTEND;VALUE=DATE:20270112' in home.items['trip.ics'][1]), home.items['trip.ics'][1])
    ask('cal_save', item=trip['item'], fields={'calendar': C['Work']['id']}); check('to another calendar', until(lambda: 'trip.ics' not in home.items and any('Trip' in v[1] for v in workc.items.values())), (list(home.items)[-3:], list(workc.items)))
    q = ask('cal_quick', text='Lunch with Anna 2027-01-07 12-1pm at Luna'); g = ask('cal_get', item=q['item']); check('a sentence becomes an event', (g['title'], g['place'], g['start'], g['end']) == ('Lunch with Anna', 'Luna', T(2027, 1, 7, 12), T(2027, 1, 7, 13)), g)
    check('search', [e['title'] for e in ask('cal_search', query='anna luna')] == ['Lunch with Anna'] and ask('cal_search', query='room 5')[0]['title'].startswith('Standup')); check('one for reading cannot be changed', 'only be read' in (refused('cal_save', item=next(e for e in ev(*week) if e['title'] == 'All hands')['item'], fields={'title': 'x'}) or ''))
    w = ask('cal_save', fields={'title': 'Bin day', 'allday': True, 'start': T(2027, 2, 1), 'end': T(2027, 2, 2), 'repeat': {'freq': 'weekly', 'interval': 2, 'days': [0], 'count': 3}}); st = [day(e['start']) for e in ev(T(2027, 1, 20), T(2027, 5, 1)) if e['title'] == 'Bin day']; check('every two weeks, three times, whole days', st == ['02010000', '02150000', '03010000'], st)
    g = ask('cal_get', item=w['item'], key=w['key']); check('said in words', g['repeat']['text'] == 'Every 2 weeks on Monday' and not g['repeat']['other'] and g['alarms'] == [], g['repeat'])
    ask('cal_save', item=w['item'], key='20270215', scope='all', fields={'start': T(2027, 2, 16), 'end': T(2027, 2, 17), 'allday': True}); st = [day(e['start']) for e in ev(T(2027, 1, 20), T(2027, 5, 1)) if e['title'] == 'Bin day']; check('a weekly one takes its weekday along', st == ['02020000', '02160000', '03020000'], st)
    # changes from elsewhere
    home.put('new.ics', event('new', 'From the phone', '20270106T180000', '20270106T190000')); home.drop('e5.ics'); old = home.items['e6.ics'][1]; home.put('e6.ics', old.replace('Old thing 6', 'Renamed')); time.sleep(.3); ask('cal_refresh')
    check('what the phone changed arrives', until(lambda: 'From the phone' in names(*week) and len(ev(T(2025, 1, 1), T(2026, 1, 1))) == 89 and 'Renamed' in names(T(2025, 1, 1), T(2026, 1, 1))), len(ev(T(2025, 1, 1), T(2026, 1, 1))))
    time.sleep(.5); seen = len(s.seen); ask('cal_refresh'); time.sleep(.6); check('nothing new costs one question', len(s.seen) - seen == 1, s.seen[seen:])
    s.down = True; new = next(e for e in ev(*week) if e['title'] == 'From the phone'); ask('cal_save', item=new['item'], fields={'title': 'Edited offline'}); check('without a connection it says so', until(lambda: any(a['state'] == 'offline' for a in ask('cal_calendars')['accounts'])))
    d.terminate(); d.wait(); d = start(); check('and keeps the change over a restart', 'Edited offline' in names(*week)); s.down = False; ask('cal_refresh'); check('which is sent later', until(lambda: 'Edited offline' in home.items['new.ics'][1]))
    s.down = True; ask('cal_save', item=new['item'], fields={'title': 'Mine'}); time.sleep(.2); home.put('new.ics', event('new', 'Theirs', '20270106T180000', '20270106T190000')); s.down = False; ask('cal_refresh'); check('changed on both sides: the other one stays and it is said', until(lambda: 'Theirs' in names(*week) and '“Mine” was not saved' in told()), (names(*week), told()))
    if not plain: s.calendars['home'].log += ['e7.ics']; ask('cal_refresh')
    # an invitation
    inv = event('inv', 'Board meeting', '20270112T100000', '20270112T110000', 'ORGANIZER;CN="Boss, The":mailto:boss@example.org', 'ATTENDEE;CN=Jo;PARTSTAT=NEEDS-ACTION;RSVP=TRUE:mailto:jo.alias@mail.test', 'ATTENDEE;PARTSTAT=ACCEPTED:mailto:boss@example.org')
    home.put('inv.ics', inv); ask('cal_refresh'); check('an invitation is announced', until(lambda: re.search(r'^c\d+\tinvite\tBoard meeting\tInvitation from Boss, The', told(), re.M)), told())
    i = next(e for e in ev(*week) if e['title'] == 'Board meeting'); check('and shown as open', i['status'] == 'NEEDS-ACTION'); key = re.search(r'^(c\d+)\tinvite', told(), re.M)[1]; open(work/'answers', 'a').write(f'{key}\taccept\n'); check('accepted from the notification', until(lambda: 'PARTSTAT=ACCEPTED:mailto:jo.alias@mail.test' in home.items['inv.ics'][1].replace('\r\n ', '')), home.items['inv.ics'][1])
    ask('cal_reply', item=i['item'], status='DECLINED'); check('declined ones leave the view', until(lambda: 'Board meeting' not in names(*week)))
    m = ask('cal_save', fields={'title': 'With guests', 'start': T(2027, 1, 14, 10), 'end': T(2027, 1, 14, 11), 'people': [{'address': 'anna@example.org', 'name': 'Anna "A" Berg'}]}); check('inviting', until(lambda: any('ORGANIZER' in v[1] and 'mailto:anna@example.org' in v[1].replace('\r\n ', '') and 'With guests' in v[1] for v in {**home.items, **workc.items}.values())))
    # alerts
    now = int(time.time()); ask('cal_save', fields={'title': 'Very soon', 'start': now + 63, 'end': now + 900, 'alarms': [1], 'place': 'Gate 4'}); check('an alert comes in time', until(lambda: re.search(r'^c\d+\tevent\tVery soon\tIn 1 minute · Today .* · Gate 4$', told(), re.M), 12), told()); print(f'     {time.time() - now - 3:.1f} s after its time')
    ask('cal_save', fields={'title': 'Slept through', 'start': now + 20, 'end': now + 900, 'alarms': [1]}); d.terminate(); d.wait(); time.sleep(.5); check('nothing is said twice', told().count('Very soon') == 1)
    d = start(); time.sleep(1.5); check('nor after a restart', told().count('Very soon') == 1, told())
    s.refuse = 403; x = ask('cal_save', fields={'title': 'Not wanted', 'start': T(2027, 1, 6, 8), 'end': T(2027, 1, 6, 9), 'calendar': C['Home']['id']}); check('one the server refuses is not lost', until(lambda: 'only on this computer' in told()) and 'Not wanted' in names(*week)); s.refuse = None; ask('cal_save', item=x['item'], fields={'title': 'Wanted now'}); check('and can be sent again', until(lambda: any('Wanted now' in v[1] for v in home.items.values())))
    # files
    f = work/'in.ics'; f.write_text(event('f1', 'Concert', '20270120T200000', '20270120T230000').replace('END:VCALENDAR\r\n', '') + event('f2', 'Match', '20270121').partition('PRODID:-//test//\r\n')[2]); check('a file is looked into', ask('cal_look_into', path=str(f))['count'] == 2)
    ask('cal_import', path=str(f)); check('and added, once', names(T(2027, 1, 20), T(2027, 1, 22)).count('Concert') == 1 and (ask('cal_import', path=str(f)), names(T(2027, 1, 20), T(2027, 1, 22)).count('Concert') == 1)[1]); ask('cal_export', calendar=C['Work']['id'], path=str(work/'out.ics')); check('written into a file', (work/'out.ics').read_text().count('BEGIN:VCALENDAR') == 1 and 'Standup' in (work/'out.ics').read_text())
    check('a page is no calendar', refused('cal_subscribe', url=s.url)); c = ask('cal_new_calendar', name='Garden', account=acc); check('a new calendar on the server', until(lambda: any(x.name == 'Garden' for x in s.calendars.values())))
    ask('cal_edit_calendar', calendar=C['Work']['id'], name='Office', colour='#ff2968'); check('renamed there too', until(lambda: s.calendars['work'].name == 'Office') and cals()['Office']['colour'] == '#ff2968'); ask('cal_show_calendar', calendar=C['Work']['id'], shown=False); check('one that is switched off is not shown', 'Standup' not in names(*week)); ask('cal_show_calendar', calendar=C['Work']['id'], shown=True)
    # odd ones
    home.put('bad.ics', 'BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:bad\r\nDTSTART:garbage\r\nEND:VEVENT\r\nEND:VCALENDAR'); home.put('sec.ics', event('sec', 'Every second', '20270104T000000', '20270104T000001', 'RRULE:FREQ=SECONDLY')); home.put('good.ics', event('good', 'After the bad one', '20270105T080000', '20270105T083000')); ask('cal_refresh'); check('a broken one does not hold up the others', until(lambda: 'After the bad one' in names(T(2027, 1, 5), T(2027, 1, 5, 9))))
    big = ev(T(2027, 1, 4), T(2027, 1, 5)); check('one that repeats without end does not flood', len(big) < 3000, len(big)); home.drop('sec.ics')
    everything = b''.join(f.read_bytes() for f in work.rglob('*') if f.is_file() and 'server' not in f.parts); check('the password is nowhere in the clear', PASSWORD.encode() not in everything)
    k = next(iter(s.calendars)); ask('remove_account', account=acc); check('taken off this computer, left on the server', until(lambda: 'Standup' not in names(*week) and ask('accounts', all=True) == []) and len(workc.items) >= 1)
finally: d.terminate(); d.wait(); print((work/'maild.log').read_text()[-1500:])
print('ALL PASS' if ok else 'SOME FAILED'); sys.exit(not ok)
