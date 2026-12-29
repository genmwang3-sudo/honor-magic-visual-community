import test from 'node:test';
import assert from 'node:assert/strict';
import https from 'node:https';
import {once} from 'node:events';
import {setTimeout as wait} from 'node:timers/promises';
import fs from 'node:fs';
import path from 'node:path';
import {randomBytes,randomUUID,createHash} from 'node:crypto';
import {fileURLToPath} from 'node:url';
import {startDeviceServer} from './device-server.mjs';
import {startPanel} from './panel-server.mjs';
import {jpegDimensions} from './companion-channels.mjs';

const root=path.dirname(fileURLToPath(import.meta.url));
const testRoot=path.resolve(process.env.MAGIC_TEST_ARTIFACTS??path.join(root,'test-artifacts'));
const cert=fs.readFileSync(path.join(testRoot,'localhost-cert.pem'));
const key=fs.readFileSync(path.join(testRoot,'localhost-key.pem'));

function send(port,route,token,data,headers={}){
  const body=Buffer.isBuffer(data)?data:Buffer.from(JSON.stringify(data));
  return new Promise((resolve,reject)=>{
    const request=https.request({host:'127.0.0.1',port,ca:cert,path:route,method:'POST',agent:false,
      headers:{authorization:'Bearer '+token,'content-type':'application/json','content-length':body.length,...headers}},response=>{
      const chunks=[];
      response.on('data',chunk=>chunks.push(chunk));
      response.on('end',()=>resolve({status:response.statusCode,bytes:Buffer.concat(chunks)}));
      response.on('error',reject);
    });
    request.on('error',reject);
    request.end(body);
  });
}
const body=value=>JSON.parse(value.bytes.toString());
const jpegHeader=Buffer.from('ffd8ffc0000b080010002001011100ffd9','hex');

