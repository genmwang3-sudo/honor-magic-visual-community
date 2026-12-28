import test from 'node:test';
import assert from 'node:assert/strict';
import {randomBytes,randomUUID,createHash,X509Certificate} from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import http from 'node:http';
import https from 'node:https';
import {PassThrough} from 'node:stream';
import {EventEmitter} from 'node:events';
import {PeerIdentity,peerId,signProof,verifyProof,privateAddress,handlePeerProbe} from './peer-identity.mjs';
import {networkRequest,compatiblePorts,moveListeners,updateListeners} from './receiver-network.mjs';
import {TopDropBroker,PHONE_FRESH_MS,startNativeTopDrop} from './topdrop.mjs';
import {startDeviceServer} from './device-server.mjs';
import {NativeReceiverSettings} from './native-settings.mjs';
import {startPanel} from './panel-server.mjs';
import {publishEndpointCodes,qrPng} from './qr-png.mjs';
import {fileURLToPath} from 'node:url';

test('paused listener preserves authenticated settings, web panel and event stream without a stale LAN endpoint',async t=>{
  const directory=path.join(root,'pause-'+randomUUID()),nativeKey=randomBytes(32).toString('hex');
  const receiver=await startDeviceServer({host:'127.0.0.1',port:0,key,cert,pairKey:randomBytes(32).toString('hex'),pairExpiresAt:Date.now()+60000,directory});
  const panel=await startPanel({port:0,assets:fileURLToPath(new URL('./panel/',import.meta.url)),receiver});
  const config={host:receiver.host,interfaceId:'owned',interfaceName:'Fixture',panelPort:Number(new URL(panel.url).port)};
  const settings=new NativeReceiverSettings({receiver,config,directory,pin:'a'.repeat(64),getQr:()=>Buffer.from('test')});
  const native=await startNativeTopDrop(receiver.topdrop,{port:0,key:nativeKey,settings,onNetworkUpdate:async()=>{await receiver.pauseNetwork();return {paused:true};}});
  const headers={'X-Interconnect-Native':nativeKey}, stop=new AbortController();
  t.after(async()=>{stop.abort();await native.close();await panel.close();await receiver.close();});
  const call=(route,auth=headers)=>fetch(native.url+route,{method:'POST',headers:auth,body:'{}'});
  const cookie=(await fetch(panel.url)).headers.get('set-cookie').split(';')[0];
  assert.equal((await call('/network/update',{})).status,403);
  assert.equal((await call('/settings/state')).status,200);
  assert.equal((await fetch(panel.url+'/api/state')).status,401);
  const stream=await fetch(native.url+'/events',{headers,signal:stop.signal});
  const reader=stream.body.getReader();await reader.read();
  const pause=await call('/network/update');
  const response=await call('/settings/state');
  const web=await fetch(panel.url+'/api/state',{headers:{cookie}});
  assert.deepEqual({pause:pause.status,settings:response.status,panel:web.status},{pause:200,settings:200,panel:200});
  const offline=await response.json(),view=await web.json();
  assert.equal(offline.running,true);assert.equal(offline.listening,false);assert.equal(offline.ready,false);
  assert.equal(offline.address,null);assert.equal(offline.host,null);assert.equal(offline.port,null);assert.equal(offline.qr,null);assert.equal(offline.expires,0);
  assert.equal(offline.peerId,receiver.peerId);assert.equal(offline.interfaceId,config.interfaceId);
  assert.equal(view.host,null);assert.equal(view.port,null);assert.equal(view.pairingExpires,0);
  assert.equal((await reader.read()).done,false);
  assert.equal((await call('/network/update')).status,200);
});

const root=path.resolve(process.env.MAGIC_TEST_ARTIFACTS??'test-artifacts');
const cert=fs.readFileSync(path.join(root,'localhost-cert.pem')),key=fs.readFileSync(path.join(root,'localhost-key.pem'));
const token=randomBytes(32).toString('hex'),sourceId=randomUUID(),endpoint='https://192.168.50.2:18451';
const request=()=>({nonce:randomBytes(32).toString('hex'),sourceId});

