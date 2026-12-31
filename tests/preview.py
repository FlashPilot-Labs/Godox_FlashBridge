"""Loopback-only phone UI fixture. No USB, submitted files stay in memory."""
import hashlib
import json
import re
import sys
import secrets
import time
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from inspect_bin import inspect

MAX_SIZE = 4 * 1024 * 1024
cached = {}
presets = [bytes(135)] * 5
preset_rev = secrets.token_hex(4)
def worker_script():
    files = ROOT/'web'/'sync'
    return b''.join([(ROOT/'web'/'hash.js').read_bytes(), (files/'analysis.js').read_bytes(),
                     (files/'firmware.js').read_bytes(), b'\nconst PROFILES=',
                     (files/'devices.json').read_bytes(), b';\n', (files/'worker.js').read_bytes()])

slots = [None] * 10
library = dict(slotRev=secrets.token_hex(4))
POOL = 190 * 65536
wifi = dict(ssid="FlashBridge", wifiRev=secrets.token_hex(4))
lock = threading.RLock()


def check_layout(body):
    if len(body) < 1024 or body.startswith((b'PK\x03\x04',b'Rar!',b'7z\xbc\xaf\x27\x1c')):
        return False
    if body[0] == 0xe9 and 1 <= body[1] <= 16 and body[12:14] == b'\x09\0':
        return False
    if body[3] in (0x10, 0x20) and body[7] == 8 and (body[0] & 3 or not body[4] & 1):
        return False
    return body[:63] != body[1:64]


