import assert from 'node:assert/strict';
import fs from 'node:fs';
import http from 'node:http';
import https from 'node:https';
import tls from 'node:tls';
import path from 'node:path';
import {spawn,execFileSync} from 'node:child_process';
import {createInterface} from 'node:readline';
import {fileURLToPath,pathToFileURL} from 'node:url';
import {X509Certificate,createHash,randomUUID,randomBytes} from 'node:crypto';
import {setTimeout as delay} from 'node:timers/promises';

import {checkAndroidDelivery} from './android-delivery.mjs';

const [batch,frozen,pwsh,java,zxing]=process.argv.slice(2);
const install=path.join(batch,'isolated-install'), component=path.join(install,'companions','interconnect');
const directory=path.join(batch,'owned-data','interconnect','phone');
const dotnet=path.join(install,'dotnet','dotnet.exe'), checks=path.join(batch,'checks','Checks.dll');
const legacyScript=path.join(frozen,'receiver','protect-data.ps1');
const env={...process.env,PATH:path.join(process.env.SystemRoot,'System32'),DOTNET_ROOT:path.dirname(dotnet),DOTNET_ROOT_X64:path.dirname(dotnet),DOTNET_MULTILEVEL_LOOKUP:'0',NODE_OPTIONS:''};
const opts={windowsHide:true,encoding:'utf8',timeout:12000};
const {managedHost}=await import(pathToFileURL(path.join(component,'receiver','managed-host.mjs')));
const managed=managedHost(path.join(component,'receiver'));
const {windowsCredentialCodec}=await import(pathToFileURL(path.join(frozen,'receiver','windows-protection.mjs')));
const oldCodec=windowsCredentialCodec(pwsh);
const {startDeviceServer:oldServer}=await import(pathToFileURL(path.join(frozen,'receiver','device-server.mjs')));
const read=name=>fs.readFileSync(path.join(directory,name));
const write=(name,value)=>fs.writeFileSync(path.join(directory,name),value);
const json=name=>JSON.parse(read(name));
const digest=bytes=>createHash('sha256').update(bytes).digest('hex');
const cert=read('server-cert.pem'), x509=new X509Certificate(cert);
const peer=digest(x509.publicKey.export({format:'der',type:'spki'}));
const device={sourceId:randomUUID(),token:randomBytes(32).toString('hex'),model:'Owned v22 fixture',androidApi:33,appVersion:'0.3.0-lab',pairedAtEpochMs:Date.now()};
const config=JSON.stringify({host:'192.168.42.10',port:18451,deviceName:'Owned test',filesV1Only:false,pwshPath:path.join(batch,'must-never-run.exe'),preservedSetting:'original'});
const result={};
function pass(name){result[name]=true;}
function oldCredential(op,input){
  try{return execFileSync(pwsh,['-NoLogo','-NoProfile','-NonInteractive','-File',legacyScript,op],{...opts,input});}
  catch{throw Error('legacy credential operation failed');}
}
function bounded(promise,milliseconds,label){
  let timer;const limit=new Promise((_,reject)=>{timer=setTimeout(()=>reject(Error(label)),milliseconds);});
  return Promise.race([promise,limit]).finally(()=>clearTimeout(timer));
}
function invoke(url,route,body,{native,bearer,tlsCert}={}){
  const target=new URL(route,url);
  assert.equal(target.hostname,'127.0.0.1','fixture must only contact loopback');
  const bytes=Buffer.from(JSON.stringify(body));
  const options={method:'POST',agent:false,headers:{'Content-Type':'application/json','Content-Length':bytes.length}};
  if(native!==undefined)options.headers['X-Interconnect-Native']=native;
  if(bearer!==undefined)options.headers.Authorization='Bearer '+bearer;
  if(tlsCert)Object.assign(options,{ca:tlsCert,rejectUnauthorized:true,servername:'',
    checkServerIdentity:(_,presented)=>tls.checkServerIdentity('192.168.42.10',presented)||
      (digest(presented.raw)!==digest(new X509Certificate(tlsCert).raw)?Error('certificate pin mismatch'):undefined)});
  return new Promise((resolve,reject)=>{
    const req=(tlsCert?https:http).request(target,options,res=>{
      const chunks=[];res.on('data',c=>chunks.push(c));res.on('error',reject);
      res.on('end',()=>{try{resolve({status:res.statusCode,data:JSON.parse(Buffer.concat(chunks))});}catch(error){reject(error);}});
    });
    req.setTimeout(3500,()=>req.destroy(Error('owned request timeout')));req.on('error',reject);req.end(bytes);
  });
}
function launch(expected=peer,location=directory){
  const proc=spawn(dotnet,[checks,'session',component,location,expected],{env,windowsHide:true,stdio:['pipe','pipe','pipe']});
  const lines=createInterface({input:proc.stdout})[Symbol.asyncIterator]();
  const done=new Promise((resolve,reject)=>{proc.once('error',reject);proc.once('exit',code=>resolve(code));});
  proc.stdin.on('error',()=>{}); // An early exit can close an owned pipe before a queued write.
  let diagnostic='';proc.stderr.on('data',part=>{if(diagnostic.length<300)diagnostic+=part.toString();});
  return {proc,done,async line(expectedLine){
    const line=await bounded(lines.next(),18000,'no launcher signal');
    assert.ok(!line.done&&line.value===expectedLine,'missing '+expectedLine+' signal. '+diagnostic.replace(/[^A-Za-z _.-]/g,'').slice(0,100));
  }};
}
async function unavailable(key,url){
  const deadline=Date.now()+5000;
  while(Date.now()<deadline){
    try{await invoke(url,'/settings/state',{},{native:key});}catch(error){if(['ECONNREFUSED','ECONNRESET','EPIPE'].includes(error.code))return;throw error;}
    await delay(50);
  }
  throw Error('owned receiver still listening');
}
const text='互联 · Stage A\n'+randomUUID()+' 😀';
assert.ok(managed.credential('unprotect',oldCredential('Protect',text))===text,'r5 CurrentUser to managed');
assert.ok(oldCredential('Unprotect',managed.credential('protect',text))===text,'managed CurrentUser to r5');
assert.throws(()=>managed.credential('unprotect','invalid'),/credential_operation_failed/);
assert.ok(path.isAbsolute(managed.downloads()),'registered Downloads is an absolute resolved path');
pass('dpapiBothDirectionsUnicodeAndFailure');pass('knownDownloadsQuery');
write('pairing-state-v2.json',JSON.stringify({codec:'windows-dpapi',protected:oldCredential('Protect',JSON.stringify({paired:device}))}));
write('config.json',config);
const snapshots=['config.json','server-cert.pem','server-key.dpapi','pairing-state-v2.json'];
const originals=Object.fromEntries(snapshots.map(name=>[name,digest(read(name))]));
write('topdrop-native.json',JSON.stringify({url:'http://127.0.0.1:1',protected:oldCredential('Protect',randomBytes(32).toString('hex'))}));
write('receiver.pid','2147483647');
write('pairing.json',JSON.stringify({previous:true}));
const controls=['topdrop-native.json','receiver.pid','pairing.json'];
const controlBefore=Object.fromEntries(controls.map(name=>[name,digest(read(name))]));
function unchanged(){
  assert.ok(snapshots.every(name=>digest(read(name))===originals[name]),'original private records must remain byte-identical');
  assert.ok(controls.every(name=>digest(read(name))===controlBefore[name]),'original control records must remain byte-identical');
}
const wrong=launch('9'.repeat(64));wrong.proc.stdin.end();
assert.notEqual(await bounded(wrong.done,12000,'wrong peer did not exit'),0);unchanged();pass('wrongPeerFailsBeforeAdoption');
for(const mode of ['cancel','invalid-decision','launcher-crash']){
  const provisional=launch();let descriptor,key;
  try{
    await provisional.line('ready');descriptor=json('topdrop-native.json');key=managed.credential('unprotect',descriptor.protected);
    assert.equal((await invoke(descriptor.url,'/settings/state',{},{native:key})).status,200);
    const second=launch();second.proc.stdin.end();
    assert.notEqual(await bounded(second.done,12000,'concurrent launcher'),0);
    assert.equal((await invoke(descriptor.url,'/settings/state',{},{native:key})).status,200);
    if(mode==='launcher-crash')provisional.proc.kill();else provisional.proc.stdin.end(mode==='cancel'?'':'wrong\n');
    assert.notEqual(await bounded(provisional.done,8000,'unadopted receiver'),0);
    await unavailable(key,descriptor.url);unchanged();
    pass({cancel:'preAdoptionEofRollsBack','invalid-decision':'invalidDecisionRollsBack','launcher-crash':'launcherExitReleasesNodeAndRestoresControlFiles'}[mode]);
  }finally{provisional.proc.stdin.end();await bounded(provisional.done,9000,'provisional cleanup');}
}
pass('concurrentStartLeavesOriginalReceiverAlone');
for(const pairDuringStartup of [false,true]){
  const data=path.join(batch,pairDuringStartup?'new-pair':'new-cancel');
  const session=path.join(data,'interconnect','phone');
  fs.mkdirSync(data,{recursive:true});
  fs.writeFileSync(path.join(data,'interconnect-interface.json'),JSON.stringify({Id:'stage-a-owned-nic',Name:'Owned Wi-Fi',Host:'192.168.42.10',Index:2}));
  const owned=launch('-',session);
  const peek=name=>fs.readFileSync(path.join(session,name));
  try{
    await owned.line('ready');
    if(pairDuringStartup){
      const qr=JSON.parse(peek('pairing.json'));
      const {sourceId,model,appVersion,androidApi}=device;
      const response=await invoke(qr.endpoint,'/v1/pair',{sourceId,model,appVersion,androidApi},{bearer:qr.pairKey,tlsCert:peek('server-cert.pem')});
      assert.equal(response.status,200,'new pairing accepted with the active QR');
    }
    owned.proc.stdin.end();assert.notEqual(await bounded(owned.done,10000,'fresh cancellation'),0);
    for(const file of ['config.json','server-key.dpapi','server-cert.pem','pairing-state-v2.json'])
      assert.equal(fs.existsSync(path.join(session,file)),pairDuringStartup,'fresh cancellation '+file);
    for(const file of ['receiver.pid','topdrop-native.json','pairing.json','status.json'])
      assert.equal(fs.existsSync(path.join(session,file)),false,'withdraw provisional '+file);
    if(pairDuringStartup)assert.ok(JSON.parse(oldCodec.decode(JSON.parse(peek('pairing-state-v2.json')).protected)).paired.sourceId===device.sourceId);
    pass(pairDuringStartup?'pairCompletedDuringCancellationRemainsRecoverable':'unusedFreshIdentityAndEndpointsWithdrawn');
  }finally{owned.proc.stdin.end();await bounded(owned.done,9000,'fresh fixture cleanup');}
}
const active=launch();let local,key,stopSent=false;
try{
  await active.line('ready');local=json('topdrop-native.json');key=oldCodec.decode(local.protected);
  assert.equal((await invoke(local.url,'/settings/state',{},{native:'invalid'})).status,403);
  const state=await invoke(local.url,'/settings/state',{},{native:key});
  assert.ok(state.status===200&&state.data.paired&&state.data.device.id===device.sourceId&&state.data.peerId===peer);
  active.proc.stdin.write('adopt\r\n');await active.line('adopted');
  assert.equal(await bounded(active.done,5500,'managed launcher did not exit after adoption'),0);
  const second=launch();second.proc.stdin.end();
  assert.notEqual(await bounded(second.done,12000,'second launcher after adoption'),0);
  assert.equal((await invoke(local.url,'/settings/state',{},{native:key})).status,200);
  pass('recordedLiveChildNotReplaced');
  pass('authenticatedStatePrecedesAdoption');pass('receiverOutlivesTransientLauncher');
  await checkAndroidDelivery(batch,install,state.data,java,zxing);
  pass('decodedQrAndSettingsServeExactSignedApk');
  const current=json('config.json'),target='https://127.0.0.1:'+current.port+'/';
  assert.ok(!Object.hasOwn(current,'pwshPath')&&current.preservedSetting==='original');
  for(const protocol of ['files-chunk-v1','files-stream-v2']){
    const response=await invoke(target,'/v1/files/capabilities',{protocols:[protocol]},{bearer:device.token,tlsCert:cert});
    assert.ok(response.status===200&&response.data.protocol===protocol);
  }
  assert.equal((await invoke(target,'/v1/files/capabilities',{protocols:['files-chunk-v1']},{bearer:'invalid',tlsCert:cert})).status,401);
  const day=Date.UTC(2026,10,4);
  const calendar={schemaVersion:1,sourceId:device.sourceId,snapshotId:randomUUID(),sequence:1,generatedAtEpochMs:Date.now(),complete:true,truncated:false,
    window:{startDate:'2026-11-04',endDateExclusive:'2026-11-05',timeZone:'UTC',startEpochMs:day,endEpochMs:day+86400000},calendars:[{id:'1',displayName:'Owned'}],rowCount:0,instances:[]};
  assert.equal((await invoke(target,'/v1/calendar-snapshot',calendar,{bearer:device.token,tlsCert:cert})).status,200);
  pass('oldPhoneTokenAndPinnedCertificateFileNegotiation');pass('calendarThroughSameTlsIdentity');
  const latest=await invoke(local.url,'/settings/state',{},{native:key});
  const paused=await invoke(local.url,'/settings/action',{action:'disconnect',deviceId:device.sourceId,revision:latest.data.revision},{native:key});
  assert.equal(paused.status,200,'manual pause');
  assert.equal((await invoke(target,'/v1/files/capabilities',{protocols:['files-chunk-v1']},{bearer:device.token,tlsCert:cert})).status,403);
  pass('manualPauseRejectsPhoneRequests');
  assert.equal((await invoke(local.url,'/settings/action',{action:'stop'},{native:'invalid'})).status,403);
  const systemPowerShell=path.join(process.env.SystemRoot,'System32','WindowsPowerShell','v1.0','powershell.exe');
  const maintenance=fileURLToPath(new URL('./StopOwnedFixture.ps1',import.meta.url));
  execFileSync(systemPowerShell,['-NoProfile','-NonInteractive','-File',maintenance,'-Batch',batch,'-ReceiverId',read('receiver.pid').toString()],
    {encoding:'utf8',timeout:22000,windowsHide:true});
  stopSent=true;pass('systemWindowsPowerShellStopsExactManagedReceiver');
  await unavailable(key,local.url);pass('authenticatedMaintenanceStop');
}finally{
  active.proc.stdin.end();
  if(!stopSent&&local&&key)await invoke(local.url,'/settings/action',{action:'stop'},{native:key}).catch(()=>{});
  await bounded(active.done,10000,'active cleanup');
}
assert.ok(snapshots.slice(1).every(name=>digest(read(name))===originals[name]));
// Use the real frozen r5 server and its DPAPI codec against the same retained data.
// Bind only loopback. The frozen installer/desktop are not run.
let rollback;
try{
  const binding=JSON.parse(oldCodec.decode(json('pairing-state-v2.json').protected));
  assert.ok(binding.paired.sourceId===device.sourceId&&binding.paired.token===device.token);
  rollback=await oldServer({host:'127.0.0.1',port:0,downloadPort:0,key:oldCodec.decode(read('server-key.dpapi').toString()),cert,
    pairKey:randomBytes(32).toString('hex'),pairExpiresAt:Date.now()+60000,directory,credentialCodec:oldCodec,downloadDirectory:path.join(batch,'owned-downloads')});
  const response=await invoke('https://127.0.0.1:'+rollback.port,'/v1/files/capabilities',{protocols:['files-chunk-v1']},{bearer:device.token,tlsCert:cert});
  assert.ok(response.status===200&&response.data.protocol==='files-chunk-v1');
  assert.ok(rollback.panelAgenda()!=null,'r5 can read calendar written by new host');
  pass('frozenR5ServerReadsPairKeyCalendarAfterRollback');
}finally{if(rollback)await rollback.close();}
fs.writeFileSync(path.join(batch,'lifecycle.json'),JSON.stringify({allPass:true,checks:result},null,2));
console.log(Object.keys(result).length+' owned lifecycle checks passed');
