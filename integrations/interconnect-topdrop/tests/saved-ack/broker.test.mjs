import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {PassThrough} from 'node:stream';
import {EventEmitter} from 'node:events';
import {randomUUID,createHash} from 'node:crypto';
import {TopDropBroker,SAVE_ACK_MS,SAVED_RECEIPT_MS} from '../../receiver/topdrop.mjs';
const root=process.env.MAGIC_TEST_ARTIFACTS;
if(!root)throw Error('Use the owned saved-ack runner output.');
fs.mkdirSync(root,{recursive:true});
class Response extends EventEmitter{
  destroyed=false;headersSent=false;writableLength=0;chunks=[];status=0;discard=false;
  writeHead(status){this.status=status;this.headersSent=true;}
  write(bytes){this.chunks.push(Buffer.from(bytes));return true;}
  end(bytes){if(this.discard){this.destroyed=true;return;}if(bytes)this.write(bytes);this.ended=true;}
  destroy(){if(!this.destroyed){this.destroyed=true;this.emit('close');}}
  json(){return JSON.parse(Buffer.concat(this.chunks).toString());}
}
async function fixture(t,count=1){
  const directory=fs.mkdtempSync(path.join(root,'broker-')),clock={now:100000},tokens=new Map([['Bearer A','owner-A']]);
  const historyFile=path.join(directory,'receipts.json');
  const broker=new TopDropBroker(auth=>tokens.get(auth),{now:()=>clock.now,historyFile});
  const send=async(route,body,auth='Bearer A',discard=false)=>{
    const req=new PassThrough(),res=new Response();req.method='POST';req.url='/v3/topdrop/'+route;req.headers={authorization:auth};res.discard=discard;
    const done=broker.handle(req,res);req.end(JSON.stringify(body));await done;return res;
  };
  await send('link',{});
  const files=Array.from({length:count},(_,i)=>{const name=path.join(directory,'owned-'+i+'.txt');fs.writeFileSync(name,'owned bytes '+i);return name;});
  const drag=randomUUID(),{job:{id}}=await broker.begin(files,drag);broker.commit(id,drag);
  const verify=async(index)=>{
    const bytes=await send('data',{id,index,stage:'pre'});assert.equal(bytes.status,200);
    const result=await send('verify',{id,index,sha256:createHash('sha256').update(fs.readFileSync(files[index])).digest('hex')});assert.equal(result.status,200);
  };
  const advance=ms=>{clock.now+=ms;broker.expireSaved(broker.job);};
  t.after(()=>broker.close());
  return {broker,send,verify,advance,clock,id,files,tokens,historyFile};
}
test('saved final response can be lost and retried after complete without a duplicate receipt',async t=>{
  const f=await fixture(t);await f.verify(0);
  const lost=await f.send('saved',{id:f.id,index:0},'Bearer A',true);
  assert.equal(lost.destroyed,true);assert.equal(f.broker.view().job.outcome,'complete');
  const first=f.broker.panelRecords('owner-A')[0];f.clock.now+=10;
  assert.equal((await f.send('saved',{id:f.id,index:0})).json().saved,true);
  assert.equal(f.broker.panelRecords('owner-A').length,1);assert.equal(f.broker.panelRecords('owner-A')[0].at,first.at);
  assert.equal((await f.send('failed',{id:f.id,index:0})).status,200,'legacy v22 false failed is harmless after confirmed save');
  assert.equal(f.broker.view().job.outcome,'complete');assert.equal(f.broker.panelRecords('owner-A')[0].outcome,'confirmed');
});
test('verify without saved becomes confirmation unknown at the bounded deadline, never confirmed',async t=>{
  const f=await fixture(t);await f.verify(0);const deadline=f.broker.job.saveDeadline;
  assert.equal(deadline,f.clock.now+SAVE_ACK_MS);assert.equal(f.broker.job.saveTimer.hasRef(),false);
  f.advance(SAVE_ACK_MS-1);assert.equal(f.broker.view().job.state,'committed');
  f.advance(1);const result=f.broker.view().job;
  assert.equal(result.state,'failed');assert.equal(result.outcome,'unknown');assert.equal(result.saved,0);
  assert.deepEqual([result.confirmed,result.unknown,result.notSaved],[0,1,0]);
  assert.equal(result.files[0].outcome,'unknown');assert.match(result.message,/保存确认未知/);assert.doesNotMatch(result.message,/已确认.*保存/);
  assert.equal(f.broker.panelRecords('owner-A')[0].status,'confirmation_unknown');
  assert.equal((await f.send('data',{id:f.id,index:0,stage:'rest'})).status,410);
});
test('duplicate verify does not postpone confirmation expiry',async t=>{
  const f=await fixture(t);await f.verify(0);const original=f.broker.job.saveDeadline;
  f.clock.now+=SAVE_ACK_MS-1;
  assert.equal((await f.send('verify',{id:f.id,index:0,sha256:f.broker.job.files[0].digest})).status,200);
  assert.equal(f.broker.job.saveDeadline,original);f.advance(1);assert.equal(f.broker.view().job.outcome,'unknown');
});
test('partial batch preserves confirmed, unknown and untouched entries with exact names',async t=>{
  const f=await fixture(t,3);await f.verify(0);await f.send('saved',{id:f.id,index:0});await f.verify(1);f.advance(SAVE_ACK_MS);
  const result=f.broker.view().job;
  assert.equal(result.outcome,'partial');assert.deepEqual([result.confirmed,result.unknown,result.notSaved],[1,1,1]);
  assert.deepEqual(result.files.map(file=>file.outcome),['confirmed','unknown','not_saved']);
  assert.deepEqual(result.files.map(file=>file.name),f.files.map(file=>path.basename(file)));
  assert.match(result.message,/已确认保存 1\/3/);assert.match(result.message,/1 个文件保存确认未知/);assert.match(result.message,/1 个文件未保存/);
  const records=f.broker.panelRecords('owner-A');assert.equal(records.length,3);assert.ok(records.every(row=>row.batchOutcome==='partial'));
  const restored=new TopDropBroker(()=>null,{historyFile:f.historyFile});
  assert.deepEqual(restored.panelRecords('owner-A').map(row=>row.outcome).sort(),['confirmed','not_saved','unknown']);restored.close();
});
test('late same-authority saved receipt upgrades only verified unknown entries and never reopens content',async t=>{
  const f=await fixture(t,2);await f.verify(0);f.advance(SAVE_ACK_MS);
  assert.equal((await f.send('saved',{id:f.id,index:0})).status,200);
  const result=f.broker.view().job;assert.equal(result.state,'failed');assert.equal(result.outcome,'partial');
  assert.deepEqual(result.files.map(file=>file.outcome),['confirmed','not_saved']);
  assert.equal((await f.send('saved',{id:f.id,index:1})).status,410);
  assert.equal((await f.send('data',{id:f.id,index:1,stage:'pre'})).status,410);
});
test('link loss after verify is unknown and a valid saved receipt can still complete it',async t=>{
  const f=await fixture(t);await f.verify(0);f.broker.phone.res.destroy();
  assert.equal(f.broker.view().job.outcome,'unknown');
  assert.equal((await f.send('saved',{id:f.id,index:0})).status,200);
  assert.equal(f.broker.view().job.outcome,'complete');assert.equal(f.broker.panelRecords('owner-A')[0].outcome,'confirmed');
});
test('old v22 failed after verify is unknown, explicit unpublished failure is not saved',async t=>{
  const old=await fixture(t);await old.verify(0);await old.send('failed',{id:old.id,index:0});
  assert.equal(old.broker.view().job.outcome,'unknown');assert.equal(old.broker.panelRecords('owner-A')[0].outcome,'unknown');
  const current=await fixture(t);await current.verify(0);await current.send('failed',{id:current.id,index:0,notSaved:true});
  assert.equal(current.broker.view().job.outcome,'not_saved');assert.equal(current.broker.panelRecords('owner-A')[0].outcome,'not_saved');
  assert.equal((await current.send('saved',{id:current.id,index:0})).status,409);
});
test('publication failure before verification cannot claim an unknown or confirmed save',async t=>{
  const f=await fixture(t);await f.send('failed',{id:f.id,index:0});
  assert.equal(f.broker.view().job.outcome,'not_saved');assert.equal(f.broker.view().job.unknown,0);
  assert.equal((await f.send('saved',{id:f.id,index:0})).status,410);
});
test('re-pairing or a different credential cannot acknowledge an old job even with the same owner label',async t=>{
  const f=await fixture(t);await f.verify(0);f.tokens.set('Bearer B','owner-A');
  assert.equal((await f.send('saved',{id:f.id,index:0},'Bearer B')).status,410);
  f.tokens.delete('Bearer A');assert.equal((await f.send('saved',{id:f.id,index:0})).status,401);
  assert.equal(f.broker.view().job.saved,0);
});
test('a slow saved request body loses revoked authorization before it can mutate history',async t=>{
  const f=await fixture(t);await f.verify(0);
  const req=new PassThrough(),res=new Response();req.method='POST';req.url='/v3/topdrop/saved';req.headers={authorization:'Bearer A'};
  const pending=f.broker.handle(req,res);f.tokens.delete('Bearer A');req.end(JSON.stringify({id:f.id,index:0}));await pending;
  assert.equal(res.status,401);assert.equal(f.broker.panelRecords('owner-A').length,0);assert.equal(f.broker.job.files[0].saved,false);
});
test('a new drag never lets an old saved receipt touch the new file batch',async t=>{
  const f=await fixture(t);await f.verify(0);f.advance(SAVE_ACK_MS);await f.send('link',{});
  const next=await f.broker.begin(f.files,randomUUID());
  assert.equal((await f.send('saved',{id:f.id,index:0})).status,410);
  assert.equal(f.broker.view().job.id,next.job.id);assert.equal(f.broker.view().job.saved,0);
  assert.equal(f.broker.panelRecords('owner-A')[0].outcome,'unknown');
});
test('files pause still allows metadata-only receipt for an already verified saved file',async t=>{
  const f=await fixture(t);await f.verify(0);f.broker.enabled=false;f.broker.fail(f.broker.job,'files_disabled');
  assert.equal((await f.send('saved',{id:f.id,index:0})).status,200);assert.equal(f.broker.view().job.outcome,'complete');
  assert.equal((await f.send('data',{id:f.id,index:0,stage:'rest'})).status,403);
});

