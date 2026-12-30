# an imitated scanner that speaks eSCL: a glass, and a feeder with the number of pages in /tmp/feeder. Port 8099
import http.server, os, re
CAPS = '''<?xml version="1.0"?><scan:ScannerCapabilities xmlns:pwg="http://www.pwg.org/schemas/2010/12/sm" xmlns:scan="http://schemas.hp.com/imaging/escl/2011/05/03"><pwg:Version>2.6</pwg:Version><pwg:MakeAndModel>Example Scanner</pwg:MakeAndModel>%s</scan:ScannerCapabilities>'''
IN = '''<scan:MinWidth>1</scan:MinWidth><scan:MaxWidth>2550</scan:MaxWidth><scan:MinHeight>1</scan:MinHeight><scan:MaxHeight>3508</scan:MaxHeight><scan:MaxScanRegions>1</scan:MaxScanRegions><scan:SettingProfiles><scan:SettingProfile><scan:ColorModes><scan:ColorMode>Grayscale8</scan:ColorMode><scan:ColorMode>RGB24</scan:ColorMode></scan:ColorModes><scan:DocumentFormats><pwg:DocumentFormat>image/jpeg</pwg:DocumentFormat></scan:DocumentFormats><scan:SupportedResolutions><scan:DiscreteResolutions>%s</scan:DiscreteResolutions></scan:SupportedResolutions></scan:SettingProfile></scan:SettingProfiles>''' % ''.join(f'<scan:DiscreteResolution><scan:XResolution>{r}</scan:XResolution><scan:YResolution>{r}</scan:YResolution></scan:DiscreteResolution>' for r in (100, 200, 300))
CAPS %= f'<scan:Platen><scan:PlatenInputCaps>{IN}</scan:PlatenInputCaps></scan:Platen><scan:Adf><scan:AdfSimplexInputCaps>{IN}</scan:AdfSimplexInputCaps></scan:Adf>'
left = 0; asked = ''
def feeder(n=None):
    if n is not None: open('/tmp/feeder', 'w').write(str(n))
    return int(open('/tmp/feeder').read() or 0) if os.path.exists('/tmp/feeder') else 0
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def give(self, code, body=b'', kind='text/xml', **more):
        self.send_response(code); self.send_header('Content-Type', kind); self.send_header('Content-Length', str(len(body)))
        for k, v in more.items(): self.send_header(k, v)
        self.end_headers(); self.wfile.write(body)
    def do_GET(self):
        global left
        if self.path.endswith('ScannerCapabilities'): return self.give(200, CAPS.encode())
        if self.path.endswith('ScannerStatus'):
            state = 'ScannerAdfLoaded' if feeder() else 'ScannerAdfEmpty'
            return self.give(200, f'<?xml version="1.0"?><scan:ScannerStatus xmlns:pwg="http://www.pwg.org/schemas/2010/12/sm" xmlns:scan="http://schemas.hp.com/imaging/escl/2011/05/03"><pwg:Version>2.6</pwg:Version><pwg:State>Idle</pwg:State><scan:AdfState>{state}</scan:AdfState></scan:ScannerStatus>'.encode())
        if self.path.endswith('NextDocument') and left > 0:
            left -= 1
            if 'Feeder' in asked: feeder(feeder() - 1)
            return self.give(200, open('/tmp/page.jpg', 'rb').read(), 'image/jpeg')
        self.give(404)
    def do_POST(self):
        global left, asked
        asked = self.rfile.read(int(self.headers.get('Content-Length', 0))).decode(); open('/tmp/asked', 'w').write(asked)
        left = feeder() if 'Feeder' in asked else 1
        self.give(201, Location='/eSCL/ScanJobs/1') if left else self.give(409)
    def do_DELETE(self): self.give(200)
http.server.ThreadingHTTPServer(('127.0.0.1', 8099), H).serve_forever()
