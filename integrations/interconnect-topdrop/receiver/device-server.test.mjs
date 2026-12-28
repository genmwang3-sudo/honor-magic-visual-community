import test from 'node:test';
import assert from 'node:assert/strict';
import https from 'node:https';
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {randomUUID,randomBytes,createHash} from 'node:crypto';
import {startDeviceServer,renderPreview} from './device-server.mjs';
import {execFileSync} from 'node:child_process';
import {managedHost} from './managed-host.mjs';
import {windowsCredentialCodec} from './windows-protection.mjs';
const root=path.dirname(fileURLToPath(import.meta.url)),testRoot=path.resolve(process.env.MAGIC_TEST_ARTIFACTS??path.join(root,'test-artifacts'));
const cert=fs.readFileSync(path.join(testRoot,'localhost-cert.pem')),key=fs.readFileSync(path.join(testRoot,'localhost-key.pem'));
const identity=()=>({sourceId:randomUUID(),model:'Synthetic Android',androidApi:36,appVersion:'0.1.0-lab'});
function snapshot(sourceId,sequence=1){return {schemaVersion:1,sourceId,snapshotId:randomUUID(),sequence,generatedAtEpochMs:Date.now(),complete:true,truncated:false,
  window:{startDate:'2026-11-04',endDateExclusive:'2026-11-05',timeZone:'Asia/Singapore',startEpochMs:Date.parse('2026-11-04T00:00:00+08:00'),endEpochMs:Date.parse('2026-11-05T00:00:00+08:00')},calendars:[{id:'1',displayName:'Test'}],rowCount:0,instances:[]};}