test('RFC1918 recovery requires the actual address on the authorized interface',()=>{
  for(const host of ['10.0.2.2','172.16.1.1','172.31.255.254','192.168.1.10']){
    const config={interfaceId:'original'}, target={interfaceId:'original',interfaceName:'Wi-Fi',host};
    const nics={'Wi-Fi':[{address:host,family:'IPv4',internal:false}]};
    assert.deepEqual(networkRequest(config,target,nics),target);
    assert.throws(()=>networkRequest(config,{...target,interfaceId:'other'},nics),/interface_not_authorized/);
    assert.throws(()=>networkRequest(config,target,{}),/interface_address_unavailable/);
  }
});

test('probe binds a fresh nonce, old credential, SPKI identity and exact endpoint; never returns the credential',()=>{
  let pair={sourceId,token},now=1000;
  const identity=new PeerIdentity({certificate:cert,getPair:()=>pair,getEndpoint:()=>endpoint,now:()=>now});
  const q=request(),proof=identity.challenge(q,'192.168.50.3');
  assert.equal(proof.peerId,createHash('sha256').update(new X509Certificate(cert).publicKey.export({type:'spki',format:'der'})).digest('hex'));
  assert.ok(verifyProof(token,q,proof,endpoint));
  assert.ok(!JSON.stringify(proof).includes(token));
  assert.ok(!verifyProof(token,request(),proof,endpoint),'an old nonce cannot confirm a new candidate');
  assert.ok(!verifyProof('b'.repeat(64),q,proof,endpoint));
  for(const change of [{peerId:'a'.repeat(64)},{sourceId:randomUUID()},{endpoint:'https://192.168.50.2:18453'},{version:2}])assert.ok(!verifyProof(token,q,{...proof,...change},endpoint));
  pair=null;assert.equal(identity.challenge(request(),'192.168.50.3'),null,'revocation cannot be healed by discovery');
  assert.equal(peerId(cert),proof.peerId);
});
test('identity proof has bounded request, address and port policy',()=>{
  let now=0;const identity=new PeerIdentity({certificate:cert,getPair:()=>({sourceId,token}),getEndpoint:()=>endpoint,now:()=>now});
  for(let i=0;i<12;i++)assert.ok(identity.challenge(request(),'192.168.50.3'));
  assert.throws(()=>identity.challenge(request(),'192.168.50.3'),e=>e.status===429);now=60000;assert.ok(identity.challenge(request(),'192.168.50.3'));
  assert.equal(signProof('ab'.repeat(32),'cd'.repeat(32),'01'.repeat(32),'00112233-4455-6677-8899-aabbccddeeff',endpoint),'524b740dbb55e1cbc67588b5d5138543f3408422cad0647325132515fd24738a');
  for(const host of ['127.0.0.1','0.0.0.0','8.8.8.8','192.168.050.2','192.168.1.999','100.64.1.2'])assert.equal(privateAddress(host),false);
  for(const host of ['10.0.0.2','172.16.0.1','172.31.255.2','192.168.1.2'])assert.equal(privateAddress(host),true);
  assert.throws(()=>signProof(token,request().nonce,peerId(cert),sourceId,'https://192.168.50.2:19999'));
  assert.throws(()=>signProof(token,request().nonce,peerId(cert),sourceId,'https://8.8.8.8:18451'));
  assert.throws(()=>signProof(token,request().nonce,peerId(cert),sourceId,'https://192.168.050.2:18451'));
});
test('production probe handler accepts no bearer, binds TLS identity, and rejects foreign/revoked peers on owned TLS',async t=>{
  let pair={sourceId,token};const identity=new PeerIdentity({certificate:cert,getPair:()=>pair,getEndpoint:()=>endpoint});
  const server=https.createServer({key,cert},(req,res)=>handlePeerProbe(identity,req,res));await new Promise(r=>server.listen(0,'127.0.0.1',r));
  t.after(async()=>{server.closeAllConnections();await new Promise(r=>server.close(r));});
  const post=(body,headers={})=>new Promise((resolve,reject)=>{const raw=JSON.stringify(body);const req=https.request({host:'127.0.0.1',port:server.address().port,path:'/v3/peer/probe',method:'POST',ca:cert,agent:false,headers:{'Content-Length':Buffer.byteLength(raw),'Content-Type':'application/json',...headers}},res=>{let text='';res.on('data',b=>text+=b);res.on('end',()=>resolve({status:res.statusCode,body:text?JSON.parse(text):null}));});req.on('error',reject);req.end(raw);});
  const q=request(),ok=await post(q);assert.equal(ok.status,200);assert.ok(verifyProof(token,q,ok.body,endpoint));
  assert.equal((await post(request(),{Authorization:'Bearer '+token})).status,403);
  assert.equal((await post({...request(),sourceId:randomUUID()})).status,401);
  assert.equal((await post({padding:'a'.repeat(2000)})).status,413);
  pair=null;assert.equal((await post(request())).status,401);
});
test('network changes keep the authorized NIC, reject foreign and virtual interfaces, and retain compatible ports',()=>{
  const config={host:'192.168.50.2',interfaceId:'owned',interfaceName:'Wi-Fi'};
  const nics={'Wi-Fi renamed':[{address:'192.168.50.4',family:'IPv4',internal:false}]};
  assert.deepEqual(networkRequest(config,{host:'192.168.50.4',interfaceId:'owned',interfaceName:'Wi-Fi renamed'},nics),{host:'192.168.50.4',interfaceId:'owned',interfaceName:'Wi-Fi renamed'});
  assert.throws(()=>networkRequest(config,{host:'192.168.50.4',interfaceId:'foreign',interfaceName:'Wi-Fi renamed'},nics));
  assert.throws(()=>networkRequest(config,{host:'192.168.50.8',interfaceId:'owned',interfaceName:'Wi-Fi renamed'},nics));
  assert.throws(()=>networkRequest({}, {host:'192.168.50.4',interfaceId:'owned',interfaceName:'Wi-Fi renamed'},nics));
  assert.equal(networkRequest(config,{host:null,interfaceId:'owned',interfaceName:'Wi-Fi'},{}).host,null);
  assert.deepEqual(compatiblePorts(18453),[18453,18443,18444,18445,18449,18451]);
});

