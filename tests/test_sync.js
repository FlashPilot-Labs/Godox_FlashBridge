// Exercise the very same classic-worker bundle that the board serves.
// Optionally pass a directory of supported, locally held factory BIN files.
'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),vm=require('node:vm');
const crypto=require('node:crypto'),{File}=require('node:buffer');
const read=f=>fs.readFileSync(path.join(__dirname,'../web',f),'utf8');
const profiles=JSON.parse(read('sync/devices.json'));
const js=read('hash.js')+read('sync/analysis.js')+read('sync/firmware.js')+'\nconst PROFILES='+
 read('sync/devices.json')+';\n'+read('sync/worker.js');
let reply;
const ctx=vm.createContext({self:{postMessage(m){reply=m}},Blob,TextEncoder,crypto:{getRandomValues:a=>crypto.randomFillSync(a)}});
vm.runInContext(js,ctx);
async function ask(op,params={}){
 reply=null;
 await ctx.self.onmessage({data:{id:1,op,...params}});
 assert.equal(reply.id,1);
 if(reply.error)throw Error(reply.error);
 return reply.value;
}
const sha=b=>crypto.createHash('sha256').update(b).digest('hex');
const vendor=process.argv[2];
(async()=>{
 assert.equal((await ask('list')).length,79);
 const opts={mode:'auto',ids:[1,25]};
 const auto=await ask('analyze',opts);
 assert.equal(auto.rows.length,100);
 assert.equal(auto.exact,0);
 assert.equal((await ask('analyze',opts)).k,auto.k);
 assert.notEqual((await ask('analyze',{...opts,next:true})).rows[1].x,auto.rows[1].x);
 await assert.rejects(ask('analyze',{mode:'auto',ids:[1,1]}));
 for(const k of [8200,50024,65536])await assert.rejects(ask('analyze',{mode:'manual',ids:[0],k}));
 await assert.rejects(ask('inspect',{file:new File([Buffer.alloc(profiles[0].size)],'invalid.bin')}));
 let count=0;
 if(vendor){
  const originals=[];
  for(const p of profiles){
   const name=p.name+'.bin',source=fs.readFileSync(path.join(vendor,name));
   const input={file:new File([source],name),hash:p.sha};
   const info=await ask('inspect',input);
   assert.equal(info.hash,sha(source));assert.equal(info.k,50024);
   if(count<2)originals.push(input);
   const out=(await ask('generate',{items:[input],k:14858})).results[0];
   const changed=Buffer.from(await out.blob.arrayBuffer());
   assert.equal(out.hash,sha(changed));
   assert.notEqual(out.hash,p.sha);
   const again={file:new File([changed],out.name),hash:out.hash};
   assert.equal((await ask('inspect',again)).k,14858);
   const original=(await ask('generate',{items:[again],k:50024})).results[0];
   assert.deepEqual(Buffer.from(await original.blob.arrayBuffer()),source);
   changed[0]^=1;
   await assert.rejects(ask('inspect',{file:new File([changed],name)}));
   count++;
  }
  const pair=await ask('generate',{items:originals,k:14858});
  assert.equal(pair.results.length,2);
  assert.equal(pair.zip.type,'application/zip');
  await assert.rejects(ask('generate',{items:[{...originals[0],hash:'wrong'}],k:14858}));
 }
 console.log('SyncPilot: offline worker, recommendations, rejection and '+count+' factory round trips passed.');
})().catch(e=>{console.error(e);process.exitCode=1});
