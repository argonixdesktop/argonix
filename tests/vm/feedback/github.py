import http.server, json
class G(http.server.BaseHTTPRequestHandler):
    n = 40
    def do_POST(self):
        b = json.loads(self.rfile.read(int(self.headers['Content-Length']))); ok = self.headers['Authorization'] == 'Bearer test_token'; G.n += ok
        open('/tmp/issues', 'a').write(self.path + ' ' + json.dumps(b) + '\n'); a = json.dumps({'number': G.n, 'id': G.n} if ok else {'message': 'Bad credentials'}).encode()
        self.send_response(201 if ok else 401); self.send_header('Content-Length', str(len(a))); self.end_headers(); self.wfile.write(a)
http.server.HTTPServer(('127.0.0.1', 8099), G).serve_forever()