function post(server,route,token,value,headers={}){return new Promise((resolve,reject)=>{
  const body=Buffer.from(JSON.stringify(value));
  const req=https.request({host:'127.0.0.1',port:server.port,path:route,method:'POST',ca:cert,agent:false,
    headers:{Authorization:'Bearer '+token,'Content-Type':'application/json','Content-Length':body.length,...headers}},res=>{let data='';res.on('data',c=>data+=c);res.on('end',()=>resolve({status:res.statusCode,body:JSON.parse(data)}));});
  req.on('error',reject);req.end(body);
});}
function config(){return {host:'127.0.0.1',port:0,downloadPort:0,key,cert,pairKey:randomBytes(32).toString('hex'),pairExpiresAt:Date.now()+60000,directory:path.join(testRoot,'lan-'+randomUUID())};}
test('native settings gates protect real paired HTTPS routes and connection state',async()=>{
  const options=config(),device=identity(),server=await startDeviceServer(options);
  try{
    const token=(await post(server,'/v1/pair',options.pairKey,device)).body.token;
    assert.equal(server.nativeDevice().connected,true);
    server.setNativeFeature('calendar',false);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(device.sourceId))).status,403);
    server.setNativeFeature('calendar',true);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(device.sourceId))).status,200);
    server.setNativeFeature('files',false);
    assert.equal((await post(server,'/v1/files/capabilities',token,{})).status,403);
    await assert.rejects(server.offerFromPanel('owned.bin',1,null),/files_disabled/);
    server.setNativeFeature('cast',false);
    assert.equal((await post(server,'/v1/companion/cast/start',token,{})).status,403);
    server.setNativeFeature('input',false);
    assert.throws(()=>server.forwardCastInput({}),/input_disabled/);
    server.setNativeFeature('notifications',false);server.setNativeFeature('phone',false);
    assert.equal(server.panelState().notifications.enabled,false);
    server.setConnectionEnabled(false);
    assert.equal(server.nativeDevice().connected,false);assert.equal(server.panelState().connected,false);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(device.sourceId,2))).status,403);
    server.setConnectionEnabled(true);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(device.sourceId,2))).status,200);
  }finally{await server.close();}
});
test('pair auth, lost acknowledgment retry, one device, snapshot persistence and restart',async()=>{
  const options=config(),device=identity();let server=await startDeviceServer(options);
  try {
    assert.equal((await post(server,'/v1/pair','bad',device)).status,401);
    assert.equal((await post(server,'/v1/calendar-snapshot',options.pairKey,snapshot(device.sourceId))).status,401);
    const first=await post(server,'/v1/pair',options.pairKey,device);assert.equal(first.status,200);const token=first.body.token;
    const retry=await post(server,'/v1/pair',options.pairKey,device);assert.equal(retry.body.token,token);
    assert.equal((await post(server,'/v1/pair',options.pairKey,identity())).status,409);
    assert.equal((await post(server,'/v1/calendar-snapshot',options.pairKey,snapshot(device.sourceId))).status,401);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(randomUUID()))).status,403);
    const s=snapshot(device.sourceId);assert.equal((await post(server,'/v1/calendar-snapshot',token,s)).status,200);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,s)).body.duplicate,true);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,{...snapshot(device.sourceId,2),complete:false})).status,422);
    await server.close();server=await startDeviceServer(options);
    assert.equal(server.state().snapshot.sequence,1);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,s)).body.duplicate,true);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(device.sourceId))).status,409);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(device.sourceId,2))).status,200);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(device.sourceId,3),{Origin:'http://other'})).status,404);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(device.sourceId,3),{'Content-Type':'text/plain'})).status,415);
    assert.equal(JSON.parse(fs.readFileSync(path.join(options.directory,'calendar-cache.json'))).snapshot.sequence,2);
    assert.equal(fs.readFileSync(path.join(options.directory,'status.json'),'utf8').includes(token),false);
    assert.equal(fs.readFileSync(path.join(options.directory,'calendar-preview.html'),'utf8').includes(token),false);
  } finally {await server.close();}
});
test('expired pairing cannot create or recover credentials; simultaneous devices have one winner',async()=>{
  let time=Date.now();const options={...config(),now:()=>time,pairExpiresAt:time+1000};const server=await startDeviceServer(options);
  try {
    const devices=[identity(),identity()];const results=await Promise.all(devices.map(d=>post(server,'/v1/pair',options.pairKey,d)));
    assert.deepEqual(results.map(r=>r.status).sort(),[200,409]);time+=2000;
    assert.equal((await post(server,'/v1/pair',options.pairKey,devices[results.findIndex(r=>r.status===200)])).status,410);
  } finally {await server.close();}
});
test('download service exposes only the package and installation page',async()=>{
  // HTTP download routing is independent of Android packaging. A synthetic .bin
  // fixture keeps these tests runnable while product builds are suspended.
  const payload=path.join(testRoot,'synthetic-download.bin');fs.writeFileSync(payload,'synthetic download routing fixture');
  const options={...config(),apkPath:payload};const server=await startDeviceServer(options);
  const get=route=>new Promise((resolve,reject)=>http.get({hostname:'127.0.0.1',port:server.downloadPort,path:route},res=>{let bytes=0;res.on('data',d=>bytes+=d.length);res.on('end',()=>resolve({status:res.statusCode,bytes}));}).on('error',reject));
  try {assert.equal((await get('/')).status,200);assert.equal((await get('/magic-calendar-lab.apk')).bytes,fs.statSync(options.apkPath).size);
    for(const route of ['/pairing.json','/calendar-cache.json','/../paired-device.json','/v1/pair'])assert.equal((await get(route)).status,404);
  } finally {await server.close();}
});
test('paired HTTPS top-drop routes deliver verified bytes and publish a PC history row',async()=>{
  const options=config(),server=await startDeviceServer(options);let link;
  try {
    const device=identity(),paired=await post(server,'/v1/pair',options.pairKey,device);const token=paired.body.token;
    await new Promise((resolve,reject)=>{
      link=https.request({host:'127.0.0.1',port:server.port,path:'/v3/topdrop/link',method:'POST',ca:cert,agent:false,
        headers:{Authorization:'Bearer '+token,'Content-Type':'application/json','Content-Length':2}},res=>{
          assert.equal(res.statusCode,200);res.on('error',()=>{});res.once('data',chunk=>{assert.match(chunk.toString(),/ready/);resolve();});res.on('data',()=>{});
        });link.on('error',reject);link.end('{}');
    });
    const source=path.join(options.directory,'synthetic-top-source.txt');fs.writeFileSync(source,'verified over paired HTTPS');
    const drag=randomUUID();const {job:{id}}=await server.topdrop.begin([source],drag);
    const bytes=await new Promise((resolve,reject)=>{
      const body=Buffer.from(JSON.stringify({id,index:0,stage:'pre'}));
      const request=https.request({host:'127.0.0.1',port:server.port,path:'/v3/topdrop/data',method:'POST',ca:cert,agent:false,
        headers:{Authorization:'Bearer '+token,'Content-Type':'application/json','Content-Length':body.length}},res=>{
          assert.equal(res.statusCode,200);const chunks=[];res.on('data',b=>chunks.push(b));res.on('end',()=>resolve(Buffer.concat(chunks)));res.on('error',reject);
        });request.on('error',reject);request.end(body);
    });
    assert.deepEqual(bytes,fs.readFileSync(source));server.topdrop.commit(id,drag);
    assert.equal((await post(server,'/v3/topdrop/verify',token,{id,index:0,sha256:createHash('sha256').update(bytes).digest('hex')})).status,200);
    assert.equal((await post(server,'/v3/topdrop/saved',token,{id,index:0})).status,200);
    assert.equal(server.panelState().files.find(row=>row.name==='synthetic-top-source.txt')?.status,'complete');
  }finally{link?.destroy();await server.close();}
});
test('refresh invalidates the old code; revocation survives restart and preserves cache until a new source syncs',async()=>{
  const options=config(),device=identity();let server=await startDeviceServer(options);
  try{
    const refreshed=server.refreshPairing();
    assert.equal((await post(server,'/v1/pair',options.pairKey,device)).status,401);
    const first=await post(server,'/v1/pair',refreshed.pairKey,{...device,appVersion:'0.3.0-lab'});assert.equal(first.status,200);
    const token=first.body.token;
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(device.sourceId,8))).status,200);
    server.revokePairing();assert.equal(server.paired(),false);assert.equal(server.state().snapshot.sequence,8);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(device.sourceId,9))).status,401);
    assert.equal((await post(server,'/v1/pair',refreshed.pairKey,device)).status,410);
    await server.close();server=await startDeviceServer(options);assert.equal(server.paired(),false);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(device.sourceId,9))).status,401);
    const other=identity();const code=server.refreshPairing();const next=await post(server,'/v1/pair',code.pairKey,other);assert.equal(next.status,200);
    assert.equal(server.state().snapshot.sourceId,device.sourceId);
    assert.equal((await post(server,'/v1/calendar-snapshot',next.body.token,snapshot(other.sourceId,1))).status,200);
    assert.equal(server.state().snapshot.sourceId,other.sourceId);assert.equal(server.state().snapshot.sequence,1);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(device.sourceId,10))).status,401);
  }finally{await server.close();}
});
test('an upload authenticated before revocation cannot finish its commit after revocation',async()=>{
  const options=config(),device=identity();const server=await startDeviceServer(options);
  try{
    const paired=await post(server,'/v1/pair',options.pairKey,device);const raw=Buffer.from(JSON.stringify(snapshot(device.sourceId)));
    let request;const result=new Promise((resolve,reject)=>{
      request=https.request({host:'127.0.0.1',port:server.port,path:'/v1/calendar-snapshot',method:'POST',ca:cert,agent:false,
        headers:{Authorization:'Bearer '+paired.body.token,'Content-Type':'application/json','Content-Length':raw.length}},res=>{res.resume();res.on('end',()=>resolve(res.statusCode));});
      request.on('error',reject);request.write(raw.subarray(0,raw.length-1));
    });
    await new Promise(resolve=>setTimeout(resolve,50));server.revokePairing();request.end(raw.subarray(raw.length-1));
    assert.equal(await result,401);assert.equal(server.state(),undefined);
  }finally{await server.close();}
});
test('Windows DPAPI stores no plaintext device token and can resume the paired device after restart',async()=>{
  const host=process.env.MAGIC_TEST_MANAGED_RECEIVER?managedHost(process.env.MAGIC_TEST_MANAGED_RECEIVER):{
    credential:(operation,input)=>execFileSync(process.env.PWSH_PATH??'pwsh.exe',['-NoProfile','-NonInteractive','-File',path.join(root,'protect-data.ps1'),operation],{input,encoding:'utf8',windowsHide:true})
  };
  const codec=windowsCredentialCodec(host);
  const secret='synthetic-'+randomBytes(32).toString('hex');const encrypted=codec.encode(secret);assert.equal(encrypted.includes(secret),false);assert.equal(codec.decode(encrypted),secret);
  const options={...config(),credentialCodec:codec},device=identity();let server=await startDeviceServer(options);
  try{
    const response=await post(server,'/v1/pair',options.pairKey,device);assert.equal(response.status,200);const token=response.body.token;
    const disk=fs.readFileSync(path.join(options.directory,'pairing-state-v2.json'),'utf8');assert.equal(disk.includes(token),false);assert.equal(disk.includes(device.sourceId),false);
    await server.close();server=await startDeviceServer(options);assert.equal(server.paired(),true);
    assert.equal((await post(server,'/v1/calendar-snapshot',token,snapshot(device.sourceId))).status,200);
    server.revokePairing();await server.close();server=await startDeviceServer(options);assert.equal(server.paired(),false);
  }finally{await server.close();}
});
test('local calendar HTML escapes all provider strings',()=>{
  const s=snapshot(randomUUID());s.instances=[{calendarId:'1',eventId:'1',allDay:false,beginEpochMs:s.window.startEpochMs,endEpochMs:s.window.endEpochMs,title:'<script>alert(1)</script>',location:'" onerror="x'}];s.rowCount=1;
  const html=renderPreview({snapshot:s,receivedAtEpochMs:Date.now()});assert.ok(html.includes('\\u003cscript\\u003e'));assert.ok(!html.includes('<script>'));assert.ok(html.includes('default-src'));
});