class Web(BaseHTTPRequestHandler):
    def reply(self, body, kind='application/json', code=200):
        self.send_response(code)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(body)

    def fixture_state(self):
        path = ROOT / '.local' / 'fixture.txt'
        return path.read_text(encoding='utf8').strip() if path.is_file() else 'waiting'

    def snapshot(self):
        state = self.fixture_state()
        if state == 'offline':
            return None
        values = dict(version='0.7 DEMO',state=state,vid=0,pid=0,revision=0,product='',identity='',
                      connections=0,attempts=0,reports=0,psram=8388608,capacity=MAX_SIZE,size=0,
                      filename='',sha256='',footer='',tag='',phase='idle',confirmed=0,total=0,
                      token='',active=False,error='',blocked='file')
        if state != 'waiting':
            values.update(vid=0x0483,pid=0x572b,revision=0x0200,product='USB HID',attempts=2,
                          connections=1,**{'in':129,'out':1})
        if state == 'legacy_st':
            state = 'no_reply'
            values.update(state=state, product='st', connections=4, out=2)
        elif state == 'no_reply':
            # X3-S on FlashBridge 0.2. USB enumeration alone supplies no model.
            values.update(product='Godox_IAP')
        if state == 'identified':
            values.update(identity='X3S',reports=1)
        values.update(wifi)
        values.update(library, pool=POOL, space=POOL-sum(
            (s['size']+65535)//65536*65536 for s in slots if s),
            slots=[{k:s[k] for k in ('filename','size','sha256')} if s else None for s in slots])
        values.update({k:v for k,v in cached.items() if k != "body"})
        started = values.pop('started', None)
        ok = values.pop('layout',False)
        label = values.pop('full_label','')
        if started is not None:
            age = time.monotonic() - started
            phase = 'handshake' if age < 1 else 'prepare' if age < 2 else 'writing' if age < 12 else 'done'
            ack = int(values['total'] * min(1,max(0,(age-2)/10)))
            values.update(active=age<12, phase=phase, confirmed=ack, blocked='busy' if age<12 else 'replug')
        elif values['size']:
            if values['footer']=='invalid':
                values.update(blocked='footer')
            elif state not in ['identified','no_reply']:
                values.update(blocked='device')
            elif state == 'identified' and not values['footer']:
                values.update(blocked='tag')
            elif state == 'identified' and values['identity'] not in label:
                values.update(blocked='model')
            else:
                values.update(blocked='' if ok else 'format')
        return values

    def status(self):
        with lock:
            values = self.snapshot()
        if values is None:
            return self.reply(b'', code=503)
        self.reply(json.dumps(values).encode())

    def do_GET(self):
        if self.path == '/':
            return self.reply((ROOT/'web'/'index.html').read_bytes(), 'text/html; charset=utf-8')
        if self.path == '/sync-worker.js':
            return self.reply(worker_script(), 'text/javascript; charset=utf-8')
        if self.path in ('/sync.js','/hash.js'):
            path = 'sync/ui.js' if self.path == '/sync.js' else 'hash.js'
            return self.reply((ROOT/'web'/path).read_bytes(), 'text/javascript; charset=utf-8')
        if self.path == '/api/status':
            return self.status()
        self.send_error(404)

    def do_POST(self):
        with lock:
            return self.dispatch()

    def dispatch(self):
        if self.headers.get('X-FlashBridge') != '1':
            return self.send_error(400)
        d = self.snapshot()
        if d is None or d['active']:
            return self.reply(b'busy', 'text/plain', 409)
        if self.path == '/api/presets':
            global preset_rev
            action = self.headers.get('X-Preset-Action','')
            n = int(self.headers.get('Content-Length',0))
            match = re.fullmatch(r'(save|delete)/([1-5])/'+preset_rev,action)
            if not match and action != 'list':
                return self.reply(b'stale','text/plain',409)
            if n != (135 if action.startswith('save/') else 0):
                return self.send_error(400)
            if match:
                index = int(match[2])-1
                record = self.rfile.read(n)
                if n:
                    k, count = int.from_bytes(record[:2],'little'), record[2]
                    ids = record[3:3+count]
                    name = record[103:].rstrip(b'\0')
                    try:
                        name.decode('utf8')
                    except UnicodeError:
                        return self.send_error(400)
                    if (not name or name.strip(b' ') != name or re.search(rb'[\0-\x1f\x7f]',name)
                            or not 1 <= count <= 100 or len(set(ids)) != count or max(ids) >= 100
                            or any(record[3+count:103]) or k < 8190 or k == 50024
                            or len({k//i for i in range(1,101)}) != 100):
                        return self.send_error(400)
                elif not any(presets[index]):
                    return self.send_error(500)
                presets[index] = record or bytes(135)
                preset_rev = secrets.token_hex(4)
            return self.reply(preset_rev.encode()+b''.join(presets),'application/octet-stream')
        if self.path == '/api/slots':
            if int(self.headers.get('Content-Length',0)):
                return self.send_error(400)
            request = self.headers.get('X-Slot-Action')
            for i, item in enumerate(slots):
                key = f"{i+1}/{d['slotRev']}"
                token = d['token'] or '-'
                if request == f"save/{key}/{token}" and d['size']:
                    if d['footer']=='invalid':
                        return self.reply(b'footer', 'text/plain', 422)
                    if d['size'] > d['space']:
                        return self.reply(b'full', 'text/plain', 409)
                    slots[i] = {k:v for k,v in cached.items() if k not in ('started','token')}
                elif request == f"read/{key}" and item:
                    return self.reply(item['body'], 'application/octet-stream')
                elif request == f"load/{key}/{token}" and item:
                    cached.clear()
                    cached.update(item, token=secrets.token_hex(8))
                    return self.status()
                elif request == f"delete/{key}" and item:
                    slots[i] = None
                else:
                    continue
                library.update(slotRev=secrets.token_hex(4))
                return self.status()
            return self.reply(b'stale', 'text/plain', 409)
        if self.path in ('/api/wifi','/api/wifi/reset'):
            if self.headers.get('X-WiFi-Rev') != wifi['wifiRev']:
                return self.reply(b'stale', 'text/plain', 409)
            n = int(self.headers.get('Content-Length', '0'))
            if self.path == '/api/wifi/reset':
                if n:
                    return self.send_error(400)
                wifi.update(ssid='FlashBridge',wifiRev=secrets.token_hex(4))
                return self.reply(b'ok', 'text/plain')
            if not 2 <= n <= 96:
                return self.send_error(400)
            body = self.rfile.read(n)
            name, delimiter, password = body.partition(b'\n')
            if (len(body) != n or not delimiter or not 1 <= len(name) <= 32 or
                    name.strip(b' ') != name or re.search(rb'[\x00-\x1f\x7f]',name) or
                    (password and not re.fullmatch(rb'[\x20-\x7e]{8,63}',password))):
                return self.send_error(400)
            try:
                ssid = name.decode('utf8')
            except UnicodeError:
                return self.send_error(400)
            # Demo settings stay in memory. Never persist or echo a password.
            wifi.update(ssid=ssid,wifiRev=secrets.token_hex(4))
            return self.reply(b'ok', 'text/plain')
        if self.path == '/api/start':
            target='tagged' if d['identity'] else 'manual-g3'
            expected=f"{d['connections']}/{d['token']}/{d['sha256']}/{target}"
            if d['blocked'] or self.headers.get('X-Confirm') != expected:
                return self.reply(b'stale', 'text/plain', 409)
            cached.update(started=time.monotonic())
            return self.status()
        if self.path == '/api/clear':
            cached.clear()
            return self.status()
        if self.path != '/api/image':
            return self.send_error(404)
        n = int(self.headers.get('Content-Length','0'))
        if not 0 < n <= MAX_SIZE or self.headers.get('Content-Type') != 'application/octet-stream':
            return self.send_error(400)
        expected = self.headers.get('X-File-SHA256','')
        if not re.fullmatch(r'[0-9a-f]{64}', expected):
            return self.reply('缺少文件校验信息，请刷新网页后重试'.encode(), 'text/plain; charset=utf-8', 400)
        cached.clear()
        body = self.rfile.read(n)
        if len(body) != n:
            return self.send_error(408)
        digest = hashlib.sha256(body).hexdigest()
        if digest != expected:
            return self.reply('上传内容与手机文件不一致，已丢弃，请重新上传'.encode(), 'text/plain; charset=utf-8', 422)
        name = self.headers.get('X-File-Name', '')
        cached.update(size=n, body=body, sha256=digest, filename=name if len(name) <= 180 else '')
        try:
            report = inspect(body)
            cached.update(total=report['blocks'],layout=check_layout(body[:report['body_bytes']]),
                          token=secrets.token_hex(8))
            model = report['model_hint']
            if model is not None:
                cached.update(footer='md5', tag=model[:96], full_label=model)
        except ValueError:
            cached.update(footer='invalid')
        return self.status()

    def log_message(self, format, *args):
        pass

if __name__ == '__main__':
    ThreadingHTTPServer(('127.0.0.1', 18731), Web).serve_forever()