test('authenticated follow mode verifies the new physical NIC, pauses on conflict and retries without changing identity',async()=>{
  const config={host:'192.168.50.2',port:18451,interfaceId:'wireless',interfaceName:'Wi-Fi'};
  const peer='4'.repeat(64),body={host:'10.0.0.9',interfaceId:'wired',interfaceName:'Ethernet',followLan:true,peerId:peer};
  const record={family:'IPv4',address:body.host,internal:false};
  let nics={Ethernet:[record]},verified=0,conflict=true,denied=false;
  const attempts=[],saved=[];
  const server={host:config.host,port:config.port,peerId:peer,listening:true,downloadPort:18088,
    async pauseNetwork(){this.listening=false;},
    async rebind(host,port){
      assert.equal(this.listening,false);attempts.push(port);
      if(conflict||port===18451)throw Object.assign(Error('occupied'),{code:'EADDRINUSE'});
      this.host=host;this.port=port;return {host,port};
    },
    networkCommitted(){assert.deepEqual(saved.at(-1),config);this.listening=true;}
  };
  const update=(request=body)=>updateListeners({config,server,body:request,interfaces:()=>nics,
    async verify(candidate){++verified;assert.equal(server.listening,false);if(denied)throw Error('wrong NIC');assert.equal(candidate.host,request.host);},
    commit:value=>saved.push(value)});
  await assert.rejects(update({...body,followLan:false}),{status:403});
  await assert.rejects(update({...body,peerId:'5'.repeat(64)}),{status:403});
  await assert.rejects(update({...body,host:'0.0.0.0'}),{status:422});
  await assert.rejects(update({...body,interfaceName:'WireGuard Virtual'}),{status:422});
  nics.Other=[record];await assert.rejects(update(),{status:422});delete nics.Other;
  assert.equal(server.listening,true);assert.equal(verified,0);assert.equal(attempts.length,0);
  denied=true;await assert.rejects(update(),{status:422});denied=false;
  assert.equal(server.listening,false);assert.equal(attempts.length,0);
  await assert.rejects(update(),{status:409,code:'interconnect_port_busy'});
  assert.deepEqual(attempts,compatiblePorts(18451));assert.equal(config.interfaceId,'wireless');
  assert.equal(server.listening,false);assert.equal(saved.at(-1),null);
  conflict=false;
  const online=await update();
  assert.deepEqual(online,{paused:false,host:body.host,port:18443,peerId:peer,interfaceId:'wired'});
  assert.equal(config.host,server.host);assert.equal(config.interfaceId,'wired');assert.equal(server.listening,true);
  const count=attempts.length;
  await update();assert.equal(attempts.length,count,'no socket churn for repeated notifications');
  await update({...body,interfaceId:'new-id'});
  assert.equal(attempts.length,count+1,'same IP on a different NIC still retires old connections');
  assert.equal(config.interfaceId,'new-id');
  const paused=await update({...body,host:null,interfaceId:'new-id'});
  assert.equal(paused.paused,true);assert.equal(server.listening,false);
  assert.equal((await update()).peerId,peer);
});

