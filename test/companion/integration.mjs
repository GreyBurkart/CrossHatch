// ONLY a disposable, loopback Companion 5.1.1 instance, started by run_companion.py.
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';
const delay=ms=>new Promise(r=>setTimeout(r,ms));
const ws=new WebSocket('ws://127.0.0.1:18000/trpc');
await new Promise((r,j)=>{ws.onopen=r;ws.onerror=j;});
let seq=0;const calls=new Map();
ws.onmessage=e=>{const m=JSON.parse(e.data);if(m.result?.type==='started')return;const r=calls.get(m.id);if(r){calls.delete(m.id);r(m);}};
async function trpc(path,input,method='mutation') {
  const id=++seq;
  const response=await new Promise((r,j)=>{calls.set(id,r);ws.send(JSON.stringify({id,method,params:{path,input}}));setTimeout(()=>{if(calls.delete(id))j(Error(path));},5000).unref();});
  assert(!response.error,JSON.stringify(response.error));
  if(method==='subscription')ws.send(JSON.stringify({id,method:'subscription.stop'}));
  return response.result.data;
}
const config=await trpc('userConfig.watchConfig',undefined,'subscription');
assert.equal(config.config.installName,'CrossHatch isolated test');
const key=(await trpc('restApiKeys.create',{name:'Disposable protocol test',scopes:['read']})).token;
await trpc('pages.insert',{asPageNumber:2,pageNames:['Second page']});
async function surface(){
  const r=await fetch('http://127.0.0.1:18000/api/v2/surfaces/v1',{headers:{Authorization:'Bearer '+key}});
  const data=(await r.json()).data;
  const all=data.filter(s=>s.type==='CrossHatch');assert.equal(all.length,1);return all[0];
}
const probe=spawn(new URL('../../build/companion-probe',import.meta.url).pathname,[],{stdio:['pipe','pipe','inherit']});
let transcript=[],lines=[],waiters=[];
createInterface({input:probe.stdout}).on('line',line=>{transcript.push(line);if(!line.startsWith('STATE ')&&!line.startsWith('LABEL '))return;if(waiters.length)waiters.shift()(line);else lines.push(line);});
function command(line){probe.stdin.write(line+'\n');}
async function next(){return lines.length?lines.shift():await new Promise((r,j)=>{waiters.push(r);setTimeout(()=>j(Error('Probe timeout')),5000).unref();});}
async function state(){command('STATE');return (await next()).split(' ').slice(1);}
async function ready(page, cols, rows=3){
  for(let i=0;i<60;++i){const s=await state();if(s[0]==='3'&&Number(s[1])===page&&Number(s[2])===cols&&s[3]==='1'.repeat(cols*rows))return;await delay(100);}
  throw Error('Not ready: '+JSON.stringify(await state())+'\n'+transcript.slice(-20).join('\n'));
}
try {
  await ready(1,2);
  let current=await surface();const id=current.id;
  await trpc('surfaces.surfaceSetConfigKey',{surfaceId:id,key:'canChangePage',value:true});
  command('PRESS 0');await delay(100);command('RELEASE');await delay(100);
  assert(transcript.some(x=>x.startsWith('RX KEY-PRESS OK')),'Server did not accept presses');
  command('NEXT');await ready(2,2);
  command('PREV');await ready(1,2);
  for(const [cols,rows,zero] of [[4,3,0],[4,3,1],[4,4,0],[4,4,1],[4,5,0],[4,5,1],[2,3,1],[2,3,0]]) {
    const from=transcript.length;
    command(`LAYOUT ${cols} ${zero} ${rows}`);await ready(1,cols,rows);
    const manifest=JSON.parse(Buffer.from(transcript.slice(from).find(x=>x.startsWith('TX ADD-DEVICE')).match(/LAYOUT_MANIFEST=(\S+)/)[1],'base64').toString());
    assert.equal(Object.keys(manifest.controls).length,cols*rows);
    assert.deepEqual(manifest.controls[`${rows-1}/${cols-1}`],{row:rows-1,column:cols-1+(zero?0:1)});
    command(`PRESS ${cols*rows-1}`);await delay(100);command('RELEASE');await delay(100);
    assert(transcript.slice(from).some(x=>x.startsWith('TX KEY-PRESS')&&x.includes(`CONTROLID=${rows-1}/${cols-1} PRESSED=1`)));
    assert(transcript.slice(from).some(x=>x.startsWith('RX KEY-PRESS OK')));
    command('NEXT');await ready(2,cols,rows);
    command('PREV');await ready(1,cols,rows);
    current=await surface();assert.equal(current.id,id,'Stable serial must preserve surface');
    assert(transcript.some(x=>x.includes(`CONTROLID="0/0"`)&&x.includes(`LOCATION="1/0/${zero?0:1}"`)),'Expected origin missing');
  }
  command('PRESS 0');await delay(100);
  const start=transcript.length;command('DROP');await ready(1,2);command('RELEASE');await delay(100);
  assert(!transcript.slice(start).some(x=>x.startsWith('TX KEY-PRESS')),'Replayed press/release after disconnect');
  assert(!transcript.some(x=>x.includes('BITMAP=')),'Text-only surface received a bitmap');
  assert(transcript.some(x=>x.startsWith('RX KEY-STATE')&&x.includes('TEXT=')));
  console.log('PASS Companion 5.1.1: text-only registration; 2x3/4x3/4x4/4x5 grids; both column origins; next/previous pages; press/release ACKs; persistent surface identity; disconnect with no replay; no bitmaps.');
} finally {command('QUIT');ws.close();await delay(200);probe.kill();}
