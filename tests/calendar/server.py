#!/usr/bin/env python3
"""A CalDAV server in memory, for tests, with TLS and Basic login: server.py DIR [PORT]. Everyone's password is PASSWORD.
plain: it knows no sync-collection, only getctag. lonely: it does not list calendars, as an old one."""
import base64, http.server, os, pathlib, re, signal, ssl, subprocess, sys, threading, time, urllib.parse, uuid
import xml.etree.ElementTree as ET
PASSWORD = 'secretpass'; D, C, S, A = '{DAV:}', '{urn:ietf:params:xml:ns:caldav}', '{http://calendarserver.org/ns/}', '{http://apple.com/ns/ical/}'
class Calendar:
    def __init__(self, name, colour, parts=('VEVENT',), readonly=False): self.name, self.colour, self.parts, self.readonly, self.items, self.log, self.n = name, colour, parts, readonly, {}, [], 0
    def put(self, name, data): self.n += 1; self.items[name] = (f'"{uuid.uuid4().hex[:8]}"', data); self.log.append(name); return self.items[name][0]
    def drop(self, name): self.n += 1; self.items.pop(name); self.log.append(name)
class Server:
    def __init__(self, where, port=0, me='jo@mail.test', plain=False, lonely=False, ca=None):
        d = self.dir = pathlib.Path(where).resolve(); d.mkdir(parents=True, exist_ok=True); self.me, self.plain, self.lonely, self.down, self.seen, self.refuse = me, plain, lonely, False, [], None
        self.calendars = {'home': Calendar('Home', '#1badf8ff'), 'work': Calendar('Work', '#ff9500ff'), 'tasks': Calendar('Tasks', '#cccccc', ('VTODO',)), 'team': Calendar('Team', '#63da38ff', readonly=True)}
        run = lambda *a: subprocess.run(a, check=True, capture_output=True, cwd=d); self.ca = pathlib.Path(ca) if ca else d/'ca.pem'
        if not ca and not self.ca.exists(): run('openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '30', '-subj', '/CN=Test CA', '-keyout', 'ca.key', '-out', 'ca.pem', '-addext', 'basicConstraints=critical,CA:TRUE', '-addext', 'keyUsage=critical,keyCertSign')
        key = self.ca.with_name('ca.key')
        if not (d/'cal.pem').exists():
            run('openssl', 'req', '-newkey', 'rsa:2048', '-nodes', '-subj', '/CN=localhost', '-keyout', 'calkey.pem', '-out', 'calreq.pem')
            (d/'calext').write_text('subjectAltName=DNS:localhost,DNS:mail.test,IP:127.0.0.1\nextendedKeyUsage=serverAuth\nauthorityKeyIdentifier=keyid\n')
            run('openssl', 'x509', '-req', '-in', 'calreq.pem', '-CA', self.ca, '-CAkey', key, '-CAcreateserial', '-days', '30', '-extfile', 'calext', '-out', 'cal.pem')
        me_ = self
        class H(http.server.BaseHTTPRequestHandler):
            protocol_version = 'HTTP/1.1'
            def log_message(self, *a): pass
            def say(self, status, body='', **h):
                b = body.encode(); self.send_response(status)
                for k, v in h.items(): self.send_header(k.replace('_', '-'), v)
                self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
            def handle_any(self):
                body = self.rfile.read(int(self.headers.get('Content-Length') or 0)).decode(); path = urllib.parse.unquote(self.path); m = self.command; me_.seen.append((m, path))
                if me_.down: self.close_connection = True; return self.say(503)
                if path == '/.well-known/caldav' : return self.say(301, Location='/dav/')
                a = self.headers.get('Authorization', '').removeprefix('Basic ')
                if base64.b64decode(a).decode() != f'{me_.me}:{PASSWORD}': return self.say(401, WWW_Authenticate='Basic realm="test"')
                p = [x for x in path.split('/') if x]; ms = lambda rs, more='': self.say(207, f'<?xml version="1.0"?><multistatus xmlns="DAV:" xmlns:C="urn:ietf:params:xml:ns:caldav" xmlns:S="http://calendarserver.org/ns/" xmlns:A="http://apple.com/ns/ical/">{"".join(rs)}{more}</multistatus>', Content_Type='application/xml')
                esc = lambda t: t.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;'); ok = lambda h, x: f'<response><href>{urllib.parse.quote(h)}</href><propstat><prop>{x}</prop><status>HTTP/1.1 200 OK</status></propstat></response>'
                cal = me_.calendars.get(p[2]) if len(p) > 2 and p[:2] == ['dav', 'cal'] else None; name = p[3] if len(p) > 3 else None
                about = lambda k, c: ok(f'/dav/cal/{k}/', f'<resourcetype><collection/><C:calendar/></resourcetype><displayname>{esc(c.name)}</displayname><A:calendar-color>{c.colour}</A:calendar-color><S:getctag>c{c.n}</S:getctag>' + ('' if me_.plain else f'<sync-token>t{len(c.log)}</sync-token>')
                                        + '<C:supported-calendar-component-set>' + ''.join(f'<C:comp name="{x}"/>' for x in c.parts) + '</C:supported-calendar-component-set><current-user-privilege-set><privilege><read/></privilege>' + ('' if c.readonly else '<privilege><write/></privilege>') + '</current-user-privilege-set>')
                if m == 'PROPFIND':
                    if p == ['dav']: return ms([ok('/dav/', '<current-user-principal><href>/dav/me/</href></current-user-principal>')])
                    if p == ['dav', 'me']: return ms([ok('/dav/me/', f'<C:calendar-home-set><href>/dav/cal/</href></C:calendar-home-set><C:calendar-user-address-set><href>mailto:{me_.me}</href><href>mailto:jo.alias@mail.test</href><href>/dav/me/</href></C:calendar-user-address-set>')])
                    if p == ['dav', 'cal']: return ms([ok('/dav/cal/', '<resourcetype><collection/></resourcetype>')] + [about(k, c) for k, c in me_.calendars.items()])
                    if cal and not name: return ms([about(p[2], cal)] + ([ok(f'/dav/cal/{p[2]}/{n}', f'<getetag>{esc(e)}</getetag><resourcetype/>') for n, (e, _) in cal.items.items()] if self.headers.get('Depth') == '1' else []))
                if not cal and m != 'MKCALENDAR': return self.say(404)
                if m == 'MKCALENDAR': me_.calendars[p[2]] = Calendar(re.search(r'displayname>([^<]*)', body)[1], '#112233ff'); return self.say(201)
                if m == 'PROPPATCH': n = re.search(r'displayname>([^<]*)', body); cal.name = n[1] if n else cal.name; return ms([ok(path, '<displayname/>')])
                if m == 'REPORT':
                    t = ET.fromstring(body); data = lambda n: f'<getetag>{esc(cal.items[n][0])}</getetag><C:calendar-data>{esc(cal.items[n][1])}</C:calendar-data>'
                    if t.tag == C + 'calendar-multiget':
                        want = [urllib.parse.unquote(h.text).split('/')[-1] for h in t.iter(D + 'href')]; return ms([ok(f'/dav/cal/{p[2]}/{n}', data(n)) if n in cal.items else f'<response><href>/dav/cal/{p[2]}/{urllib.parse.quote(n)}</href><status>HTTP/1.1 404 Not Found</status></response>' for n in want])
                    if t.tag == D + 'sync-collection' and not me_.plain:
                        since = t.findtext(D + 'sync-token') or 't0'
                        if since == 'told': return self.say(403)
                        return ms([ok(f'/dav/cal/{p[2]}/{n}', f'<getetag>{esc(cal.items[n][0])}</getetag>') if n in cal.items else f'<response><href>/dav/cal/{p[2]}/{urllib.parse.quote(n)}</href><status>HTTP/1.1 404 Not Found</status></response>' for n in dict.fromkeys(cal.log[int(since[1:]):])], f'<sync-token>t{len(cal.log)}</sync-token>')
                    return self.say(501)
                old = cal.items.get(name); match, none = self.headers.get('If-Match'), self.headers.get('If-None-Match')
                if m == 'GET': return self.say(200, old[1], ETag=old[0]) if old else self.say(404)
                if cal.readonly or me_.refuse: return self.say(me_.refuse or 403)
                if (match and (not old or old[0] != match)) or (none == '*' and old): return self.say(412)
                if m == 'PUT':
                    if 'BEGIN:VCALENDAR' not in body: return self.say(400)
                    if len(set(re.findall(r'^UID:(.*)$', body, re.M))) != 1 or any(len(l.encode()) > 75 for l in body.split('\r\n')): return self.say(409)
                    return self.say(204 if old else 201, ETag=cal.put(name, body))
                if m == 'DELETE': return (cal.drop(name), self.say(204))[1] if old else self.say(404)
                self.say(405)
            do_PROPFIND = do_REPORT = do_GET = do_PUT = do_DELETE = do_MKCALENDAR = do_PROPPATCH = handle_any
        self.h = http.server.ThreadingHTTPServer(('127.0.0.1', port), H); self.h.daemon_threads = True; self.h.handle_error = lambda *a: None; self.port = self.h.server_address[1]
        c = ssl.create_default_context(ssl.Purpose.CLIENT_AUTH); c.load_cert_chain(d/'cal.pem', d/'calkey.pem'); self.h.socket = c.wrap_socket(self.h.socket, server_side=True, do_handshake_on_connect=False); threading.Thread(target=self.h.serve_forever, daemon=True).start()
    url = property(lambda self: f'https://localhost:{self.port}/')
def event(uid, title, start, end=None, *more, tz='America/Chicago'):
    """start and end as 20270105T090000 or 20270105"""
    p = lambda n, v: f'{n};VALUE=DATE:{v}' if len(v) == 8 else f'{n}:{v}' if v.endswith('Z') else f'{n};TZID={tz}:{v}'
    return '\r\n'.join(['BEGIN:VCALENDAR', 'VERSION:2.0', 'PRODID:-//test//', 'BEGIN:VEVENT', f'UID:{uid}', 'DTSTAMP:20260101T000000Z', p('DTSTART', start), *([p('DTEND', end)] if end else []), f'SUMMARY:{title}', *more, 'END:VEVENT', 'END:VCALENDAR', ''])
if __name__ == '__main__':
    s = Server(sys.argv[1], *map(int, sys.argv[2:3])); print('port', s.port, 'ca', s.ca, flush=True); signal.pause()