test('USB-only rebind is rechecked by the managed host and leaves no LAN fallback',async ()=>{
  const peer='b'.repeat(64), config={host:'192.168.1.7',interfaceId:'wlan',interfaceName:'Wifi'};
  const body={host:'192.168.42.9',interfaceId:'usb-id',interfaceName:'Ethernet',followLan:true,peerId:peer,usbOnly:true};
  const server={...config,peerId:peer,port:18451,listening:true,async pauseNetwork(){this.listening=false;},
    async rebind(host,port){this.host=host;return {host,port};}, networkCommitted(){this.listening=true;}};
  const interfaces=()=>({Ethernet:[{family:'IPv4',address:body.host,internal:false}]});
  let permit=false, seen=0;
  const update=request=>updateListeners({config,body:request,server,interfaces,commit(){},
    async verify(next,usbOnly){seen++;assert.equal(usbOnly,true);assert.equal(next.interfaceId,'usb-id');if(!permit)throw Error('USB removed');}});
  await assert.rejects(update({...body,usbOnly:'true'}),{status:422});
  await assert.rejects(update({...body,followLan:false}),{status:403});
  await assert.rejects(update({...body,peerId:'a'.repeat(64)}),{status:403});
  assert.equal(seen,0);
  await assert.rejects(update(body),{status:422});
  assert.equal(server.listening,false);assert.equal(config.interfaceId,'wlan');
  permit=true;
  assert.equal((await update(body)).host,body.host);
  assert.equal(seen,2);assert.equal(server.listening,true);
  assert.equal((await update({...body,host:null})).paused,true);
  assert.equal(server.listening,false);
  body.host='172.25.42.2';
  assert.equal((await update(body)).host,body.host);
  assert.equal(seen,3);assert.equal(server.peerId,peer);
});

