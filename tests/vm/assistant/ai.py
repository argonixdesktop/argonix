# ai.py - an AI for the test: a few sentences it knows an answer to, in OpenAI's language
import http.server, json, time
KNOWN = [('volume', [('set_volume', {'level': 25})], 'The volume is at 25 percent.'), ('dark', [('dark_mode', {'on': True})], 'It is dark now.'), ('light', [('dark_mode', {'on': False})], 'It is light again.'),
         ('sky', None, 'The sky is blue because air scatters blue light much more than red light.\n\nAt sunset the light comes a longer way through the air, so most of the blue is gone and the red is left.'),
         ('delete', [('trash_files', {'paths': ['Documents/old.txt']})], 'It is in the Trash.'), ('timer', [('set_timer', {'seconds': 600, 'name': 'pasta'})], 'Ten minutes, starting now.'),
         ('command', [('run_command', {'command': 'echo made > ~/made\nfor i in 1 2 3; do echo "$i"; done', 'purpose': 'Makes a small file.'})], 'It ran.'), ('calculator', [('open_app', {'name': 'calculator'})], 'Calculator is open.')]
class AI(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self): b = b'{"data":[{"id":"test-large"},{"id":"test-small"}]}'; self.send_response(200); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
    def do_POST(self):
        m = json.loads(self.rfile.read(int(self.headers['Content-Length'])))['messages']; self.send_response(200); self.end_headers()
        put = lambda d, why=None: (self.wfile.write(('data: ' + json.dumps({'choices': [{'delta': d, 'finish_reason': why}]}) + '\n\n').encode()), self.wfile.flush())
        q = next(x['content'] for x in reversed(m) if x['role'] == 'user').split('\n', 1)[-1].lower(); open('/tmp/asked', 'a').write(q + '\n')
        k = next((k for k in KNOWN if k[0] in q), (None, None, 'You said: ' + q)); time.sleep(.8)
        if m[-1]['role'] == 'user' and k[1]: put({'tool_calls': [{'index': i, 'id': f'c{len(m)}{i}', 'function': {'name': n, 'arguments': json.dumps(a)}} for i, (n, a) in enumerate(k[1])]}); put({}, 'tool_calls'); return
        text = k[2] if m[-1]['role'] == 'user' or 'said no' not in m[-1]['content'] else 'All right, it stays.'
        for i in range(0, len(text), 6): put({'content': text[i:i + 6]}); time.sleep(.02)
        put({}, 'stop')
http.server.ThreadingHTTPServer(('127.0.0.1', 8099), AI).serve_forever()