test('real panel keeps data local and handles QR, phone state, offers and snapshot',async()=>{
  const pairKey=randomBytes(32).toString('hex'),device=randomUUID(),directory=fs.mkdtempSync(path.join(testRoot,'panel-'));
  const receiver=await startDeviceServer({host:'127.0.0.1',port:0,key,cert,pairKey,pairExpiresAt:Date.now()+120000,directory});
  let refreshCount=0;
  let downloadsOpened=0;
  let windowTarget;
  const qr=Buffer.from('fixture qr bytes');
  const panel=await startPanel({port:0,assets:path.join(root,'panel'),receiver,getQr:()=>qr,
    openDownloads:()=>downloadsOpened++,refreshPairing:()=>refreshCount++,revokePairing:()=>receiver.revokePairing(),
    openCastWindow:url=>{windowTarget=url;}});
  try{
    const home=await fetch(panel.url+'/');
    assert.equal(home.status,200);
    assert.match(await home.text(),/<title>互传<\/title>/);
    const cookie=home.headers.get('set-cookie').split(';')[0];
    assert.match(cookie,new RegExp('^interconnect_'+new URL(panel.url).port+'='));
    const read=route=>fetch(panel.url+route,{headers:{cookie}});
    const post=(route,headers={},file)=>fetch(panel.url+route,{method:'POST',
      headers:{cookie,origin:panel.url,'x-interconnect-ui':'1',...headers},body:file});
    assert.equal((await fetch(panel.url+'/api/state')).status,401);
    assert.equal((await fetch(panel.url+'/api/state',{headers:{cookie,origin:'http://evil.test'}})).status,403);
    assert.equal((await fetch(panel.url+'/api/state',{headers:{cookie,'sec-fetch-site':'cross-site'}})).status,403);
    assert.equal((await post('/api/pairing/refresh',{'x-interconnect-ui':'no'})).status,403);
    assert.equal((await post('/api/pairing/refresh')).status,200);
    assert.equal(refreshCount,1);
    assert.equal((await post('/api/downloads/open')).status,200);
    assert.equal(downloadsOpened,1);
    assert.equal((await read('/api/pairing-qr.png')).headers.get('content-type'),'image/png');
    assert.equal((await read('/api/cast/state')).status,200);
    assert.match(await (await read('/cast-window')).text(),/id="frame"/);
    assert.equal((await post('/api/cast/window')).status,200);
    assert.equal(windowTarget,panel.url+'/cast-window');
    assert.equal((await read('/api/agenda')).status,200);
    assert.equal((await post('/api/files',{'content-type':'application/octet-stream','x-file-name':'test.txt'},'test')).status,409);
    const first=await send(receiver.port,'/v1/pair',pairKey,{sourceId:device,model:'Synthetic phone',androidApi:33,appVersion:'0.3.0-lab'});
    assert.equal(first.status,200);
    const token=body(first).token;
    const offer=Buffer.from('file staged from local browser');
    assert.equal((await post('/api/files',{'content-type':'application/octet-stream','x-file-name':'..%2Ftest.txt'},offer)).status,422);
    const outgoing=await post('/api/files',{'content-type':'application/octet-stream','x-file-name':encodeURIComponent('测试.txt')},offer);
    assert.equal(outgoing.status,200);
    const ready=await outgoing.json();
    const download=await send(receiver.port,'/v2/files/download',token,{transferId:ready.transferId,offset:0});
    assert.equal(download.status,200);
    assert.deepEqual(download.bytes,offer);
    assert.equal(ready.sha256,createHash('sha256').update(offer).digest('hex'));
    const snapshot={schemaVersion:1,sourceId:device,snapshotId:randomUUID(),sequence:1,generatedAtEpochMs:Date.now(),complete:true,truncated:false,
      window:{startDate:'2026-11-20',endDateExclusive:'2026-11-21',timeZone:'Asia/Singapore',
        startEpochMs:Date.parse('2026-11-20T00:00:00+08:00'),endEpochMs:Date.parse('2026-11-21T00:00:00+08:00')},
      calendars:[{id:'1',displayName:'课程表'}],rowCount:0,instances:[]};
    assert.equal((await send(receiver.port,'/v1/calendar-snapshot',token,snapshot)).status,200);
    assert.equal((await (await read('/api/agenda')).json()).agenda.calendars[0].category,'courses');

    const notices={enabled:true,entries:[{id:'a'.repeat(24),kind:'sms',app:'Messages fixture',title:'',summary:'',at:Date.now()}]};
    assert.equal((await send(receiver.port,'/v1/companion/notifications','invalid',notices)).status,401);
    assert.equal((await send(receiver.port,'/v1/companion/notifications',token,notices,{origin:'http://other'})).status,404);
    assert.equal((await send(receiver.port,'/v1/companion/notifications',token,{...notices,entries:[...notices.entries,...notices.entries]})).status,422);
    assert.equal((await send(receiver.port,'/v1/companion/notifications',token,notices)).status,200);
    const state=await (await read('/api/state')).json();
    assert.equal(state.notifications.entries[0].kind,'sms');
    assert.equal(state.files[0].status,'offered');
    assert.equal(state.device.model,'Synthetic phone');
    assert.ok(!JSON.stringify(state).includes(token));
    assert.ok(!Object.hasOwn(state,'lastSpeed'));
    const history=(data,headers={})=>post('/api/history/remove',{'content-type':'application/json',...headers},JSON.stringify(data));
    assert.equal((await history({scope:'files',all:true},{'x-interconnect-ui':'0'})).status,403);
    assert.equal((await history({scope:'files',all:true,key:'other'})).status,400);
    assert.equal((await history({scope:'call',key:notices.entries[0].id+':'+notices.entries[0].at})).status,404);
    assert.deepEqual(await (await history({scope:'sms',all:true})).json(),{removed:1});
    assert.equal((await send(receiver.port,'/v1/companion/notifications',token,notices)).status,200);
    assert.equal((await (await read('/api/state')).json()).notifications.entries.length,0);
    const reposted={...notices,entries:[{...notices.entries[0],at:notices.entries[0].at+1}]};
    assert.equal((await send(receiver.port,'/v1/companion/notifications',token,reposted)).status,200);
    assert.equal((await (await read('/api/state')).json()).notifications.entries.length,1);
    assert.deepEqual(await (await history({scope:'files',key:'outgoing:'+ready.transferId})).json(),{removed:1});
    assert.equal((await (await read('/api/state')).json()).files.length,0);
    assert.deepEqual((await send(receiver.port,'/v2/files/download',token,{transferId:ready.transferId,offset:0})).bytes,offer);

    const session=randomUUID(),frameHeaders={'content-type':'image/jpeg','x-cast-session':session};
    assert.equal((await send(receiver.port,'/v1/companion/cast/start',token,{session})).status,200);
    assert.equal((await send(receiver.port,'/v1/companion/cast/frame',token,Buffer.from('not a frame'),frameHeaders)).status,422);
    assert.equal((await send(receiver.port,'/v1/companion/cast/frame',token,jpegHeader,{'content-type':'image/jpeg','x-cast-session':randomUUID()})).status,409);
    assert.equal((await send(receiver.port,'/v1/companion/cast/frame',token,jpegHeader,frameHeaders)).status,200);
    const cast=await (await read('/api/cast/state')).json();
    assert.deepEqual({width:cast.width,height:cast.height},{width:32,height:16});
    const frame=await read('/api/cast/frame?rev='+cast.revision);
    assert.deepEqual(Buffer.from(await frame.arrayBuffer()),jpegHeader);
    const streamRoute='/api/cast/stream?generation='+cast.generation;
    assert.equal((await fetch(panel.url+streamRoute)).status,401);
    assert.equal((await read('/api/cast/stream?generation='+(cast.generation+1))).status,404);
    const stream=await read(streamRoute);
    assert.match(stream.headers.get('content-type'),/^multipart\/x-mixed-replace/);
    const streamData=stream.arrayBuffer();
    await new Promise(resolve=>setTimeout(resolve,160));
    const next=Buffer.concat([jpegHeader.subarray(0,2),Buffer.from('ffefc002','hex'),Buffer.alloc(0xc000),jpegHeader.subarray(2)]);
    const final=Buffer.from(next);
    final[12]=0x22;
    assert.equal((await send(receiver.port,'/v1/companion/cast/frame',token,next,frameHeaders)).status,200);
    await new Promise(resolve=>setTimeout(resolve,160));
    assert.equal((await send(receiver.port,'/v1/companion/cast/frame',token,final,frameHeaders)).status,200);
    assert.equal((await post('/api/cast/stop')).status,200);
    const frames=Buffer.from(await streamData);
    assert.ok(frames.includes(jpegHeader));
    assert.ok(frames.includes(next));
    assert.ok(frames.includes(final));
    assert.ok(frames.toString('ascii').endsWith('--interconnect-frame--\r\n'));
    assert.equal((await send(receiver.port,'/v1/companion/cast/frame',token,jpegHeader,frameHeaders)).status,409);

    assert.equal((await post('/api/pairing/revoke')).status,200);
    const cleared=await (await read('/api/state')).json();
    assert.equal(cleared.notifications.entries.length,0);
    assert.equal(cleared.cast.active,false);
    assert.equal(cleared.files.length,0);
    assert.equal((await (await read('/api/agenda')).json()).agenda,null);
  }finally{await Promise.all([panel.close(),receiver.close()]);}
});

