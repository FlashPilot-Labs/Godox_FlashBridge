// Exercise the exact embedded browser functions in both HTTP and secure contexts.
'use strict';
const crypto=require('node:crypto');
const assert=require('node:assert/strict');
const fs=require('node:fs');
const vm=require('node:vm');
const path=require('node:path');
const html=fs.readFileSync(path.join(__dirname,'../web/index.html'),'utf8');
const functions=fs.readFileSync(path.join(__dirname,'../web/hash.js'),'utf8')+html.slice(html.indexOf('function nameHeader'),html.indexOf('async function send('));
const context=vm.createContext({});
vm.runInContext(functions,context);
const original=process.argv.slice(2).map(p=>fs.readFileSync(p));
(async()=>{
 const lengths=[0,1,2,3,54,55,56,57,63,64,65,119,120,121,127,128,129,1023,1024,1025,4096,65535,1000000,1012268,4194304];
 const samples=lengths.map(n=>crypto.randomBytes(n)).concat(original);
 for(const value of samples){
  const input=value.buffer.slice(value.byteOffset,value.byteOffset+value.byteLength);
  const expected=crypto.createHash('sha256').update(value).digest('hex');
  context.crypto=undefined;
  assert.equal(await context.fileHash(input),expected);
  context.crypto=crypto.webcrypto;
  assert.equal(await context.fileHash(input),expected);
  assert.deepEqual(Buffer.from(input),value);
 }
 context.crypto={subtle:{digest(){throw Error('unavailable')}}};
 assert.equal(await context.fileHash(new ArrayBuffer(0)),crypto.createHash('sha256').digest('hex'));
 for(const name of ['file.bin','神牛 固件 1.26.bin', '🚀 %(a) "文件".BIN','测试固件'.repeat(80)+'.bin']){
  const encoded=context.nameHeader(name);
  assert.ok(encoded.length<=180 && !/[^\x21-\x7e]/.test(encoded));
  const shown=context.displayName(encoded);
  assert.ok(shown.endsWith(name.slice(-4)));
  if(encodeURIComponent(name).length<=180)assert.equal(shown,name);
 }
 console.log(samples.length+' buffers verified with each SHA-256 path. Filename tests passed.');
})().catch(err=>{console.error(err);process.exitCode=1});