test('verify cannot approve publication after its awaited source check outlives the active job',async t=>{
  const f=await fixture(t);
  assert.equal((await f.send('data',{id:f.id,index:0,stage:'pre'})).status,200);
  const original=fs.promises.stat;
  let reached,release;const entered=new Promise(resolve=>{reached=resolve;}),gate=new Promise(resolve=>{release=resolve;});
  t.mock.method(fs.promises,'stat',async source=>{if(source===f.files[0]){reached();await gate;}return original(source);});
  const pending=f.send('verify',{id:f.id,index:0,sha256:f.broker.job.files[0].digest});
  await entered;f.broker.phone.res.destroy();release();
  assert.equal((await pending).status,410);assert.equal(f.broker.job.files[0].verified,undefined);
  assert.equal(f.broker.view().job.outcome,'not_saved');
});

test('unknown saved receipt may arrive just inside the immutable 120-second window',async t=>{
  const f=await fixture(t);await f.verify(0);const first=f.broker.job.files[0].verifiedAt;
  f.advance(SAVED_RECEIPT_MS-1);assert.equal(f.broker.view().job.outcome,'unknown');
  assert.equal((await f.send('saved',{id:f.id,index:0})).status,200);
  assert.equal(f.broker.view().job.outcome,'complete');assert.equal(f.broker.job.files[0].verifiedAt,first);
});
test('unknown saved receipt at or beyond 120 seconds is expired and duplicate verify cannot extend it',async t=>{
  const f=await fixture(t);await f.verify(0);const first=f.broker.job.files[0].verifiedAt;
  f.clock.now+=SAVE_ACK_MS-1;
  assert.equal((await f.send('verify',{id:f.id,index:0,sha256:f.broker.job.files[0].digest})).status,200);
  assert.equal(f.broker.job.files[0].verifiedAt,first);
  f.advance(SAVED_RECEIPT_MS-(f.clock.now-first));
  const before=fs.readFileSync(f.historyFile),at=f.broker.panelRecords('owner-A')[0].at;
  const expired=await f.send('saved',{id:f.id,index:0});
  assert.equal(expired.status,410);assert.equal(expired.json().error,'saved_receipt_expired');
  assert.equal(f.broker.view().job.outcome,'unknown');assert.equal(f.broker.view().job.confirmed,0);
  f.advance(1);assert.equal((await f.send('saved',{id:f.id,index:0})).status,410);
  assert.equal((await f.send('verify',{id:f.id,index:0,sha256:f.broker.job.files[0].digest})).status,410);
  assert.equal(f.broker.job.files[0].verifiedAt,first);
  assert.deepEqual(fs.readFileSync(f.historyFile),before);assert.equal(f.broker.panelRecords('owner-A')[0].at,at);
});
test('already confirmed saved queries after the window stay read-only and never repersist',async t=>{
  const f=await fixture(t);await f.verify(0);await f.send('saved',{id:f.id,index:0});
  const before=fs.readFileSync(f.historyFile),at=f.broker.panelRecords('owner-A')[0].at,first=f.broker.job.files[0].verifiedAt;
  f.advance(SAVED_RECEIPT_MS*5);
  assert.equal((await f.send('saved',{id:f.id,index:0})).json().saved,true);
  assert.equal((await f.send('saved',{id:f.id,index:0})).json().saved,true);
  assert.equal(f.broker.view().job.outcome,'complete');assert.equal(f.broker.job.files[0].verifiedAt,first);
  assert.deepEqual(fs.readFileSync(f.historyFile),before);assert.equal(f.broker.panelRecords('owner-A')[0].at,at);
});

