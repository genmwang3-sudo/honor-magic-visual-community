import fs from 'node:fs';
import path from 'node:path';
import {randomBytes,createHash,X509Certificate,timingSafeEqual} from 'node:crypto';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {managedHost,provisionalReceiver} from './managed-host.mjs';
import {fileURLToPath} from 'node:url';
import {startDeviceServer} from './device-server.mjs';
import {windowsCredentialCodec} from './windows-protection.mjs';
import {startPanel} from './panel-server.mjs';
import {TransferError} from './file-transfer.mjs';
import {castWindowEnvironment,closeOwnedCastWindow,verifiedCastWindow} from './cast-window-runtime.mjs';
import {startNativeTopDrop} from './topdrop.mjs';
import {publishEndpointCodes} from './qr-png.mjs';
import {NativeReceiverSettings} from './native-settings.mjs';
import os from 'node:os';
import {updateListeners} from './receiver-network.mjs';
import {peerId} from './peer-identity.mjs';
const root=path.dirname(fileURLToPath(import.meta.url));
const directory=path.resolve(process.argv[2]);
const handoff=process.argv[3]==='--managed'?provisionalReceiver(directory):null;
const publish=handoff?.publish??((name,value)=>fs.writeFileSync(path.join(directory,name),value));
const host=managedHost();
const configBytes=handoff?await handoff.configuration:fs.readFileSync(path.join(directory,'config.json'));
const config=JSON.parse(configBytes);
if(handoff)publish('config.json',configBytes);
const downloadDirectory=host.downloads();
if(!path.isAbsolute(downloadDirectory))throw Error('Cannot resolve the current user Downloads folder');
const codec=windowsCredentialCodec(host);
let cert=fs.readFileSync(path.join(directory,'server-cert.pem'));
const key=codec.decode(fs.readFileSync(path.join(directory,'server-key.dpapi'),'utf8'));
let pin=createHash('sha256').update(new X509Certificate(cert).raw).digest('hex');
const pairKey=randomBytes(32).toString('hex'),pairExpiresAt=Date.now()+15*60*1000;
const controlNonce=randomBytes(32).toString('hex');
const output=handoff?fs.createWriteStream(path.join(directory,'receiver.log'),{flags:'a'}):process.stdout;
if(handoff)output.on('error',()=>{}); // Losing a diagnostic file must not take down a receiver.
const log=(event,details={})=>!output.destroyed&&output.write(JSON.stringify({at:new Date().toISOString(),event,...details})+'\n');
let castWindow;
async function openCastWindow(url){
  if(castWindow) return;
  let executable,environment;
  try{
    environment=castWindowEnvironment(host.runtime,host.environment);
    executable=await verifiedCastWindow(root);
  }catch{throw new TransferError('cast_window_unavailable',503);}
  if(stopping)throw new TransferError('cast_window_unavailable',503);
  if(castWindow)return; // a concurrent request may have completed verification
  const key=randomBytes(32).toString('hex');
  const child=spawn(executable,[url,path.join(directory,'cast-window-profile')],
    {stdio:['pipe','ignore','ignore'],env:environment});
  castWindow={child,key};
  const clear=()=>{if(castWindow?.child===child)castWindow=null;};
  child.once('exit',clear);
  child.stdin.on('error',()=>{void closeOwnedCastWindow(child);});
  try{await once(child,'spawn');child.stdin.end(key+'\n');}
  catch{clear();throw new TransferError('cast_window_unavailable',503);}
}
let codes=null;
function renderPairing(data,endpoint){
  codes=null;
  if(!endpoint&&!server.listening){
    publish('pairing.json',JSON.stringify({paused:true}));
    for(const name of ['download-url.txt','pairing-qr.png','download-qr.png'])publish(name,'');
    publish('start-here.html','<!doctype html><meta charset="utf-8"><title>互联</title><h1>等待局域网恢复</h1>');
    return;
  }
  const active=endpoint??config;
  codes=publishEndpointCodes(publish,active,pin,data);
  const {downloadUrl}=codes;
  const expires=data?new Intl.DateTimeFormat('zh-CN',{timeZone:'Asia/Singapore',hour:'2-digit',minute:'2-digit'}).format(data.expiresAtEpochMs):'';
  publish('start-here.html',`<!doctype html><meta charset="utf-8"><meta http-equiv="Content-Security-Policy" content="default-src 'none'; img-src 'self'; style-src 'unsafe-inline'"><title>互联 · 配对</title><style>body{font:18px system-ui;max-width:600px;margin:40px auto;padding:20px}img{max-width:100%;width:360px}</style><h1>互联</h1><p>手机连接地址 ${active.host}:${active.port}</p>${data?`<img src="pairing-qr.png" alt="配对二维码"><p>有效至 ${expires}。</p>`:'<p>配对码已撤销。</p>'}<p>电脑面板 <a href="http://127.0.0.1:${active.panelPort??18452}/">打开互传</a></p><h2>下载互联 Android 版</h2><img src="download-qr.png" alt="手机客户端下载二维码"><p><a href="${downloadUrl}">局域网下载</a></p>`,'utf8');
}
const server=await startDeviceServer({host:config.host,port:config.port,downloadPort:config.downloadPort,key,cert,pairKey,pairExpiresAt,directory,credentialCodec:codec,downloadDirectory,streamEnabled:config.filesV1Only!==true,
  apkPath:path.join(root,'dist','hulian.apk'),onEvent:log,
  saveStatus:handoff?value=>publish('status.json',JSON.stringify(value)):undefined});