test('hidden file and notification records survive a receiver restart and stay scoped to the pairing',async()=>{
  const pairKey=randomBytes(32).toString('hex');
  const directory=fs.mkdtempSync(path.join(testRoot,'history-'));
  const options={host:'127.0.0.1',port:0,key,cert,pairKey,pairExpiresAt:Date.now()+120000,directory,
    credentialCodec:{encode:value=>value,decode:value=>value}};
  const pair={sourceId:randomUUID(),model:'Synthetic phone',androidApi:33,appVersion:'0.3.0-lab'};
  const data={enabled:true,entries:[{id:'b'.repeat(24),kind:'call',app:'Phone fixture',title:'Call',summary:'',at:Date.now()}]};
  let receiver=await startDeviceServer(options);
  try{
    const paired=await send(receiver.port,'/v1/pair',pairKey,pair);
    assert.equal(paired.status,200);
    const token=body(paired).token;
    const textBytes=Buffer.from('transfers are retained');
    const offer=await receiver.offerFromPanel('keep.txt',textBytes.length,[textBytes]);
    assert.equal((await send(receiver.port,'/v1/companion/notifications',token,data)).status,200);
    assert.equal(receiver.removePanelHistory({scope:'files',all:true}),1);
    assert.equal(receiver.removePanelHistory({scope:'call',all:true}),1);
    await receiver.close();

    receiver=await startDeviceServer(options);
    assert.equal(receiver.panelState().files.length,0);
    assert.deepEqual((await send(receiver.port,'/v2/files/download',token,{transferId:offer.transferId,offset:0})).bytes,textBytes);
    assert.equal((await send(receiver.port,'/v1/companion/notifications',token,data)).status,200);
    assert.equal(receiver.panelState().notifications.entries.length,0);

    receiver.revokePairing();
    const refreshed=receiver.refreshPairing();
    const again=body(await send(receiver.port,'/v1/pair',refreshed.pairKey,pair)).token;
    assert.equal((await send(receiver.port,'/v1/companion/notifications',again,data)).status,200);
    assert.equal(receiver.panelState().notifications.entries.length,1);
  }finally{await receiver.close();}
});