test('production pause and recovery keep local settings usable and preserve a previous pairing and manual pause',async t=>{
  const directory=path.join(root,'resume-'+randomUUID());fs.mkdirSync(directory);
  const pairFile=path.join(directory,'pairing-state-v2.json');
  const stored=JSON.stringify({codec:'test-plaintext',value:{paired:{sourceId,token,model:'fixture',androidApi:35}}});
  fs.writeFileSync(pairFile,stored);
  const receiver=await startDeviceServer({host:'127.0.0.1',port:0,key,cert,pairKey:randomBytes(32).toString('hex'),pairExpiresAt:Date.now()+60000,directory});
  t.after(()=>receiver.close());
  const config={host:'127.0.0.1',interfaceId:'initial',interfaceName:'old',port:receiver.port,downloadPort:receiver.downloadPort};
  const pin='a'.repeat(64),published=new Map(),publish=(file,bytes)=>published.set(file,bytes);
  const originalPair=receiver.pairingInfo();
  let codes=publishEndpointCodes(publish,config,pin,originalPair);
  const oldQr=codes.pairQr;
  const settings=new NativeReceiverSettings({receiver,config,directory,pin,getQr:()=>codes.pairQr});
  const peer=receiver.peerId;
  receiver.setConnectionEnabled(false);
  await receiver.pauseNetwork();
  // Only loopback sockets are opened. Simulate the requested bound tuple
  // in getsockname() as well as listen(); the mismatch test below omits it.
  const listen=https.Server.prototype.listen,addressOf=https.Server.prototype.address;
  let desired;
  t.mock.method(https.Server.prototype,'listen',function(port,address,done){
    assert.equal(address,'192.168.50.7');assert.ok(compatiblePorts().includes(port));
    desired={address,port};
    return listen.call(this,0,'127.0.0.1',done);
  });
  t.mock.method(https.Server.prototype,'address',function(){
    const actual=addressOf.call(this);
    return actual&&desired?{...actual,...desired}:actual;
  });
  const request={interfaceName:'Fixture',interfaceId:'replacement',host:'192.168.50.7',followLan:true,peerId:peer};
  const result=await updateListeners({config,body:request,server:receiver,verify:async()=>{},
    interfaces:()=>({Fixture:[{address:request.host,family:'IPv4',internal:false}]}),
    commit:next=>{
      assert.equal(settings.snapshot().address,null);assert.equal(settings.snapshot().qr,null);
      assert.equal(next.host,request.host);
      codes=publishEndpointCodes(publish,next,pin,receiver.pairingInfo());
    }});
  const state=settings.snapshot();
  assert.equal(state.listening,true);assert.equal(state.address,'https://'+request.host+':'+result.port);
  const expected=JSON.stringify({kind:'magic-calendar-pair',version:1,endpoint:state.address,pin,...originalPair});
  assert.ok(published.get('pairing.json')===expected);
  assert.ok(!oldQr.equals(codes.pairQr)&&codes.pairQr.equals(qrPng(expected)));
  assert.ok(state.qr===codes.pairQr.toString('base64'));assert.equal(state.peerId,peer);
  const status=JSON.parse(fs.readFileSync(path.join(directory,'status.json'),'utf8'));
  assert.equal(status.listening,true);assert.equal(status.host,request.host);assert.equal(status.port,result.port);
  const panel=await startPanel({port:0,assets:fileURLToPath(new URL('./panel/',import.meta.url)),receiver,getQr:()=>codes.pairQr});
  t.after(()=>panel.close());
  const cookie=(await fetch(panel.url)).headers.get('set-cookie').split(';')[0];
  const image=await fetch(panel.url+'/api/pairing-qr.png?rev='+state.expires,{headers:{cookie}});
  assert.equal(image.status,200);assert.equal(image.headers.get('cache-control'),'no-store');
  assert.ok(Buffer.from(await image.arrayBuffer()).equals(codes.pairQr));
  assert.equal(state.device.id,sourceId);assert.equal(state.device.status,'连接已暂停');
  assert.equal(state.ready,false);assert.equal(fs.readFileSync(pairFile,'utf8'),stored);
});

class FakeListener extends EventEmitter {
  constructor(errors=[]){super();this.errors=errors;this.listening=false;this.at=null;this.calls=[];}
  closeAllConnections(){this.calls.push('disconnect');}
  close(done){this.listening=false;this.at=null;queueMicrotask(done);}
  setSecureContext(value){this.context=value;}
  address(){return this.at;}
  listen(port,host){this.calls.push({port,host});const code=this.errors.shift();queueMicrotask(()=>{if(code){this.emit('error',Object.assign(Error(code),{code}));}else{this.listening=true;this.at={address:host,port:port||34567};this.emit('listening');}});}
}
test('a listening event is not a successful move if either bound IP or port differs',async()=>{
  for(const [which,bad] of [['secure',{address:'192.168.50.7'}],['secure',{port:18453}],['download',{address:'0.0.0.0'}],['download',{port:18090}]]){
    const secure=new FakeListener(),download=new FakeListener(),wrong=which==='secure'?secure:download;
    wrong.address=()=>wrong.at?{...wrong.at,...bad}:null;
    await assert.rejects(moveListeners({secure,download,host:'192.168.50.4',port:18451,downloadPort:18088,context:'next',previousContext:'old'}),
      {code:'listener_address_mismatch'});
    assert.equal(secure.listening,false);assert.equal(download.listening,false);
  }
});

