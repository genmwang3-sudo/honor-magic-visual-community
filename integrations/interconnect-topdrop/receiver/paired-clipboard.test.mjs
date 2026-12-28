import test from 'node:test';
import assert from 'node:assert/strict';
import {createHash,randomUUID,randomBytes} from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import http from 'node:http';
import https from 'node:https';
import {createInterface} from 'node:readline';
import {PairedClipboard,plainText} from './paired-clipboard.mjs';
import {startDeviceServer} from './device-server.mjs';
import {startNativeTopDrop} from './topdrop.mjs';
import {NativeReceiverSettings} from './native-settings.mjs';

function model(){
  const c={device:randomUUID(),link:randomUUID(),consent:randomUUID(),online:true,capable:true,pcOn:true,phoneOn:true};
  let now=2000,alarms=new Map(),i=0,relay;
  const events=[];
  relay=new PairedClipboard(()=>c,()=>events.push(relay.view('pc'),relay.view('phone')),{
    now:()=>now,timer:fn=>{alarms.set(++i,fn);return i;},clear:id=>alarms.delete(id)});
  const body=(side,fields={})=>({deviceId:c.device,linkId:c.link,epoch:relay.view(side).epoch,id:randomUUID(),seq:1,...fields});
  return {relay,c,body,events,alarms,advance:ms=>{now+=ms;for(const fn of [...alarms.values()])fn();}};
}
test('separate consent, authenticated subscription, stable identity and connection fence every epoch',()=>{
  const {relay,c,body,alarms}=model();
  assert.equal(relay.view('pc').epoch,null);
  assert.equal(alarms.size,0);
  relay.attach(true);
  for(const key of ['online','capable','pcOn','phoneOn']){
    const before=body('phone',{text:'fixture'});
    c[key]=false;relay.changed();
    assert.throws(()=>relay.action('phone','publish',before),/session_changed/);
    c[key]=true;relay.changed();
    assert.notEqual(relay.view('phone').epoch,before.epoch);
    assert.throws(()=>relay.action('phone','publish',before),/session_changed/);
  }
  for(const key of ['consent','device','link']){
    const old=body('pc',{text:'old'});relay.action('pc','publish',old);
    c[key]=randomUUID();relay.changed();
    assert.equal(relay.view('phone').pending,null);assert.equal(alarms.size,0);
    assert.throws(()=>relay.action('pc','publish',old),/session_changed/);
  }
  relay.attach(false);assert.equal(relay.view('pc').epoch,null);
});
test('bounded UTF-8 plain text, no echo, ordering, consume once and TTL with no idle timer',()=>{
  const {relay,body,events,alarms,advance}=model();relay.attach(true);
  for(const text of ['',null,123,'\0','\u007f','\ud800','🍀'.repeat(1025)])assert.equal(plainText(text),false);
  for(const text of ['中\t文\r\n','🍀'.repeat(1024)])assert.equal(plainText(text),true);
  const value='owned one-use payload',e=body('phone',{text:value,seq:2});
  relay.action('phone','publish',e);assert.equal(alarms.size,1);
  assert.deepEqual(relay.action('phone','publish',e),{accepted:false,duplicate:true});
  assert.throws(()=>relay.action('phone','publish',body('phone',{text:'late',seq:1})),/stale_event/);
  assert.throws(()=>relay.action('phone','take',e),/expired/);
  assert.equal(relay.action('pc','take',e).text,value);assert.equal(alarms.size,0);
  assert.throws(()=>relay.action('pc','take',e),/expired/);
  assert.equal(relay.action('pc','publish',body('pc',{text:value})).duplicate,true);
  relay.action('pc','publish',body('pc',{seq:2,text:'latest'}));advance(60000);
  assert.equal(relay.view('phone').pending,null);assert.equal(alarms.size,0);
  assert.ok(events.every(v=>!JSON.stringify(v).includes(value)&&!Object.hasOwn(v,'text')));
});
test('two authenticated endpoints, v23 fallback, revocation and metadata-only event streams',{timeout:20000},async t=>{
  const dir=process.env.MAGIC_TEST_ARTIFACTS;
  const cert=fs.readFileSync(path.join(dir,'localhost-cert.pem')),key=fs.readFileSync(path.join(dir,'localhost-key.pem'));
  const directory=fs.mkdtempSync(path.join(dir,'clipboard-')),events=[];
  const config={host:'127.0.0.1',port:0,downloadPort:0,panelPort:0,directory,cert,key,
    pairKey:randomBytes(32).toString('hex'),pairExpiresAt:Date.now()+60000,onEvent:(...v)=>events.push(v)};
  const device=await startDeviceServer(config);
  const settings=new NativeReceiverSettings({receiver:device,config,directory,pin:'0'.repeat(64),getQr:()=>null});
  const secret=randomBytes(32).toString('hex'),native=await startNativeTopDrop(device.topdrop,{port:0,key:secret,settings});
  const streams=[];
  t.after(async()=>{for(const res of streams)res.destroy();await native.close();await device.close();});
  const phoneUrl='https://127.0.0.1:'+device.port;
  let token=config.pairKey;
  function req(pc,route,body,extra={},stream=false){
    const url=(pc?native.url:phoneUrl)+route;
    const b=body===null?null:Buffer.from(JSON.stringify(body));
    const headers=pc?{'X-Interconnect-Native':secret}:{Authorization:'Bearer '+token};
    return new Promise((resolve,reject)=>{
      const r=(pc?http:https).request(url,{agent:false,ca:cert,method:b?'POST':'GET',
        headers:{...headers,...(b?{'Content-Type':'application/json','Content-Length':b.length}:{}),...extra}},res=>{
        if(stream&&res.statusCode===200){
          streams.push(res);const lines=[];res.on('error',()=>{});
          createInterface({input:res}).on('line',line=>lines.push(JSON.parse(line))).on('error',()=>{});
          resolve(lines);return;
        }
        const parts=[];res.on('data',c=>parts.push(c));res.on('end',()=>{
          const raw=Buffer.concat(parts);
          if(route==='/v3/topdrop/data'&&res.statusCode===200)return resolve(raw);
          resolve({status:res.statusCode,...JSON.parse(raw)});
        });
      });r.on('error',reject);r.end(b);
    });
  }
  const wait=async(fn)=>{const until=Date.now()+3000;let found;while(!(found=fn())){
    if(Date.now()>until)throw Error('missing owned event');await new Promise(r=>setTimeout(r,4));}return found;};
  const sourceId=randomUUID(),pair=await req(false,'/v1/pair',{sourceId,model:'Owned',androidApi:35,appVersion:'0.3.0-lab'});
  assert.equal(pair.status,200);token=pair.token;
  const legacy=await req(false,'/v3/topdrop/link',{heartbeat:1},{},true);
  await wait(()=>legacy.find(x=>x.type==='ready'));
  assert.equal(device.nativeDevice().clipboard.capable,false);
  assert.throws(()=>device.setClipboardOptIn(sourceId,true));
  const pcStream=await req(true,'/events',null,{},true);
  const phoneStream=await req(false,'/v3/topdrop/link',{heartbeat:1,clipboard:1},{},true);
  const ready=await wait(()=>phoneStream.find(x=>x.type==='ready'));
  const features={notificationsAuthorized:false,notificationsEnabled:false,castActive:false,controlActive:false,accessibilityAuthorized:false,
    linkId:ready.linkId,heartbeat:ready.nonce,clipboardEnabled:true,clipboardConsent:randomUUID()};
  assert.equal((await req(false,'/v3/topdrop/feature-state',features)).status,200);
  const settingsState=await req(true,'/settings/state',{});
  assert.equal(settingsState.device.clipboard.pcOn,false);
  const action={action:'clipboard',revision:settingsState.revision,deviceId:sourceId,enabled:true};
  assert.equal((await req(true,'/settings/action',{...action,deviceId:randomUUID()})).status,409);
  assert.equal((await req(true,'/settings/action',action)).status,200);
  const phone=await wait(()=>phoneStream.find(x=>x.type==='clipboard'&&x.epoch));
  const pc=await wait(()=>pcStream.find(x=>x.clipboard?.epoch===phone.epoch));
  assert.equal(pc.clipboard.deviceId,sourceId);

  // The real native menu and phone TLS routes must share the existing consent
  // epoch. Listing a target doesn't offer the files, nor does an old heartbeat.
  const {channel}=(await wait(()=>pcStream.find(x=>x.sendTarget?.channel===ready.linkId))).sendTarget;
  const drag=randomUUID(),bytes=[Buffer.from('owned menu sample'),randomBytes(2001)];
  const paths=bytes.map((value,i)=>{
    const file=path.join(directory,'owned-'+i+'.bin');fs.writeFileSync(file,value);return file;
  });
  const begin=req(true,'/menu-begin',{channel,drag,paths});
  const ping=await wait(()=>phoneStream.findLast(x=>x.type==='ping'&&x.linkId===channel));
  assert.ok(!phoneStream.some(x=>x.type==='prepare'));
  assert.equal((await req(false,'/v3/topdrop/feature-state',{...features,heartbeat:ping.nonce})).status,200);
  const offer=await begin;assert.equal(offer.status,200);
  const id=offer.job.id;
  assert.equal((await req(true,'/menu-commit',{channel,drag,id})).status,200);
  await wait(()=>phoneStream.find(x=>x.type==='commit'&&x.id===id));
  assert.equal(phoneStream.filter(x=>x.type==='prepare').length,1);
  for(const [index,value] of bytes.entries()){
    const data=await req(false,'/v3/topdrop/data',{id,index,stage:'pre'});
    assert.deepEqual(data,value);
    const sha256=createHash('sha256').update(data).digest('hex');
    assert.equal((await req(false,'/v3/topdrop/verify',{id,index,sha256})).verified,true);
    assert.equal((await req(false,'/v3/topdrop/saved',{id,index})).saved,true);
  }
  const done=await wait(()=>pcStream.find(x=>x.job?.id===id&&x.job.state==='complete'));
  assert.equal(done.job.saved,2);assert.equal(done.clipboard.epoch,phone.epoch);
  assert.equal(done.sendTarget.channel,channel);
  const base={epoch:phone.epoch,linkId:ready.linkId,deviceId:sourceId,seq:1},fromPc={...base,id:randomUUID(),text:'owned PC body'},fromPhone={...base,id:randomUUID(),text:'owned phone body'};
  assert.equal((await req(true,'/clipboard/publish',fromPc,{'X-Interconnect-Native':'wrong'})).status,403);
  assert.equal((await req(true,'/clipboard/publish',fromPc,{Origin:'http://synthetic.invalid'})).status,403);
  assert.equal((await req(false,'/v3/topdrop/clipboard/publish',fromPhone,{Authorization:'Bearer wrong'})).status,401);
  assert.equal((await req(true,'/clipboard/publish',{...fromPc,deviceId:randomUUID()})).status,409);
  assert.equal((await req(true,'/clipboard/publish',fromPc)).accepted,true);
  await wait(()=>phoneStream.find(x=>x.pending===fromPc.id));
  assert.equal((await req(false,'/v3/topdrop/clipboard/take',{...base,id:fromPc.id})).text,fromPc.text);
  assert.equal((await req(false,'/v3/topdrop/clipboard/publish',fromPhone)).accepted,true);
  await wait(()=>pcStream.find(x=>x.clipboard?.pending===fromPhone.id));
  assert.equal((await req(true,'/clipboard/take',{...base,id:fromPhone.id})).text,fromPhone.text);
  assert.equal((await req(true,'/clipboard/take',{...base,id:fromPhone.id})).status,410);
  const channelData=JSON.stringify([events,pcStream,phoneStream,await req(true,'/settings/state',{})]);
  for(const text of [fromPhone.text,fromPc.text]){
    assert.ok(!channelData.includes(text));
    for(const entry of fs.readdirSync(directory,{withFileTypes:true}))if(entry.isFile())
      assert.ok(!fs.readFileSync(path.join(directory,entry.name)).includes(Buffer.from(text)));
  }
  device.revokePairing();
  assert.equal((await req(false,'/v3/topdrop/clipboard/publish',fromPhone)).status,401);
  assert.equal((await req(true,'/clipboard/publish',fromPc)).status,409);
});
