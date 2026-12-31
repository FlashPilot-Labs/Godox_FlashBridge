// Loaded with hash.js, the SyncPilot core and the profile list by FlashBridge.
(() => {
'use strict';
const A=SyncAnalysis,F=SyncFirmware,choices=new Map();
let previous='', ranked=[];
function analyze({mode,ids,k,next}) {
 if(mode==='restore')return {k:A.FACTORY};
 A.validateIDs(ids);
 if(mode==='auto'){
  const key=ids.join(',');
  if(key!==previous){
   const all=A.recommend(ids),pool=A.shortlist(ids,all);
   ranked=[...pool,...all.filter(v=>!pool.includes(v))];
   if(!choices.has(key))choices.set(key,pool[crypto.getRandomValues(new Uint32Array(1))[0]%pool.length]);
   previous=key;
  }
  k=choices.get(key);
  if(next){
   let i=ranked.indexOf(k);
   for(let n=0;n<ranked.length;n++){
    i=(i+1)%ranked.length;
    if(A.word(k,ids[0])!==A.word(ranked[i],ids[0])){k=ranked[i];break}
   }
   choices.set(key,k);
  }
 }
 if(!A.valid(k)||k===A.FACTORY)throw Error('请输入 8190–65535 之间的整数，避开原厂值 50024 和会产生重复同步字的数值。');
 return A.inspect(k);
}
async function inspect(file){
 if(!/\.bin$/i.test(file.name)||!PROFILES.some(p=>p.size===file.size))
  throw Error('未收录此文件，请核对原厂版本。');
 const info=await F.identify(new Uint8Array(await file.arrayBuffer()),PROFILES);
 return {name:info.profile.name,hash:info.hash,k:info.k,preserve433:info.profile.preserve433};
}
async function generate({items,k}){
 const results=[],entries=[];
 for(const {file,hash} of items){
  const bytes=new Uint8Array(await file.arrayBuffer());
  if(await F.sha(bytes)!==hash)throw Error('原文件已更改，请重新选择。');
  const r=await F.convert(bytes,PROFILES,k);
  results.push({name:r.name,hash:r.hash,changes:r.changes,blob:new Blob([r.out],{type:'application/octet-stream'})});
  if(items.length>1)entries.push(r);
 }
 return {results,zip:entries.length?F.zip(entries):null};
}
self.onmessage=async({data})=>{
 const {id,op}=data;
 try{
  let value;
  if(op==='list')value=PROFILES.map(p=>p.name);
  else if(op==='analyze')value=analyze(data);
  else if(op==='inspect')value=await inspect(data.file);
  else if(op==='generate')value=await generate(data);
  else throw Error('无法识别请求。');
  self.postMessage({id,value});
 }catch(e){self.postMessage({id,error:e.message||'处理失败，请重新选择文件。'})}
};
})();
