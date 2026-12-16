"""End-to-end HTTP fixture checks with no physical USB device."""
import hashlib
import json
import threading
import unittest
from urllib.request import urlopen, Request
from urllib.error import HTTPError
from urllib.parse import quote
from preview import ThreadingHTTPServer, Web, MAX_SIZE

class TestUpload(unittest.TestCase):
    def setUp(self):
        box = ThreadingHTTPServer(('127.0.0.1',0),Web)
        threading.Thread(target=box.serve_forever,daemon=True).start()
        self.addCleanup(box.server_close)
        self.addCleanup(box.shutdown)
        self.url = 'http://127.0.0.1:%s/api/' % box.server_port
        self.send('clear',b'')

    def send(self,action,data=None,sha=None,name='新固件 1.50.bin'):
        headers={'Content-Type':'application/octet-stream', 'X-FlashBridge':'1',
                 'X-File-Name':quote(name)}
        if sha is not None:
            headers['X-File-SHA256']=sha
        with urlopen(Request(self.url+action,data=data,headers=headers),timeout=5) as res:
            return json.load(res)

    def test_arbitrary_images(self):
        for body in [b'x',b'x'*1024, b'y'*1024,b'z'*MAX_SIZE]:
            digest=hashlib.sha256(body).hexdigest()
            response=self.send('image',body,digest)
            self.assertEqual(response['size'],len(body))
            self.assertEqual(response['sha256'],digest)
            self.assertEqual(response['filename'],quote('新固件 1.50.bin'))
            self.assertEqual(self.send('status')['sha256'],digest)
        self.assertEqual(self.send('clear',b'')['size'],0)

    def test_mismatch(self):
        digest=hashlib.sha256(b'new.bin').hexdigest()
        self.send('image',b'new.bin',digest)
        for received,code in [(None,400),('bad',400),(digest,422)]:
            with self.assertRaises(HTTPError) as exc:
                self.send('image',b'New.bin',received)
            self.assertEqual(exc.exception.code,code)
        self.assertEqual(self.send('status')['size'],0)

    def test_footer(self):
        body=b'abc'+hashlib.md5(b'abc').digest()+b'X3S'+bytes.fromhex('03 00 aa 55 66 99 77 88 22 33')
        for data,result in [(body,'md5'),(b'!'+body[1:],'invalid')]:
            d=self.send('image',data,hashlib.sha256(data).hexdigest())
            self.assertEqual(d['footer'],result)

if __name__=='__main__':
    unittest.main()
