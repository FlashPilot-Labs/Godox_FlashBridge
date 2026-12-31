// FlashBridge offline UI. The worker is requested only when opening SyncPilot.
(() => {
'use strict';
const D=$('spDialog'), body=$('spBody');
let worker,serialID=0,epoch=0,opened=false,locked=false,mode='auto',ids=[1],selected=1;
let profiles=[],analysis=null,items=[],output=null,rev='',presets=[];
const calls=new Map(),enc=new TextEncoder(),dec=new TextDecoder('utf-8',{fatal:true});
const idText=i=>i?'ID '+String(i).padStart(2,'0'):'ID 00 · OFF';
const gap=n=>n?'相差 '+n+' 位':'完全相同';
const kText=k=>k===50024?'原厂 50024':String(k);
const active=()=>busy||!online||!!snapshot?.active||!!switching;
function element(tag,cls='',label=''){
 const e=document.createElement(tag);e.className=cls;e.textContent=label;return e;
}
function button(label,fn,cls='spOutline'){
 const e=element('button',cls,label);e.onclick=fn;return e;
}
function message(id,value='',warn=false){
 const e=$(id);e.hidden=!value;e.textContent=value;e.classList.toggle('spRed',warn);
}
function modal(title,...nodes){
 text('spHeading',title);body.replaceChildren(...nodes);message('spError');
 if(!D.open)D.showModal();
 D.scrollTop=0;
}
$('spClose').onclick=()=>D.close();
D.oncancel=e=>{if(locked)e.preventDefault()};
function refresh(){
 const unavailable=active();
 for(const b of $('sync').querySelectorAll('button'))b.disabled=locked;
 $('spClose').disabled=locked;
 body.inert=locked;
 $('spKInput').disabled=locked;
 $('spLibrary').disabled=locked||unavailable||!snapshot?.slots?.some(Boolean);
 $('spGenerate').disabled=locked||!analysis||!items.length||items.some(x=>x.error)||items.every(x=>x.k===analysis.k);
 $('spNext').disabled=locked||!analysis;
 for(const b of $('spResult').querySelectorAll('[data-board]'))
  b.disabled=locked||unavailable||!limit||(b.dataset.board==='save'&&!snapshot?.slots?.length);
 if(snapshot?.active&&D.open&&!locked)D.close();
}
function request(op,params={}){
 if(!worker){
  worker=new Worker('/sync-worker.js');
  worker.onmessage=({data:{id,value,error}})=>{
   const pending=calls.get(id);if(!pending)return;
   calls.delete(id);if(error)pending.reject(Error(error));else pending.resolve(value);
  };
  worker.onerror=()=>{
   for(const p of calls.values())p.reject(Error('同步字组件加载失败，请检查热点并重新打开。'));
   calls.clear();worker.terminate();worker=null;opened=false;
  };
 }
 return new Promise((resolve,reject)=>{
  const id=++serialID;calls.set(id,{resolve,reject});worker.postMessage({id,op,...params});
 });
}
async function task(fn){
 if(locked)return;
 locked=true;refresh();message('spError');
 try{await fn()}
 catch(e){message(D.open?'spError':'spStatus',e.message||'操作失败，请重试。',true)}
 finally{locked=false;refresh()}
}
function download(blob,name){
 const a=document.createElement('a');a.download=name;a.href=URL.createObjectURL(blob);
 document.body.append(a);a.click();a.remove();setTimeout(()=>URL.revokeObjectURL(a.href),60000);
}
function resetOutput(){
 output=null;$('spOutput').hidden=true;$('spResult').replaceChildren();message('spStatus');
}
function warning(){
 if(!analysis?.rows)return '';
 const bad=ids.filter(i=>analysis.rows[i].min<=1),shape=ids.filter(i=>analysis.rows[i].shape.caution);
 const lines=[];
 if(bad.length)lines.push(bad.map(idText).join('、')+' 相差不足 2 位，有串闪风险。');
 if(analysis.exact)lines.push('全表中有 '+analysis.exact+' 个 ID 与原厂同步字完全相同。');
 if(shape.length)lines.push(shape.map(idText).join('、')+' 存在重复或连续位，建议换一个常数。');
 return lines.join(' ');
}
function compare(){
 const root=$('spIDs');root.replaceChildren();
 for(const i of ids){
  const b=button(idText(i),()=>{selected=i;compare()},'');
  b.setAttribute('aria-pressed',String(i===selected));root.append(b);
  if(i===selected)root.scrollLeft=Math.max(0,b.offsetLeft-root.offsetLeft-12);
 }
 const row=analysis?.rows?.[selected];
 if(!row)return;
 for(const [id,metric] of [['spStock',row.external],['spLocal',row.local]]){
  text(id,gap(metric.min));$(id).classList.toggle('spRed',metric.min<2);
 }
 text('spCurrent',idText(selected)+' · 0x'+hex(row.x));
 message('spRisk',warning(),true);
}
async function analyze(next=false){
 const own=++epoch,restore=mode==='restore',manual=mode==='manual';
 resetOutput();analysis=null;
 $('spBox').hidden=true;$('spPreferred').hidden=restore;$('spManual').hidden=!manual;
 $('spValue').hidden=manual;$('spNext').hidden=mode!=='auto';
 $('spCompare').hidden=$('spDetails').hidden=restore;
 message('spRisk');compare();
 text('spHint',restore?'选择 SyncPilot 生成的 BIN。还原结果将与原厂 SHA-256 逐一核对。':'引闪器和接收灯各用对应的原厂 BIN，共用同一个同步常数。');
 for(const b of $('spModes').children)b.setAttribute('aria-pressed',String(b.dataset.mode===mode));
 const raw=$('spKInput').value;
 refresh();
 if(manual&&!raw){message('spMessage','输入已有方案的十进制常数。');return}
 message('spMessage','正在计算…');
 try{
  const result=await request('analyze',{mode,ids,k:/^\d{1,5}$/.test(raw)?Number(raw):0,next});
  if(epoch!==own)return;
  analysis=result;text('spK',String(result.k));$('spBox').hidden=false;
  message('spMessage',restore?'仅还原文件内容。恢复机身还需要单独刷写。':'');
  compare();refresh();
  if(items.length&&items.every(x=>x.k===result.k))message('spStatus','所选文件已经使用该常数。');
 }catch(e){if(own===epoch)message('spMessage',e.message,true)}
}
$('spModes').onclick=e=>{
 if(!e.target.dataset.mode||mode===e.target.dataset.mode)return;
 const previous=analysis?.k;
 mode=e.target.dataset.mode;
 if(mode==='manual')$('spKInput').value=previous&&previous!==50024?String(previous):'';
 analyze();if(mode==='manual'){$('spKInput').focus();$('spKInput').select()}
};
$('spNext').onclick=()=>analyze(true);
$('spKInput').oninput=()=>analyze();
$('spEdit').onclick=()=>{
 const draft=ids.slice(),list=element('div','spList');
 const input=element('input');input.inputMode='numeric';input.maxLength=2;input.placeholder='0–99，0 对应 OFF';
 input.setAttribute('aria-label','添加无线 ID');
 const add=()=>{
  const v=Number(input.value);
  if(!/^\d{1,2}$/.test(input.value)||draft.includes(v))return message('spError','请输入 0–99 之间未添加的 ID。',true);
  draft.push(v);input.value='';draw();list.scrollTop=list.scrollHeight;input.focus();
 };
 const row=element('div','spRow');row.append(input,button('添加',add));row.lastChild.style.flex='none';
 input.onkeydown=e=>{if(e.key==='Enter'){e.preventDefault();add()}};
 const done=button('完成',()=>{
  if(input.value){add();if(input.value)return}
  ids=draft;selected=ids.includes(selected)?selected:ids[0];D.close();analyze();
 },'spMain');
 function draw(){
  message('spError');list.replaceChildren();
  draft.forEach((v,i)=>{
   const r=element('div','spItem spRow'),label=element('span','',idText(v));label.style.flex='1';r.append(label);
   for(const [d,name,desc] of [[-1,'↑','上移'],[1,'↓','下移'],[0,'移除','移除']]){
    const b=button(name,()=>{
     if(d)[draft[i],draft[i+d]]=[draft[i+d],draft[i]];else draft.splice(i,1);
     draw();
    },d?'spOutline':'spRed');
    b.disabled=d?i+d<0||i+d>=draft.length:draft.length===1;
    b.setAttribute('aria-label',desc+' '+idText(v));r.append(b);
   }
   list.append(r);
  });
 }
 draw();modal('常用无线 ID',element('p','hint','最常用的放在前面。这里只用于推荐和比较，机身 ID 仍需手动设置。'),row,list,done);
};
$('spAll').onclick=()=>{
 if(!analysis?.rows)return;
 const data=analysis.rows[selected],bits=x=>x.toString(2).padStart(16,'0');
 const pre=element('div','spBits'),base=bits(Math.floor(50024/(selected+1)));
 pre.append('原厂  '+base+'\n本套  ');
 [...bits(data.x)].forEach((x,i)=>pre.append(element(x===base[i]?'span':'mark','',x)));
 const table=element('table');
 table.innerHTML='<thead><tr><th>ID</th><th>同步字</th><th>原厂位差</th><th>本套位差</th></tr></thead>';
 for(const r of analysis.rows){
  const tr=element('tr',r.min<=1?'spRed':'');
  for(const t of [String(r.id).padStart(2,'0'),'0x'+hex(r.x),r.external.min,r.local.min])tr.append(element('td','',String(t)));
  table.append(tr);
 }
 modal(idText(selected)+' · 同步字分析',pre,
  element('p','hint','最接近的原厂 ID 为 '+data.external.match.join('、')+'，本套其他 ID 为 '+data.local.match.join('、')+'。'),
  element('p','hint','建议两项至少相差 2 位。位差按对齐、无误码模型计算，不能代表真实串闪概率。'),table);
};
$('spSupport').onclick=async()=>{
 const input=element('input'),list=element('div','spList');input.placeholder='搜索型号或版本';input.type='search';
 input.oninput=()=>{
  const norm=s=>s.toLowerCase().replace(/[\s_-]/g,'');
  const names=profiles.filter(n=>norm(n).includes(norm(input.value)));
  list.replaceChildren(...names.map(n=>element('div','spItem',n)));
  if(!names.length)list.textContent='无匹配版本';
 };
 try{
  if(!profiles.length)profiles=await request('list');
  input.oninput();modal('支持列表 · '+profiles.length+' 份固件',element('p','hint','仅用于同步字修改和还原。请核对原厂版本及硬件修订，设备升级兼容性需另行确认。'),input,list);
 }catch(e){message('spMessage',e.message,true)}
};
// All board operations use the same foreground lock as the uploader. No polling
// during a streamed slot read, so a slow phone cannot invalidate a good response.
async function board(path,header,action,data){
 if(active())throw Error('开发板忙或未连接，稍后再试。');
 busy=true;++serial;buttons();
 const c=new AbortController(),timer=setTimeout(()=>c.abort(),90000);
 try{
  const r=await fetch('/api/'+path,{method:'POST',cache:'no-store',signal:c.signal,
   headers:{'X-FlashBridge':'1',[header]:action},body:data});
  if(!r.ok)throw Error(await r.text()||'请求失败，请重试。');
  return await r.arrayBuffer();
 }finally{clearTimeout(timer);busy=false;buttons();poll()}
}
function current(){
 if(!analysis?.rows)throw Error('请先选择有效的同步常数。');
 return {syncpilot:1,k:analysis.k,ids:[...ids]};
}
function apply(cfg){
 if(cfg.syncpilot!==1||!Number.isInteger(cfg.k)||cfg.k<8190||cfg.k>65535||cfg.k===50024||
    !Array.isArray(cfg.ids)||!cfg.ids.length||cfg.ids.length>100||cfg.ids.some(i=>!Number.isInteger(i)||i<0||i>99)||
    new Set(cfg.ids).size!==cfg.ids.length||
    new Set(Array.from({length:100},(_,i)=>Math.floor(cfg.k/(i+1)))).size!==100)
  throw Error('方案格式或同步常数无效。');
 ids=[...cfg.ids];selected=ids[0];mode='manual';$('spKInput').value=cfg.k;
 D.close();analyze();
}
$('spImport').onchange=e=>{
 const f=e.target.files[0];e.target.value='';
 if(f)task(async()=>{
  if(f.size>4096)throw Error('方案文件过大。');
  let cfg;try{cfg=JSON.parse(await f.text())}catch{throw Error('请选择 SyncPilot JSON 文件。')}
  if(!cfg)throw Error('方案文件为空。');
  apply(cfg);
 });
};
async function presetAction(op,i,record){
 const bytes=new Uint8Array(await board('presets','X-Preset-Action',op==='list'?op:[op,i+1,rev].join('/'),record));
 if(bytes.length!==8+135*5)throw Error('存储响应无效，请重新打开方案管理。');
 const slots=[];
 for(let n=0;n<5;n++){
  const b=bytes.subarray(8+135*n,8+135*(n+1));
  slots.push(b[2]?{syncpilot:1,k:b[0]|(b[1]<<8),ids:Array.from(b.subarray(3,3+b[2])),name:dec.decode(b.subarray(103)).replace(/\0+$/,'')}:null);
 }
 rev=dec.decode(bytes.subarray(0,8));presets=slots;
}
function editPreset(i,remove){
 const old=presets[i],input=element('input');input.placeholder='方案名称';input.maxLength=32;
 input.value=old?.name||'方案 '+(i+1);
 const nodes=[element('p','hint',old?old.name+' · K '+old.k+' · '+old.ids.map(idText).join('、'):'槽位 '+(i+1))];
 if(remove)nodes.push(element('p','spRed','删除后无法撤销。'));
 else nodes.push(input,element('p','hint','将保存当前 K '+analysis.k+' 和常用 ID。名称最多 32 个 UTF-8 字节。'));
 const ok=button(remove?'确认删除':old?'确认覆盖':'保存方案',()=>task(async()=>{
  let data;
  if(!remove){
   const cfg=current(),name=enc.encode(input.value.trim());
   if(!name.length||name.length>32||/[\u0000-\u001f\u007f]/.test(input.value))throw Error('请填写 1–32 字节的有效名称。');
   data=new Uint8Array(135);data.set([cfg.k&255,cfg.k>>8,cfg.ids.length,...cfg.ids]);data.set(name,103);
  }
  await presetAction(remove?'delete':'save',i,data);manage(remove?'已删除方案。':'已保存方案，断电保留。');
 }),(old?'spOutline spRed':'spMain'));
 const buttons=element('div','spRow equal spActions');buttons.append(button('取消',()=>manage()),ok);
 modal(remove?'删除方案？':old?'覆盖方案？':'保存方案',...nodes,buttons);
}
function manage(note=''){
 const tools=element('div','spRow equal');
 const exp=button('导出 JSON',()=>{
  const cfg=current();download(new Blob([JSON.stringify(cfg,null,2)],{type:'application/json'}),'SyncPilot_'+cfg.k+'.json');
 });
 exp.disabled=!analysis?.rows;
 tools.append(button('导入 JSON',()=>$('spImport').click()),exp);
 const nodes=[tools,element('p','hint',note||'板载方案 · 5 个槽位，名称、K 和常用 ID 断电保留。')];
 presets.forEach((p,i)=>{
  const item=element('div','spItem'),head=element('div','spTitle');
  head.append(element('strong','',String(i+1).padStart(2,'0')+'　'+(p?.name||'空闲')));
  const save=button(p?'覆盖':'保存到此处',()=>editPreset(i,false),p?'spLink':'spOutline');
  save.disabled=!analysis?.rows;
  if(p){
   const buttons=element('div','spRow equal spActions');
   buttons.append(button('删除',()=>editPreset(i,true),'spRed'),save,button('载入',()=>apply(p)));
   item.append(head,element('div','hint','K '+p.k+' · '+p.ids.map(idText).join('、')),buttons);
  }else{head.append(save);item.append(head)}
  nodes.push(item);
 });
 modal('方案管理',...nodes);
}
$('spManage').onclick=()=>task(async()=>{
 presets=[];manage('正在读取板载方案…');
 try{await presetAction('list');manage()}
 catch(e){manage('板载方案暂不可用，仍可导入或导出 JSON。');throw e}
});
function renderFiles(){
 const root=$('spFiles');root.replaceChildren();
 text('spCount',items.length?items.length+' 份文件':'可多选');
 for(const item of items){
  const row=element('div','spItem'),head=element('div','spTitle');
  head.append(element('strong','',item.name),button('移除',()=>{
   items.splice(items.indexOf(item),1);resetOutput();renderFiles();refresh();
  },'spRed spLink'));
  row.append(head,element('div',item.error?'hint spRed':'hint',item.error||
   '已校验 · '+kText(item.k)+(item.preserve433?' · 保留 433 MHz':'')));
  root.append(row);
 }
 if(items.some(x=>x.error))message('spStatus','请移除未通过校验的文件。',true);
 else if(items.length&&items.every(x=>x.k===analysis?.k))message('spStatus','所选文件已经使用该常数。');
 else message('spStatus');
}
async function addFiles(list){
 if(!list.length)return;
 if(items.length+list.length>79)throw Error('每次最多选择 79 份文件。');
 resetOutput();
 for(const file of list){
  message('spStatus','正在核对 '+file.name+'…');
  try{
   const info=await request('inspect',{file});
   if(items.some(x=>x.name===info.name&&!x.error))throw Error('此型号和版本已添加。');
   items.push({...info,file});
  }catch(e){items.push({name:file.name,error:e.message})}
 }
 renderFiles();
}
$('spPhone').onclick=()=>$('spFile').click();
$('spFile').onchange=e=>{
 const files=[...e.target.files];e.target.value='';task(()=>addFiles(files));
};
$('spLibrary').onclick=()=>{
 const d=snapshot,rows=element('div','spList'),picks=[];
 const accept=button('读取选中固件',()=>task(async()=>{
  const copies=[];
  for(const {i,file,box} of picks){
   if(!box.checked)continue;
   const buffer=await board('slots','X-Slot-Action','read/'+(i+1)+'/'+d.slotRev);
   if(buffer.byteLength!==file.size||await fileHash(buffer)!==file.sha256)throw Error('槽位 '+(i+1)+' 校验失败，已停止读取。');
   copies.push(new File([buffer],displayName(file.filename),{type:'application/octet-stream'}));
  }
  D.close();await addFiles(copies);
 }),'spMain');accept.disabled=true;
 d.slots.forEach((file,i)=>{
  if(!file)return;
  const row=element('label','spCheck'),box=element('input');box.type='checkbox';
  box.onchange=()=>accept.disabled=!picks.some(p=>p.box.checked);
  row.append(box,element('span','',String(i+1).padStart(2,'0')+'　'+displayName(file.filename)+' · '+capacity(file.size)));
  rows.append(row);picks.push({i,file,box});
 });
 modal('从固件库选择',element('p','hint','将所选固件副本读取到手机，保留原槽位和升级缓存。'),rows,accept);
};
function handoff(r,save){
 if(active()||locked)return;
 const proceed=()=>{
  D.close();switchTab('home');
  send(new File([r.blob],r.name,{type:'application/octet-stream'}),d=>{
   if(save)ask('save');
  },r.hash);
 };
 if(snapshot?.size&&snapshot.sha256!==r.hash){
  modal('更换临时缓存？',element('p','',displayName(snapshot.filename)+' 将替换为 '+r.name),
   element('p','hint','已保存的槽位不会改变。写入设备仍需单独确认。'),button('确认更换',proceed,'spMain'));
 }else if(snapshot?.sha256===r.hash){
  if(save)ask('save');else switchTab('home');
 }else proceed();
}
function renderOutput(){
 const root=$('spResult');root.replaceChildren();$('spOutput').hidden=false;
 $('spZip').hidden=!output.zip;
 for(const r of output.results){
  const row=element('div','spItem'),details=element('details'),buttons=element('div','spRow equal spActions');
  details.append(element('summary','hint','已校验 · '+r.changes+' 字节变化 · SHA-256'),element('code','',r.hash));
  const save=button('存入固件库',()=>handoff(r,true)),go=button('去升级',()=>handoff(r,false),'spMain');
  save.dataset.board='save';go.dataset.board='upload';
  buttons.append(button('下载 BIN',()=>download(r.blob,r.name)),save,go);
  row.append(element('strong','',r.name),details,buttons);root.append(row);
 }
 $('spOutput').scrollIntoView({block:'nearest'});
}
$('spZip').onclick=()=>download(output.zip,'SyncPilot_'+analysis.k+'.zip');
$('spGenerate').onclick=()=>{
 const k=analysis.k,rows=element('div','spList');
 for(const f of items)rows.append(element('div','spItem',f.name+'　'+f.k+' → '+k));
 const label=element('label','spCheck'),box=element('input');box.type='checkbox';
 label.append(box,element('span','','我已核对机型、硬件修订和版本，并保留原厂文件。'));
 const generate=button('确认生成',()=>task(async()=>{
  if(!box.checked||analysis?.k!==k)return;
  D.close();resetOutput();message('spStatus','正在逐一生成并回读校验…');
  output=await request('generate',{items,k});message('spStatus');renderOutput();
 }),'spMain');
 generate.disabled=true;box.onchange=()=>generate.disabled=!box.checked;
 modal('生成前核对',element('p','hint',mode==='restore'?'将生成校验通过的原厂 BIN。':'引闪器和接收灯需共用同一常数、频道和 ID。无线互通仍需实测。'),
  rows,element('div','spRed',warning()),label,generate);
};
window.syncPilot={refresh,open(){
 if(opened)return;
 opened=true;analyze();
 request('list').then(list=>profiles=list).catch(e=>message('spMessage',e.message,true));
}};
})();
