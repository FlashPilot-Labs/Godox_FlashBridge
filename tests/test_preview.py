"""End-to-end HTTP fixture checks with no physical USB device."""
import hashlib
import json
import threading
import unittest
from unittest.mock import patch
from urllib.request import urlopen, Request
from urllib.error import HTTPError
from urllib.parse import quote
from preview import ThreadingHTTPServer, Web, MAX_SIZE, cached, wifi, slots, POOL

class TestUpload(unittest.TestCase):
    def setUp(self):
        cached.clear()
        slots[:] = [None]*10
        wifi.update(ssid='FlashBridge',wifiRev='12345678')
        box = ThreadingHTTPServer(('127.0.0.1',0),Web)
        threading.Thread(target=box.serve_forever,daemon=True).start()
        self.addCleanup(box.server_close)
        self.addCleanup(box.shutdown)
        self.url = 'http://127.0.0.1:%s/api/' % box.server_port
        self.send('clear',b'')

    def send(self,action,data=None,sha=None,name='新固件 1.50.bin',confirm=None,slot=None):
        headers={'Content-Type':'application/octet-stream', 'X-FlashBridge':'1',
                 'X-File-Name':quote(name)}
        if slot is not None:
            headers['X-Slot-Action']=slot
        if confirm is not None:
            headers['X-Confirm']=confirm
        if sha is not None:
            headers['X-File-SHA256']=sha
        with urlopen(Request(self.url+action,data=data,headers=headers),timeout=5) as res:
            return json.load(res)

    def test_iap_without_model(self):
        body = b'x' * 1024
        with patch.object(Web, 'fixture_state', return_value='no_reply'):
            d = self.send('status')
            self.assertEqual((d['vid'], d['pid'], d['revision']), (0x0483, 0x572b, 0x0200))
            self.assertEqual((d['in'], d['out']), (0x81, 0x01))
            self.assertEqual((d['product'], d['attempts'], d['reports']), ('Godox_IAP', 2, 0))
            self.assertEqual(d['identity'], '')
            upload = self.send('image', body, hashlib.sha256(body).hexdigest(), 'X3-S.bin')
            self.assertEqual(upload['identity'], '')
            self.assertEqual(upload['state'], 'no_reply')
        with patch.object(Web, 'fixture_state', return_value='waiting'):
            d = self.send('status')
            self.assertFalse(d['product'] or d['identity'] or d['vid'] or d['pid'])
            self.assertEqual(d['size'], len(body))

    @patch.object(Web, 'fixture_state', return_value='no_reply')
    def test_confirmation(self,_):
        body = bytes.fromhex('c0770420 f94a0008 654b0008 fd4b0008') + bytes(2048)
        digest = hashlib.sha256(body).hexdigest()
        def upload_key():
            d=self.send('image',body,digest)
            self.assertEqual((d['total'], d['blocked'], d['phase']), (3,'','idle'))
            return '1/'+d['token']+'/'+digest+'/manual-g3'
        old=upload_key()
        new=upload_key()
        for key in [None,old,'2'+new[1:],new.replace('manual-g3','tagged')]:
            with self.assertRaises(HTTPError) as ex:
                self.send('start',b'',confirm=key)
            self.assertEqual(ex.exception.code,409)
        self.assertTrue(self.send('start',b'',confirm=new)['active'])
        with self.assertRaises(HTTPError) as ex:
            self.wifi(b'NewName\n',wifi['wifiRev'])
        self.assertEqual(ex.exception.code,409)
        with self.assertRaises(HTTPError) as ex:
            self.wifi(b'',wifi['wifiRev'],reset=True)
        self.assertEqual(ex.exception.code,409)
        for action in ['start','clear','image','slots','presets']:
            with self.assertRaises(HTTPError) as ex:
                self.send(action,b'',confirm=new)
            self.assertEqual(ex.exception.code,409)
        cached['started']-=7
        self.assertEqual(self.send('status')['phase'],'writing')
        cached['started']-=7
        self.assertEqual(self.send('status')['confirmed'],3)
        self.assertEqual(self.send('status')['blocked'],'replug')

    @patch.object(Web, 'fixture_state', return_value='legacy_st')
    def test_generic_g3_manual(self,_):
        body=bytes.fromhex('48150020 d5300008 85e40008 39c00008') + bytes(79300-16)
        digest=hashlib.sha256(body).hexdigest()
        d=self.send('image',body,digest,'V860III_S_V1.1_sync33225.bin')
        self.assertEqual((d['product'],d['in'],d['out'],d['attempts'],d['reports']),('st',129,2,2,0))
        self.assertEqual((d['total'],d['blocked'],d['active']),(78,'',False))
        key=f"4/{d['token']}/{digest}/"
        for old in ('manual-x3s','tagged'):
            with self.assertRaises(HTTPError) as ex:
                self.send('start',b'',confirm=key+old)
            self.assertEqual(ex.exception.code,409)
        with patch.object(Web,'fixture_state',return_value='invalid_reply'):
            self.assertTrue(self.send('status')['blocked'])
        self.assertTrue(self.send('start',b'',confirm=key+'manual-g3')['active'])

    def test_model_switch(self):
        body=bytes.fromhex('48150020 d5300008 85e40008 39c00008') + bytes(1008)
        def upload(label):
            raw=body
            if label:
                raw+=hashlib.md5(body).digest()+label+len(label).to_bytes(2,'little')+bytes.fromhex('aa55669977882233')
            return self.send('image',raw,hashlib.sha256(raw).hexdigest())
        with patch.object(Web,'fixture_state',return_value='identified'):
            self.assertEqual(upload(b'')['blocked'],'tag')
            self.assertEqual(upload(b'OTHER')['blocked'],'model')
            self.assertEqual(upload(b'X'*110+b'X3S')['blocked'],'')
            self.assertEqual(upload(b'OTHER')['blocked'],'model')
        with patch.object(Web,'fixture_state',return_value='legacy_st'):
            self.assertEqual(self.send('status')['blocked'],'')

    def wifi(self,body,rev,reset=False):
        headers={'X-FlashBridge':'1','X-WiFi-Rev':rev}
        with urlopen(Request(self.url+('wifi/reset' if reset else 'wifi'),data=body,headers=headers),timeout=5) as r:
            return r.read()

    def test_hotspot(self):
        image=b'test file'
        d=self.send('image',image,hashlib.sha256(image).hexdigest())
        rev=d['wifiRev']
        for wrong in [b' \n', b'a'*33+b'\n', b'x\nshort', b'x\n'+b'a'*64,
                      b'a\x00b\n', b'\xc0\x80\n', b'a\n12345678\n', b' x\n']:
            with self.assertRaises(HTTPError) as ex:
                self.wifi(wrong,rev)
            self.assertEqual(ex.exception.code,400)
        self.assertEqual(self.wifi('测试 "A"\\\n'.encode(),rev),b'ok')
        updated=self.send('status')
        self.assertEqual(updated['ssid'],'测试 "A"\\')
        self.assertNotEqual(rev,updated['wifiRev'])
        self.assertEqual(updated['sha256'],d['sha256'])
        with self.assertRaises(HTTPError) as ex:
            self.wifi(b'old\n',rev)
        self.assertEqual(ex.exception.code,409)
        change=(updated['ssid']+'\nexample-test-123').encode()
        self.assertEqual(self.wifi(change,updated['wifiRev']),b'ok')
        current=self.send('status')
        self.assertEqual(current['ssid'],updated['ssid'])
        self.assertNotIn('example-test-123',json.dumps(current))
        self.assertNotIn('password',current)

    @patch.object(Web, 'fixture_state', return_value='no_reply')
    def test_persistent_selection(self,_):
        body = bytes.fromhex('c0770420 f94a0008 654b0008 fd4b0008') + bytes(1012252)
        digest = hashlib.sha256(body).hexdigest()
        d=self.send('image',body,digest)
        save=f"save/10/{d['slotRev']}/{d['token']}"
        result=self.send('slots', b'',slot=save)
        self.assertEqual(result['space'],POOL-1048576)
        self.assertEqual(result['slots'][9]['sha256'],digest)
        for wrong in [save, 'save/1/'+result['slotRev']+'/wrong','delete/10/'+d['slotRev']]:
            with self.assertRaises(HTTPError) as ex:
                self.send('slots',b'',slot=wrong)
            self.assertEqual(ex.exception.code,409)
        self.wifi(b'Studio\nexample-test-123',d['wifiRev'])
        rev=self.send('status')['wifiRev']
        with self.assertRaises(HTTPError) as ex:
            self.wifi(b'',d['wifiRev'],reset=True)
        self.assertEqual(ex.exception.code,409)
        self.wifi(b'',rev,reset=True)
        restored=self.send('status')
        self.assertEqual(restored['ssid'],'FlashBridge')
        self.assertEqual(restored['sha256'],digest)
        cached.clear()  # simulate a reboot, lose all volatile state
        unloaded=self.send('status')
        self.assertFalse(unloaded['size'])
        self.assertEqual(unloaded['slots'][9]['sha256'],digest)
        loaded=self.send('slots',b'',slot='load/10/'+unloaded['slotRev']+'/-')
        self.assertNotEqual(loaded['token'],d['token'])
        self.assertEqual((loaded['sha256'],loaded['blocked'],loaded['active']),(digest,'',False))
        with self.assertRaises(HTTPError) as ex:
            self.send('start',b'',confirm='1/'+d['token']+'/'+digest+'/manual-g3')
        self.assertEqual(ex.exception.code,409)
        deleted=self.send('slots',b'',slot='delete/10/'+loaded['slotRev'])
        self.assertEqual(deleted['space'],POOL)
        self.assertFalse(any(deleted['slots']))
        self.assertEqual(deleted['sha256'],digest)

    def test_slot_capacity(self):
        b=bytes(MAX_SIZE)
        d=self.send('image',b,hashlib.sha256(b).hexdigest())
        for i in (1,2):
            d=self.send('slots',b'',slot=f"save/{i}/{d['slotRev']}/{d['token']}")
        for i in (1,3):
            with self.assertRaises(HTTPError) as ex:
                self.send('slots',b'',slot=f"save/{i}/{d['slotRev']}/{d['token']}")
            self.assertEqual(ex.exception.code,409)
        self.assertEqual(d['slots'],self.send('status')['slots'])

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

    def test_read_slot_keeps_upgrade_cache(self):
        first, second = b'first', b'second'
        d = self.send('image', first, hashlib.sha256(first).hexdigest())
        saved = self.send('slots', b'', slot=f"save/3/{d['slotRev']}/{d['token']}")
        after = self.send('image', second, hashlib.sha256(second).hexdigest())
        req = Request(self.url+'slots',data=b'',headers={'X-FlashBridge':'1',
                      'X-Slot-Action':"read/3/"+saved['slotRev']})
        with urlopen(req, timeout=5) as r:
            self.assertEqual(r.read(), first)
        self.assertEqual(after,self.send('status'))
        self.send('slots',b'',slot="delete/3/"+saved['slotRev'])
        with self.assertRaises(HTTPError) as e:
            urlopen(req, timeout=5)
        self.assertEqual(e.exception.code,409)

    def test_presets(self):
        def call(action,data=b''):
            req = Request(self.url+'presets',data=data,headers={'X-FlashBridge':'1','X-Preset-Action':action})
            with urlopen(req, timeout=5) as r:
                return r.read()
        initial=call('list')
        self.assertEqual(len(initial),683)
        rev=initial[:8].decode()
        item=(14858).to_bytes(2,'little')+bytes([2,1,25])+bytes(98)+'影棚'.encode().ljust(32,b'\0')
        for bad in [item[:-1], bytes(135), item[:4]+b'\x01'+item[5:]]:
            with self.assertRaises(HTTPError) as e:
                call('save/5/'+rev,bad)
            self.assertEqual(e.exception.code,400)
        saved=call('save/5/'+rev,item)
        self.assertEqual(saved[-135:],item)
        self.assertEqual(call('list'),saved)
        with self.assertRaises(HTTPError) as e:
            call('delete/5/'+rev)
        self.assertEqual(e.exception.code,409)
        self.assertEqual(call('delete/5/'+saved[:8].decode())[-135:],bytes(135))

    def test_footer(self):
        body=b'abc'+hashlib.md5(b'abc').digest()+b'X3S'+bytes.fromhex('03 00 aa 55 66 99 77 88 22 33')
        for data,result in [(body,'md5'),(b'!'+body[1:],'invalid')]:
            d=self.send('image',data,hashlib.sha256(data).hexdigest())
            self.assertEqual(d['footer'],result)

if __name__=='__main__':
    unittest.main()