const flags={notificationsAuthorized:false,notificationsEnabled:false,castActive:false,controlActive:false,accessibilityAuthorized:false};
async function menuPeer(t){
  t.mock.timers.enable({apis:['setInterval','setTimeout']});
  let now=1000;
  const broker=new TopDropBroker(auth=>auth==='Bearer A'?'owner-A':null,{now:()=>now});
  const file=path.join(fs.mkdtempSync(path.join(root,'menu-')),'local.txt');fs.writeFileSync(file,'owned menu');
  const send=async (route,body)=>{
    const req=new PassThrough(),res=new Response();
    req.method='POST';req.url='/v3/topdrop/'+route;req.headers={authorization:'Bearer A'};
    const done=broker.handle(req,res);req.end(JSON.stringify(body));await done;return res;
  };
  t.after(()=>broker.close());
  const link=await send('link',{heartbeat:1,clipboard:1});
  const frames=()=>link.chunks.map(bytes=>JSON.parse(bytes));
  const hello=frames()[0],channel=hello.linkId;
  const ack=(heartbeat,id=channel)=>send('feature-state',{...flags,linkId:id,heartbeat,clipboardEnabled:false,clipboardConsent:''});
  assert.equal((await ack(hello.nonce)).status,200);
  const tick=ms=>{now+=ms;t.mock.timers.tick(ms);};
  return {broker,link,ack,send,file,channel,hello,frames,tick};
}
test('menu requires a fresh proof from the selected strict link before offering names',async t=>{
  const f=await menuPeer(t),drag=randomUUID();
  for(let i=0;i<50;i++)assert.equal(f.broker.view().ready,true);
  assert.equal(f.frames().length,1,'reading the target never probes a phone');
  const pending=f.broker.begin([f.file],drag,f.channel);
  const ping=f.frames().at(-1);
  if(ping.type!=='ping')await pending; // Drain the old non-challenging implementation in regression comparisons.
  assert.equal(ping.type,'ping');assert.notEqual(ping.nonce,f.hello.nonce);
  assert.equal((await f.ack(ping.nonce,randomUUID())).status,409);
  assert.equal((await f.ack(f.hello.nonce)).status,200);
  assert.equal(f.frames().some(x=>x.type==='prepare'),false);
  assert.equal((await f.ack(ping.nonce)).status,200);
  const {job:{id}}=await pending;
  assert.deepEqual(f.frames().map(x=>x.type),['ready','ping','prepare']);
  f.broker.commit(id,drag);
  const data=await f.send('data',{id,index:0,stage:'pre'});
  const sha256=createHash('sha256').update(Buffer.concat(data.chunks)).digest('hex');
  assert.equal((await f.send('verify',{id,index:0,sha256})).status,200);
  assert.equal((await f.send('saved',{id,index:0})).status,200);
  f.tick(90000);assert.equal(f.broker.view().job.outcome,'complete');
});
test('silent phone after opening menu is evicted before prepare and before native call timeout',async t=>{
  const f=await menuPeer(t);
  const stale=[];
  f.broker.on('change',v=>{if(v.job?.state==='canceled'&&v.ready)stale.push(v);});
  const pending=f.broker.begin([f.file],randomUUID(),f.channel);
  f.tick(5000);
  await assert.rejects(pending,e=>e.code==='phone_unresponsive');
  assert.equal(f.broker.view().ready,false);assert.equal(f.link.destroyed,true);
  assert.ok(!Buffer.concat(f.link.chunks).toString().includes('local.txt'));
  assert.equal(f.broker.job.state,'canceled');assert.equal(stale.length,0);
  const next=await f.send('link',{heartbeat:1}),ready=JSON.parse(next.chunks[0]);
  assert.equal((await f.ack(ready.nonce,ready.linkId)).status,200);
  assert.equal(f.broker.view().ready,true);
  await assert.rejects(f.broker.begin([f.file],randomUUID(),f.channel),e=>e.code==='device_changed');
  assert.equal(next.chunks.length,1,'reconnection does not reoffer a file');
});
test('pending confirmation is bound to one batch and does not survive a replacement or pause',async t=>{
  const f=await menuPeer(t);
  const pending=f.broker.begin([f.file],randomUUID(),f.channel);
  const ping=f.frames().at(-1);
  f.broker.cancel(f.broker.job.id);await assert.rejects(pending);
  assert.equal(ping.type,'ping');
  const next=f.broker.begin([f.file],randomUUID(),f.channel);
  const probe=f.frames().at(-1);
  await f.ack(ping.nonce);
  assert.equal(f.frames().some(x=>x.type==='prepare'),false);
  const rejected=assert.rejects(next);
  f.broker.enabled=false;f.broker.fail(f.broker.job,'files_disabled');await rejected;
  f.tick(5000);
  assert.equal(f.link.destroyed,false,'canceled deadline cannot kill the current link');
  assert.equal(f.broker.view().ready,false);f.broker.enabled=true;
  const replaced=f.broker.begin([f.file],randomUUID(),f.channel);
  const expired=assert.rejects(replaced);
  await f.send('link',{heartbeat:1});await expired;
  assert.equal((await f.ack(probe.nonce)).status,409);
  assert.equal(f.frames().some(x=>x.type==='prepare'),false);
});
test('a null previous nonce cannot serve as an authenticated heartbeat',async t=>{
  const f=await menuPeer(t);
  const link=await f.send('link',{heartbeat:1}),ready=JSON.parse(link.chunks[0]);
  assert.equal((await f.ack(null,ready.linkId)).status,409);
  assert.equal(f.broker.view().ready,false);
});
test('committed offer with no file request ends promptly despite healthy feature reports',async t=>{
  const f=await menuPeer(t),drag=randomUUID();
  const {job:{id}}=await f.broker.begin([f.file],drag);f.broker.commit(id,drag);
  f.tick(10000);await f.ack(f.frames().at(-1).nonce);
  assert.equal(f.broker.view().job.state,'committed');
  f.tick(5000);
  assert.equal(f.broker.view().job.outcome,'not_saved');
  assert.equal(f.broker.view().job.error,'phone_not_receiving');
  assert.equal((await f.send('data',{id,index:0,stage:'pre'})).status,410);
  assert.equal(f.broker.view().ready,true);
  const replacement=await f.broker.begin([f.file],randomUUID());
  assert.notEqual(replacement.job.id,id);
});
test('real stage progress replaces the initial deadline, then missing verify expires even with heartbeats',async t=>{
  const f=await menuPeer(t),drag=randomUUID();
  const {job:{id}}=await f.broker.begin([f.file],drag);f.broker.commit(id,drag);
  f.tick(9000);
  assert.equal((await f.send('data',{id,index:0,stage:'pre'})).status,200);
  for(let i=0;i<3;i++){
    f.tick(9000);const ping=f.frames().findLast(x=>x.type==='ping');await f.ack(ping.nonce);
    assert.equal(f.broker.view().job.state,'committed');
  }
  f.tick(4000);
  assert.equal(f.broker.view().job.outcome,'not_saved');
  assert.equal(f.broker.view().job.error,'transfer_stalled');
});
test('verified files keep their full saved receipt window after the shorter progress deadline',async t=>{
  const f=await menuPeer(t),drag=randomUUID();
  const {job:{id}}=await f.broker.begin([f.file],drag);f.broker.commit(id,drag);
  const data=await f.send('data',{id,index:0,stage:'pre'});
  const sha256=createHash('sha256').update(Buffer.concat(data.chunks)).digest('hex');
  assert.equal((await f.send('verify',{id,index:0,sha256})).status,200);
  for(let i=0;i<5;i++){
    f.tick(10000);await f.ack(f.frames().at(-1).nonce);
    assert.equal(f.broker.view().job.state,'committed');
  }
  f.tick(10000);
  assert.equal(f.broker.view().job.outcome,'unknown');
  assert.equal((await f.send('saved',{id,index:0})).status,200);
  assert.equal(f.broker.view().job.outcome,'complete');
});
