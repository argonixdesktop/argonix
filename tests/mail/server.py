#!/usr/bin/env python3
"""A mail provider in a directory, for tests: Dovecot for IMAP and a receiver for SMTP, both with TLS, all on this computer.
As a program: server.py DOVECOT_ROOT DIR [IMAP_PORT SMTP_PORT], runs until it is ended. Everyone's password is "secret pass"."""
import base64, email, os, pathlib, signal, socketserver, ssl, subprocess, sys, threading, time
PASSWORD = 'secretpass'
def port():
    import socket; s = socket.socket(); s.bind(('127.0.0.1', 0)); p = s.getsockname()[1]; s.close(); return p
class Provider:
    def __init__(self, root, where, imap=None, smtp=None, listen='127.0.0.1'):
        self.root, self.dir, self.imap, self.smtp, self.sent, self.refuse = pathlib.Path(root), pathlib.Path(where).resolve(), imap or port(), smtp or port(), [], None
        d = self.dir; d.mkdir(parents=True, exist_ok=True); self.ca = d/'ca.pem'
        run = lambda *a: subprocess.run(a, check=True, capture_output=True, cwd=d)
        if not self.ca.exists():
            run('openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '30', '-subj', '/CN=Test CA', '-keyout', 'ca.key', '-out', 'ca.pem', '-addext', 'basicConstraints=critical,CA:TRUE', '-addext', 'keyUsage=critical,keyCertSign')
            run('openssl', 'req', '-newkey', 'rsa:2048', '-nodes', '-subj', '/CN=localhost', '-keyout', 'key.pem', '-out', 'req.pem')
            (d/'ext').write_text('subjectAltName=DNS:localhost,DNS:mail.test,IP:127.0.0.1\nextendedKeyUsage=serverAuth\nauthorityKeyIdentifier=keyid\n')
            run('openssl', 'x509', '-req', '-in', 'req.pem', '-CA', 'ca.pem', '-CAkey', 'ca.key', '-CAcreateserial', '-days', '30', '-extfile', 'ext', '-out', 'cert.pem')
        me, gid, r = subprocess.check_output(['id', '-un'], text=True).strip(), os.getgid(), '/usr/lib/dovecot'
        grp = subprocess.check_output(['id', '-gn'], text=True).strip()
        (d/'conf').write_text(f'''dovecot_config_version = 2.4.0
dovecot_storage_version = 2.4.0
base_dir = {d}/run
state_dir = {d}/state
log_path = {d}/dovecot.log
libexec_dir = {r}
mail_plugin_dir = {r}
protocols = imap
listen = {listen}
default_login_user = {me}
default_internal_user = {me}
default_internal_group = {grp}
first_valid_uid = 0
mail_driver = maildir
mail_path = {d}/mail/%{{user}}
mail_home = {d}/home/%{{user}}
ssl_server_cert_file = {d}/cert.pem
ssl_server_key_file = {d}/key.pem
namespace inbox {{
  inbox = yes
  separator = /
  mailbox Sent {{
    special_use = \\Sent
    auto = subscribe
  }}
  mailbox Drafts {{
    special_use = \\Drafts
    auto = subscribe
  }}
  mailbox Trash {{
    special_use = \\Trash
    auto = subscribe
  }}
  mailbox Junk {{
    special_use = \\Junk
    auto = subscribe
  }}
  mailbox Archive {{
    special_use = \\Archive
    auto = subscribe
  }}
}}
passdb static {{
  password = {PASSWORD}
}}
userdb static {{
  fields {{
    uid = {os.getuid()}
    gid = {gid}
    home = {d}/home/%{{user}}
  }}
}}
service imap-login {{
  chroot =
  inet_listener imap {{
    port = 0
  }}
  inet_listener imaps {{
    port = {self.imap}
    ssl = yes
  }}
}}
service anvil {{
  chroot =
}}
service stats {{
  chroot =
}}
''')
    def start(self):
        # it looks for its parts in /usr, where this process alone sees it
        self.p = subprocess.Popen(['bwrap', '--dev-bind', '/', '/', '--overlay-src', '/usr', '--overlay-src', self.root/'usr', '--ro-overlay', '/usr', '--die-with-parent',
                                   '--', '/usr/bin/dovecot', '-F', '-c', self.dir/'conf'], stderr=open(self.dir/'stderr', 'w'), start_new_session=True)
        me = self
        class S(socketserver.StreamRequestHandler):
            def handle(self):
                say = lambda t: (self.wfile.write(t.encode() + b'\r\n'), self.wfile.flush()); say('220 test'); to = []
                while (l := self.rfile.readline().decode('latin-1').strip()):
                    u = l.upper()
                    if u.startswith('EHLO'): say('250-test'); say('250-8BITMIME'); say('250-SMTPUTF8'); say('250 AUTH PLAIN')
                    elif u.startswith('AUTH PLAIN'): ok = base64.b64decode(l.split()[2]).split(b'\0')[2].decode() == PASSWORD; say('235 ok' if ok else '535 no')
                    elif u.startswith('RCPT'): to.append(l[8:].strip('<> ').split('>')[0]); say('250 ok')
                    elif u.startswith('DATA'):
                        if me.refuse: say(me.refuse); continue
                        say('354 go'); d = b''
                        while (x := self.rfile.readline()) != b'.\r\n': d += x[1:] if x.startswith(b'..') else x
                        me.sent.append((list(to), d)); say('250 ok')
                        # what is for someone here arrives
                        for t in to:
                            if (me.dir/'mail'/t).is_dir(): me.deliver(t, d)
                    elif u.startswith('QUIT'): say('221 bye'); return
                    else: say('250 ok')
        c = ssl.create_default_context(ssl.Purpose.CLIENT_AUTH); c.load_cert_chain(self.dir/'cert.pem', self.dir/'key.pem')
        class T(socketserver.ThreadingTCPServer):
            allow_reuse_address = daemon_threads = True
            def get_request(self): s, a = self.socket.accept(); s.settimeout(30); return c.wrap_socket(s, server_side=True), a
            def handle_error(self, *a): pass
        self.t = T(('127.0.0.1', self.smtp), S); threading.Thread(target=self.t.serve_forever, daemon=True).start(); time.sleep(1)
        if self.p.poll() is not None: raise SystemExit('dovecot: ' + (self.dir/'stderr').read_text())
        return self
    n = 0
    def deliver(self, user, raw, box='', seen=False, when=None):
        base = self.dir/'mail'/user/('.' + box if box else '')
        for x in ('tmp', 'new', 'cur'): (base/x).mkdir(parents=True, exist_ok=True)
        Provider.n += 1; name = f'{int(when or time.time())}.{os.getpid()}_{Provider.n}.test'; (base/'tmp'/name).write_bytes(raw); os.utime(base/'tmp'/name, (when or time.time(),) * 2)  # the server says it arrived then
        (base/'tmp'/name).rename(base/('cur' if seen else 'new')/(name + (':2,S' if seen else '')))
    def files(self, user, box=''):
        base = self.dir/'mail'/user/('.' + box if box else ''); return [f for x in ('new', 'cur') if (base/x).is_dir() for f in (base/x).iterdir()]
    def texts(self, user, box=''):
        # Dovecot gives a file another name when it was seen, which can be between the two steps
        for _ in range(50):
            try: return [f.read_bytes() for f in self.files(user, box)]
            except FileNotFoundError: time.sleep(.02)
        raise TimeoutError('the files do not come to rest')
    def stop(self):
        self.p.send_signal(signal.SIGTERM); self.p.wait(10)
        # its helpers live a little longer, and one that is still connected goes on working
        for _ in range(500):
            try: os.killpg(self.p.pid, 0); time.sleep(.01)
            except ProcessLookupError: break
        else: os.killpg(self.p.pid, signal.SIGKILL)
        self.t.shutdown(); self.t.server_close()
if __name__ == '__main__':
    p = Provider(sys.argv[1], sys.argv[2], *map(int, sys.argv[3:5])).start(); print('imap', p.imap, 'smtp', p.smtp, 'ca', p.ca, flush=True)
    signal.signal(signal.SIGTERM, lambda *a: (p.stop(), sys.exit())); signal.pause()
