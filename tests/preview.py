"""Loopback-only phone UI fixture. Never opens USB or stores a submitted file."""
import hashlib
import json
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from inspect_bin import inspect

MAX_SIZE = 4 * 1024 * 1024
known = {
    '3cd40ef3f91369d3147c538cf6745f9308d82e14ad94c9bad9c8f129e0753e4d': 'Godox X3-S V1.25',
    'e9d254a597f5924482bfbbda071dbb6a620eb3c07bc6b18d283c4b0cc7b90650': 'FlashPilot X3-S 0.38',
}
cached = {}

class Web(BaseHTTPRequestHandler):
    def reply(self, body, kind='application/json', code=200):
        self.send_response(code)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(body)

    def status(self):
        state_file = ROOT / '.local' / 'fixture.txt'
        state = state_file.read_text(encoding='utf8').strip() if state_file.is_file() else 'waiting'
        if state == 'offline':
            return self.reply(b'', code=503)
        values = dict(version='0.1 DEMO',state=state,vid=0,pid=0,revision=0,product='',identity='',
                      connections=0,attempts=0,reports=0,psram=8388608,capacity=MAX_SIZE,size=0,
                      known='',sha256='',footer='',tag='')
        if state != 'waiting':
            values.update(vid=0x0483,pid=0x572b,revision=0x0200,product='USB HID',attempts=2,
                          connections=1,**{'in':129,'out':1})
        if state == 'identified':
            values.update(identity='X3S',reports=1)
        values.update(cached)
        self.reply(json.dumps(values).encode())

    def do_GET(self):
        if self.path == '/':
            return self.reply((ROOT/'web'/'index.html').read_bytes(), 'text/html; charset=utf-8')
        if self.path == '/api/status':
            return self.status()
        self.send_error(404)

    def do_POST(self):
        if self.headers.get('X-FlashBridge') != '1':
            return self.send_error(400)
        if self.path == '/api/clear':
            cached.clear()
            return self.status()
        if self.path != '/api/image':
            return self.send_error(404)
        n = int(self.headers.get('Content-Length','0'))
        if not 0 < n <= MAX_SIZE or self.headers.get('Content-Type') != 'application/octet-stream':
            return self.send_error(400)
        cached.clear()
        body = self.rfile.read(n)
        if len(body) != n:
            return self.send_error(408)
        digest = hashlib.sha256(body).hexdigest()
        cached.update(size=n, sha256=digest, known=known.get(digest,''))
        try:
            model = inspect(body)['model_hint']
            if model is not None:
                cached.update(footer='md5', tag=model[:96])
        except ValueError:
            cached.update(footer='invalid')
        return self.status()

    def log_message(self, format, *args):
        pass

if __name__ == '__main__':
    ThreadingHTTPServer(('127.0.0.1', 18731), Web).serve_forever()