test('frame dimensions and size shape reject malformed or oversized imagery',()=>{
  assert.deepEqual(jpegDimensions(jpegHeader),{width:32,height:16});
  const malformed=Buffer.from(jpegHeader);malformed[4]=255;
  assert.equal(jpegDimensions(malformed),null);
  const oversized=Buffer.from(jpegHeader);oversized[9]=16;
  assert.equal(jpegDimensions(oversized),null);
});

test('continuous cast carries 15 fps and admits input only from the active native viewer and viewport', {timeout:15000}, async()=>{
  const pairKey=randomBytes(32).toString('hex'),directory=fs.mkdtempSync(path.join(testRoot,'cast-stream-'));
  const receiver=await startDeviceServer({host:'127.0.0.1',port:0,key,cert,pairKey,pairExpiresAt:Date.now()+120000,directory});
  const nativeKey=randomBytes(32).toString('hex');
  const panel=await startPanel({port:0,assets:path.join(root,'panel'),receiver,getCastWindowKey:()=>nativeKey});
  const session=randomUUID();
  const messages=[];
  let upload, commands, downlink, frameCount=0;
  const watch=receiver.watchCast(cast=>{ if(cast?.frame) frameCount++; });
  const until=async predicate=>{
    for(let attempt=0;attempt<100;attempt++){
      if(predicate()) return;
      await wait(20);
    }
    throw Error('Cast condition timed out');
  };
  try {
    const paired=await send(receiver.port,'/v1/pair',pairKey,{sourceId:randomUUID(),model:'Synthetic phone',androidApi:33,appVersion:'0.3.0-lab'});
    assert.equal(paired.status,200);
    const token=body(paired).token;
    const started=await send(receiver.port,'/v1/companion/cast/start',token,{session,stream:true,control:true});
    assert.deepEqual(body(started),{accepted:true,stream:true,control:true});
    const controlBody=JSON.stringify({session});
    commands=https.request({host:'127.0.0.1',port:receiver.port,ca:cert,path:'/v1/companion/cast/input',
      method:'POST',headers:{authorization:'Bearer '+token,'content-type':'application/json','content-length':Buffer.byteLength(controlBody)}});
    const connected=once(commands,'response');
    commands.end(controlBody);
    [downlink]=await connected;
    assert.equal(downlink.statusCode,200);
    let partial='';
    downlink.setEncoding('utf8');
    downlink.on('error',()=>{});
    downlink.on('data',chunk=>{
      partial+=chunk;
      const lines=partial.split('\n');
      partial=lines.pop();
      for(const line of lines)messages.push(JSON.parse(line));
    });

    upload=https.request({host:'127.0.0.1',port:receiver.port,ca:cert,path:'/v1/companion/cast/stream',
      method:'POST',headers:{authorization:'Bearer '+token,'content-type':'application/x-interconnect-jpeg','x-cast-session':session}});
    upload.setNoDelay(true);
    const completed=once(upload,'response');
    void completed.catch(()=>{});
    const frame=viewport=>{
      const header=Buffer.alloc(8);
      header.writeUInt32BE(jpegHeader.length,0);
      header.writeUInt32BE(viewport,4);
      return Buffer.concat([header,jpegHeader]);
    };
    upload.write(frame(8).subarray(0,3));
    upload.write(frame(8).subarray(3));
    await until(()=>receiver.panelCast().control);
    const state=receiver.panelCast();
    assert.equal(state.viewport,8);
    assert.equal(frameCount,1);
    const pointer={kind:'pointer',generation:state.generation,viewport:8,points:[[.25,.4],[.25,.6]],duration:180};
    const press=(value,headers={})=>fetch(panel.url+'/api/cast/control',{method:'POST',body:JSON.stringify(value),
      headers:{'content-type':'application/json',...headers}});
    const authorized={'x-interconnect-cast-control':nativeKey};
    assert.equal((await press(pointer)).status,403);
    assert.equal((await press(pointer,{...authorized,origin:panel.url})).status,403);
    assert.equal((await press({...pointer,points:[[1.2,.2]]},authorized)).status,422);
    assert.equal((await press({...pointer,viewport:7},authorized)).status,409);
    assert.equal((await press(pointer,authorized)).status,202);
    assert.equal((await press({kind:'text',text:'验收文字🪄',generation:state.generation,viewport:8},authorized)).status,202);
    assert.equal((await press({kind:'key',key:'Backspace',generation:state.generation,viewport:8},authorized)).status,202);
    await until(()=>messages.some(value=>value.kind==='key'));
    assert.deepEqual(messages.filter(value=>value.kind!=='ping'),[
      {kind:'pointer',points:[[.25,.4],[.25,.6]],duration:180,viewport:8},
      {kind:'text',text:'验收文字🪄',viewport:8},{kind:'key',key:'Backspace',viewport:8}
    ]);

    const before=frameCount;
    const startedAt=performance.now();
    for(let i=0;i<30;i++){
      const delay=startedAt+67*(i+1)-performance.now();
      if(delay>0) await wait(delay);
      upload.write(frame(8));
    }
    await until(()=>frameCount>=before+28);
    await wait(50);
    const measured=(frameCount-before)*1000/(performance.now()-startedAt);
    assert.ok(measured>=13,measured+' fps on loopback');
    console.log('Continuous JPEG loopback: '+measured.toFixed(1)+' fps over 30 frames');
    upload.write(frame(9));
    await until(()=>receiver.panelCast().viewport===9);
    assert.equal((await press(pointer,authorized)).status,409);
    upload.end();
    const [response]=await completed;
    assert.equal(response.statusCode,200);
    response.resume();

    receiver.stopCast();
    await until(()=>!receiver.panelCast().active);
    assert.equal((await press({...pointer,viewport:9},authorized)).status,409);
  } finally {
    watch();
    upload?.destroy();
    commands?.destroy();
    downlink?.destroy();
    await Promise.all([panel.close(),receiver.close()]);
  }
});