let panel,native;
let networkWork=Promise.resolve(),renewTimer,renewFailures=0;
async function refreshIdentity(){
  await host.renew(directory,config.host,server.peerId);
  const candidate=fs.readFileSync(path.join(directory,'server-cert.pem')),parsed=new X509Certificate(candidate);
  if(peerId(candidate)!==server.peerId||Date.parse(parsed.validTo)<=Date.now())throw Error('receiver_identity_changed');
  const nextPin=createHash('sha256').update(parsed.raw).digest('hex');
  server.updateCertificate(candidate); // Apply before publishing the new in-memory identity.
  cert=candidate;pin=nextPin;
}
function scheduleRenewal(){
  clearTimeout(renewTimer);
  if(renewFailures>=3)return; // Corrupt identities need explicit repair, not a permanent retry loop.
  const delay=Math.max(renewFailures?15*60000:60000,Math.min(2147483647,Date.parse(new X509Certificate(cert).validTo)-Date.now()-86400000));
  renewTimer=setTimeout(()=>{networkWork=networkWork.catch(()=>{}).then(async()=>{
    if(stopping)return;try{await refreshIdentity();renewFailures=0;renderPairing(server.pairingInfo());server.topdrop.changed();}
    catch{++renewFailures;log(renewFailures>=3?'identity_renewal_needs_repair':'identity_renewal_waiting');}finally{if(!stopping)scheduleRenewal();}
  });},delay);renewTimer.unref();
}
function updateNetwork(body){
  const operation=networkWork.catch(()=>{}).then(()=>updateListeners({
    config,body,interfaces:os.networkInterfaces,server,verify:host.verifyLan,
    commit(next){
      if(!next){renderPairing(null);return;}
      const bytes=JSON.stringify(next);
      if(handoff)publish('config.json',bytes);
      else{const pending=path.join(directory,'config.json.pending');fs.writeFileSync(pending,bytes);fs.renameSync(pending,path.join(directory,'config.json'));}
      renderPairing(server.pairingInfo(),next);
    }
  }));
  networkWork=operation;return operation;
}
try {
  const nativeKey=randomBytes(32).toString('hex');
  const settings=new NativeReceiverSettings({receiver:server,config,directory,pin,getPin:()=>pin,
    getQr:()=>codes?.pairQr,
    refreshPairing:()=>renderPairing(server.refreshPairing()),revokePairing:()=>{server.revokePairing();renderPairing(null);},stop:()=>stop()});
  native=await startNativeTopDrop(server.topdrop,{port:config.nativePort??18456,key:nativeKey,settings,onNetworkUpdate:updateNetwork});
  publish('topdrop-native.json',JSON.stringify({url:native.url,protected:codec.encode(nativeKey)}));
  renderPairing({pairKey,expiresAtEpochMs:pairExpiresAt});
  panel=await startPanel({
    port:config.panelPort??18452,assets:path.join(root,'panel'),receiver:server,
    getDownloadQr:()=>server.listening?codes?.downloadQr:null,
    getQr:()=>server.nativeState().pairingExpires>Date.now()?codes?.pairQr:null,
    refreshPairing:()=>renderPairing(server.refreshPairing()),
    revokePairing:()=>{server.revokePairing();renderPairing(null);},
    openDownloads:()=>host.openDownloads(),
    openCastWindow,getCastWindowKey:()=>castWindow?.key
  });
  publish('control-key.dpapi',codec.encode(controlNonce));
  publish('panel-url.txt',panel.url);
  publish('receiver.pid',String(process.pid));
} catch(error) {
  await Promise.all([server.close(),panel?.close(),native?.close()]);
  throw error;
}
let stopping=false,timer,processing=false,rerun=false;
const seen=new Set();
async function stop(){if(stopping)return;stopping=true;watcher.close();clearTimeout(timer);clearTimeout(renewTimer);await networkWork.catch(()=>{});await Promise.all([closeOwnedCastWindow(castWindow?.child),panel.close(),server.close(),native.close()]);process.exit(0);}
async function processCommand(){
  if(stopping)return;if(processing){rerun=true;return;}processing=true;let request;
  try{
    const file=path.join(directory,'control-request.json');if(!fs.existsSync(file)||fs.statSync(file).size>16384)return;
    const envelope=JSON.parse(fs.readFileSync(file,'utf8'));
    request=JSON.parse(codec.decode(envelope.protected));
    const supplied=Buffer.from(request.nonce??''),expected=Buffer.from(controlNonce);
    if(supplied.length!==expected.length||!timingSafeEqual(supplied,expected)||!/[0-9a-f-]{36}/i.test(request.requestId??'')||seen.has(request.requestId))return;
    seen.add(request.requestId);let result='ok';
    if(request.action==='RefreshPairing')renderPairing(server.refreshPairing());
    else if(request.action==='Revoke'){server.revokePairing();renderPairing(null);}
    else if(request.action==='OfferFile'){const offered=await server.offerFile(request.filePath);fs.writeFileSync(path.join(directory,'last-offer.json'),JSON.stringify(offered,null,2));}
    else if(request.action!=='Stop')result='unknown_action';
    fs.writeFileSync(path.join(directory,'control-result.json'),JSON.stringify({requestId:request.requestId,result,at:new Date().toISOString()}));
    if(request.action==='Stop')void stop();
  }catch(error){log('control_failed',{type:error.name});if(request?.requestId)fs.writeFileSync(path.join(directory,'control-result.json'),JSON.stringify({requestId:request.requestId,result:error.code??error.message??'failed'}));}
  finally{processing=false;if(rerun){rerun=false;setTimeout(()=>void processCommand(),40);}}
}
const watcher=fs.watch(directory,(_event,filename)=>{if(filename==='control-request.json'){clearTimeout(timer);timer=setTimeout(processCommand,40);}});
processCommand(); // Handles a request written immediately before the watcher was attached.
log('listening',{port:server.port});
scheduleRenewal();
handoff?.ready();
for(const signal of ['SIGINT','SIGTERM'])process.on(signal,()=>void stop());