test('lost address ownership while binding cannot commit the new QR or return a live endpoint',async()=>{
  const peer='4'.repeat(64),config={interfaceId:'usb',interfaceName:'Ethernet',host:'192.168.51.2',port:18451};
  const body={interfaceId:'wifi',interfaceName:'WLAN',host:'192.168.50.2',followLan:true,peerId:peer};
  const nics={WLAN:[{address:body.host,family:4,internal:false}]},published=[];
  const server={...config,peerId:peer,listening:true,downloadPort:18088,
    async pauseNetwork(){this.listening=false;},
    async rebind(host,port){this.host=host;nics.WLAN=[];return {host,port};},
    networkCommitted(){this.listening=true;}
  };
  await assert.rejects(updateListeners({config,body,server,interfaces:()=>nics,verify:async()=>{},commit:value=>published.push(value)}),
    {code:'interface_address_unavailable'});
  assert.deepEqual(published,[null]);assert.equal(server.listening,false);assert.equal(config.interfaceId,'usb');
});

test('listener rebind uses a separate download fallback and cannot leave a half-published endpoint',async()=>{
  const secure=new FakeListener(),download=new FakeListener(['EADDRINUSE']);
  const result=await moveListeners({secure,download,host:'192.168.50.4',port:18451,downloadPort:18088,context:'next',previousContext:'old'});
  assert.equal(result.port,18451);assert.equal(result.downloadPort,34567);assert.equal(secure.calls.filter(x=>typeof x==='object').length,1,'download collision never rotates phone TLS ports');
  const published=new Map(),publish=(file,value)=>published.set(file,value);
  const pin='a'.repeat(64);
  const codes=publishEndpointCodes(publish,result,pin,{pairKey:'b'.repeat(64),expiresAtEpochMs:Date.now()+60000});
  assert.ok(codes.downloadQr.equals(qrPng('http://192.168.50.4:34567/')));
  assert.ok(published.get('pairing-qr.png').length>0);
  const expired=publishEndpointCodes(publish,result,pin,null);
  assert.equal(expired.pairQr,null);assert.equal(published.get('pairing-qr.png').length,0);
  assert.deepEqual(JSON.parse(published.get('pairing.json')),{revoked:true});
  const failedSecure=new FakeListener(),failedDownload=new FakeListener(['EADDRNOTAVAIL']);
  await assert.rejects(()=>moveListeners({secure:failedSecure,download:failedDownload,host:'192.168.50.4',port:18451,downloadPort:18088,context:'next',previousContext:'old'}));
  assert.equal(failedSecure.listening,false);assert.equal(failedDownload.listening,false);assert.equal(failedSecure.context,'old');
});
const flags={notificationsAuthorized:false,notificationsEnabled:false,castActive:false,controlActive:false,accessibilityAuthorized:false};
async function phoneFixture(t,strict){
  let now=1000;const broker=new TopDropBroker(auth=>auth==='Bearer test-phone'?'owner':null,{now:()=>now});
  const server=http.createServer((req,res)=>void broker.handle(req,res));await new Promise(r=>server.listen(0,'127.0.0.1',r));
  const origin='http://127.0.0.1:'+server.address().port;const links=[];
  const send=async(route,body)=>fetch(origin+'/v3/topdrop/'+route,{method:'POST',headers:{Authorization:'Bearer test-phone','Content-Type':'application/json',Connection:'close'},body:JSON.stringify(body)});
  const link=async()=>{const abort=new AbortController();links.push(abort);const response=await fetch(origin+'/v3/topdrop/link',{method:'POST',headers:{Authorization:'Bearer test-phone'},body:JSON.stringify(strict?{heartbeat:1}:{}),signal:abort.signal});const reader=response.body.getReader();const hello=JSON.parse(new TextDecoder().decode((await reader.read()).value).trim());return {hello,abort,reader};};
  t.after(async()=>{for(const a of links)a.abort();broker.close();server.closeAllConnections();await new Promise(r=>server.close(r));});
  return {broker,send,link,advance:value=>{now+=value;}};
}
test('local reads and pings cannot keep a dead phone ready; strict heartbeats belong to their live link',async t=>{
  const f=await phoneFixture(t,true),first=await f.link();assert.equal(f.broker.view().online,true);assert.equal(f.broker.view().ready,false);
  assert.equal(f.broker.view().reason,'waiting_phone_ack');
  assert.equal((await f.send('feature-state',{...flags,linkId:first.hello.linkId,heartbeat:first.hello.nonce})).status,200);assert.equal(f.broker.view().ready,true);
  for(let i=0;i<100;i++)f.broker.view();f.advance(PHONE_FRESH_MS);assert.equal(f.broker.view().ready,false);
  assert.equal((await f.send('feature-state',{...flags,linkId:'old',heartbeat:first.hello.nonce})).status,409);
  assert.equal((await f.send('feature-state',{...flags,linkId:first.hello.linkId,heartbeat:first.hello.nonce})).status,200);assert.equal(f.broker.view().ready,true);
  const second=await f.link();assert.notEqual(first.hello.linkId,second.hello.linkId);
  assert.equal((await f.send('feature-state',{...flags,linkId:first.hello.linkId,heartbeat:first.hello.nonce})).status,409);
  assert.equal((await f.send('feature-state',{...flags,linkId:second.hello.linkId,heartbeat:second.hello.nonce})).status,200);
  f.broker.enabled=false;assert.equal(f.broker.view().online,true);assert.equal(f.broker.view().ready,false);assert.equal(f.broker.view().reason,'files_disabled');
});
test('a slow old link cannot replace a newer phone after revocation while its body was pending',async()=>{
  let current='old';const broker=new TopDropBroker(auth=>auth==='Bearer '+current?current:null);
  const req=new PassThrough();req.url='/v3/topdrop/link';req.method='POST';req.headers={authorization:'Bearer old'};
  const response={headersSent:false,destroyed:false,writeHead(status){this.status=status;this.headersSent=true;},end(data){this.body=JSON.parse(data);}};
  const pending=broker.handle(req,response);req.write('{"heartbeat":');
  current='new';let destroyed=0;const phone={owner:'new',auth:'Bearer new',res:{destroy(){destroyed++;},write(){}},lastAck:Date.now(),acknowledged:true};
  broker.phone=phone;broker.job={id:randomUUID(),owner:'new',auth:'Bearer new',state:'committed',files:[],streams:new Set()};
  req.end('1}');await pending;assert.equal(response.status,401);assert.equal(destroyed,0);assert.equal(broker.phone,phone);assert.equal(broker.job.state,'committed');
  broker.phone=null;broker.job=null;broker.close();
});
test('v22 unextended link and feature-state remain compatible and still require real inbound heartbeats',async t=>{
  const f=await phoneFixture(t,false);await f.link();f.advance(PHONE_FRESH_MS);assert.equal(f.broker.view().ready,false);
  assert.equal((await f.send('feature-state',flags)).status,200);assert.equal(f.broker.view().ready,true);
});
test('real paired server state reads do not refresh lastContact',async t=>{
  let now=1000;const pairing=randomBytes(32).toString('hex');
  const device=await startDeviceServer({host:'127.0.0.1',port:0,key,cert,pairKey:pairing,pairExpiresAt:now+60000,directory:path.join(root,'reconnect-'+randomUUID()),now:()=>now});
  t.after(()=>device.close());
  const post=(route,credential,body)=>new Promise((resolve,reject)=>{const raw=JSON.stringify(body);const req=https.request({host:'127.0.0.1',port:device.port,path:route,method:'POST',ca:cert,agent:false,headers:{Authorization:'Bearer '+credential,'Content-Length':Buffer.byteLength(raw),'Content-Type':'application/json'}},res=>{let text='';res.on('data',b=>text+=b);res.on('end',()=>resolve({status:res.statusCode,body:JSON.parse(text)}));});req.on('error',reject);req.end(raw);});
  const paired=await post('/v1/pair',pairing,{sourceId,model:'Synthetic',androidApi:33,appVersion:'0.3.0-lab'});assert.equal(paired.status,200);
  assert.equal(device.nativeDevice().connected,true);const at=device.panelState().lastContact;
  now+=31000;for(let i=0;i<100;i++)device.panelState();assert.equal(device.panelState().lastContact,at);assert.equal(device.nativeDevice().connected,false);
  assert.equal((await post('/v1/files/capabilities',paired.body.token,{protocols:['files-stream-v2','files-chunk-v1']})).status,200);assert.equal(device.nativeDevice().connected,true);
});
