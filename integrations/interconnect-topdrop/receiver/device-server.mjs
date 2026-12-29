// Independent, single-device LAN experiment. No Magic bridge and no remote calendar read API.
import https from 'node:https';
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import { randomBytes, randomUUID, timingSafeEqual, createHash } from 'node:crypto';
import { ProtocolError, MAX_BYTES, decideSnapshot, validateSnapshot } from './protocol.mjs';
import {renderAgenda,buildAgenda} from './agenda.mjs';
import {FileStore,handleFileRequest} from './file-transfer.mjs';
import {FileStreams, STREAM, LEGACY} from './file-stream.mjs';
import {STREAM_TIMEOUT} from './transfer-limits.mjs';
import {CompanionChannels, CAPABILITIES, CAST_UPLOAD} from './companion-channels.mjs';
import {PanelHistory} from './panel-history.mjs';
import {PairedClipboard} from './paired-clipboard.mjs';
import {TopDropBroker} from './topdrop.mjs';
import {PeerIdentity,privateAddress,PHONE_PORTS,handlePeerProbe} from './peer-identity.mjs';
import {boundEndpoint,moveListeners,stopListener} from './receiver-network.mjs';

function equal(a,b) { const x=Buffer.from(a??''),y=Buffer.from(b??'');return x.length===y.length && timingSafeEqual(x,y); }
function atomic(file,value) {
  const pending=file+'.pending-'+randomUUID(); const fd=fs.openSync(pending,'wx',0o600);
  try { fs.writeFileSync(fd,JSON.stringify(value),'utf8');fs.fsyncSync(fd); } finally { fs.closeSync(fd); }
  fs.renameSync(pending,file);
}
const escape=value=>String(value).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
export function renderPreview(state){return renderAgenda(state);}
export async function startDeviceServer({host,port=18445,downloadPort=18082,key,cert,pairKey,pairExpiresAt,directory,apkPath,credentialCodec,downloadDirectory,streamEnabled=true,now=Date.now,onEvent=()=>{},saveStatus=value=>atomic(path.join(directory,'status.json'),value)}) {
  if (!/^[a-f0-9]{64}$/.test(pairKey) || !Number.isSafeInteger(pairExpiresAt)) throw Error('Invalid pairing configuration');
  fs.mkdirSync(directory,{recursive:true});
  const pairPath=path.join(directory,'pairing-state-v2.json'),cachePath=path.join(directory,'calendar-cache.json');
  let activePairKey=pairKey,activeExpires=pairExpiresAt;
  const decodePair=text=>{const value=JSON.parse(text);if(value.codec==='windows-dpapi'){if(!credentialCodec)throw Error('DPAPI codec required');return JSON.parse(credentialCodec.decode(value.protected));}if(value.codec==='test-plaintext'&&!credentialCodec)return value.value;throw Error('Unexpected credential storage');};
  const savePair=value=>atomic(pairPath,credentialCodec?{codec:'windows-dpapi',protected:credentialCodec.encode(JSON.stringify(value))}:{codec:'test-plaintext',value});
  let binding=fs.existsSync(pairPath)?decodePair(fs.readFileSync(pairPath,'utf8')):{paired:null};
  let paired=binding.paired??undefined;
  const files=new FileStore(directory,{downloadDirectory});
  const owner=()=>paired?paired.sourceId+':'+createHash('sha256').update(paired.token).digest('hex'):null;
  let lastContact = null;
  const history = new PanelHistory(directory);
  const getOwner = auth => {
    if (!paired || !equal(auth, 'Bearer ' + paired.token)) return null;
    return owner();
  };
  const companions = new CompanionChannels(getOwner, now);
  const topdrop = new TopDropBroker(getOwner,{now,historyFile:path.join(directory,'topdrop-receipts.json')});
  const nativeFeatures={files:true,calendar:true,notifications:true,phone:true,input:true,cast:true};
  let connectionEnabled=true;
  let lastPhoneHint='';
  const clipboard=topdrop.clipboard=new PairedClipboard(()=>{
    const p=topdrop.phone;
    return {device:paired?.sourceId,pcOn:paired?.clipboardOptIn===true,capable:p?.clipboardCapable===true,
      phoneOn:p?.clipboardOn===true,consent:p?.clipboardConsent,link:p?.id,online:connectionEnabled&&!!p&&p.acknowledged&&topdrop.view().online};
  },()=>{
    const hint=clipboard.view('phone'),signature=JSON.stringify(hint);
    if(topdrop.phone?.clipboardCapable&&signature!==lastPhoneHint)topdrop.send({type:'clipboard',...hint});
    lastPhoneHint=signature;topdrop.changed();
  });
  const identity=new PeerIdentity({certificate:cert,getPair:()=>paired,getEndpoint:()=>`https://${host}:${server.address()?.port??port}`,now});
  const streams = new FileStreams(files, getOwner, streamEnabled, onEvent);
  if(paired && (!/^[a-f0-9]{64}$/.test(paired.token)||!/^[a-f0-9-]{36}$/.test(paired.sourceId)))throw Error('Invalid stored pairing');
  let state;
  if(fs.existsSync(cachePath)) {
    if(fs.statSync(cachePath).size>MAX_BYTES+4096)throw Error('Cache exceeds limit');
    state=JSON.parse(fs.readFileSync(cachePath,'utf8'));validateSnapshot(state.snapshot);
    if(!/^[a-f0-9]{64}$/.test(state.digest))throw Error('Invalid cache digest');
  }
  // The local control and web servers outlive the LAN sockets. Publish a new
  // address only after both listeners, configuration and pairing data agree.
  let published=false,download,androidPackage;
  const bound=()=>boundEndpoint(server,download,host,port,downloadPort);
  const endpoint=()=>published?bound():null;
  const writeStatus=()=>{
    const active=endpoint();
    try { saveStatus({running:true,listening:!!active,host:active?.host??null,port:active?.port??null,paired:!!paired,device:paired?{model:paired.model,androidApi:paired.androidApi}:null,
      fileProtocols:streamEnabled?[STREAM,LEGACY]:[LEGACY],
      downloadTarget:downloadDirectory?'downloads':'private-session',
      sequence:state?.snapshot.sequence??null,rowCount:state?.snapshot.rowCount??null,receivedAtEpochMs:state?.receivedAtEpochMs??null,
      cacheBelongsToPairedDevice:!!paired&&state?.snapshot.sourceId===paired.sourceId,pairingExpiresAtEpochMs:active?activeExpires:0}); }
    catch {onEvent('status_write_failed');}
  };
  const server=https.createServer({key,cert,minVersion:'TLSv1.2',maxHeaderSize:8192},(req,res)=>{
    if(!published){res.writeHead(503);res.end();return;}
    // Authentication checks are pure. Only actual authenticated inbound traffic
    // may refresh lastContact; reading state or writing a ping never does.
    if(getOwner(req.headers.authorization))lastContact=now();
    if(req.url==='/v3/peer/probe'){handlePeerProbe(identity,req,res,connectionEnabled);return;}
    if((!connectionEnabled&&!req.url.startsWith('/v3/topdrop/')&&req.url!=='/v1/pair')||
       (!nativeFeatures.cast&&req.url.startsWith('/v1/companion/cast/')&&!req.url.endsWith('/stop'))||
       (!nativeFeatures.input&&req.url==='/v1/companion/cast/input')){
      res.writeHead(403,{'Content-Type':'application/json'});res.end(JSON.stringify({error:'feature_disabled'}));req.resume();return;
    }
    if((!nativeFeatures.files&&(req.url.startsWith('/v1/files/')||req.url.startsWith('/v2/files/')))||(!nativeFeatures.calendar&&req.url==='/v1/calendar-snapshot')){
      res.writeHead(403,{'Content-Type':'application/json'});res.end(JSON.stringify({error:!nativeFeatures.calendar&&req.url==='/v1/calendar-snapshot'?'calendar_disabled':'files_disabled'}));req.resume();return;
    }
    if(req.url.startsWith('/v3/topdrop/')){void topdrop.handle(req,res);return;}
    if (req.url.startsWith('/v2/files/')) { void streams.handle(req, res); return; }
    if (req.url === CAST_UPLOAD) { void companions.handle(req, res); return; }
    // Small legacy and control requests retain their original body deadline.
    const bodyDeadline = setTimeout(() => req.destroy(), 15000);
    bodyDeadline.unref();
    req.once('end', () => clearTimeout(bodyDeadline));
    req.once('close', () => clearTimeout(bodyDeadline));
    if (req.url === '/v1/files/capabilities') { void streams.handle(req, res); return; }
    if(req.url.startsWith('/v1/files/')){void handleFileRequest(req,res,{store:files,getOwner,onEvent});return;}
    if(req.url.startsWith('/v1/companion/')){void companions.handle(req,res);return;}
    const reply=(status,value)=>{
      if(res.destroyed)return;const body=JSON.stringify(value);
      res.writeHead(status,{'Content-Type':'application/json; charset=utf-8','Content-Length':Buffer.byteLength(body),'Cache-Control':'no-store','Connection':'close'});res.end(body);
    };
    const isPair=req.url==='/v1/pair';
    if(req.headers.origin || req.method!=='POST' || (!isPair && req.url!=='/v1/calendar-snapshot')) {reply(404,{error:'route_not_supported'});req.resume();return;}
    if(isPair && now()>activeExpires) {reply(410,{error:'pairing_expired_refresh_code'});req.resume();return;}
    const token=isPair?activePairKey:paired?.token;
    if(!token || !equal(req.headers.authorization,'Bearer '+token)) {reply(401,{error:'unauthorized'});req.resume();return;}
    const max=isPair?4096:MAX_BYTES, length=Number(req.headers['content-length']);
    if(req.headers['transfer-encoding'] || !Number.isSafeInteger(length) || length<=0 || length>max) {reply(413,{error:'body_size_rejected'});req.resume();return;}
    if(!/^application\/json(?:;\s*charset=utf-8)?$/i.test(req.headers['content-type']??'')) {reply(415,{error:'json_required'});req.resume();return;}
    const chunks=[];let bytes=0;req.on('data',chunk=>{bytes+=chunk.length;if(bytes>max){req.destroy();return;}chunks.push(chunk);});req.on('error',()=>{});
    req.on('end',()=>{
      if(bytes!==length){reply(400,{error:'length_mismatch'});return;}
      try {
        const raw=Buffer.concat(chunks);
        if(isPair) {
          if(now()>activeExpires)throw new ProtocolError('pairing_expired_refresh_code',410);
          if(!equal(token,activePairKey))throw new ProtocolError('pairing_code_replaced',401);
          let p;try {p=JSON.parse(new TextDecoder('utf-8',{fatal:true}).decode(raw));}catch{throw new ProtocolError('invalid_json',400);}
          if(!p || typeof p!=='object' || Object.keys(p).some(k=>!['sourceId','model','androidApi','appVersion'].includes(k))
             || !/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i.test(p.sourceId??'')
             || typeof p.model!=='string' || p.model.length>160 || !Number.isSafeInteger(p.androidApi) || p.androidApi<26 || p.androidApi>99
             || !['0.1.0-lab','0.2.0-lab','0.3.0-lab'].includes(p.appVersion))throw new ProtocolError('invalid_pair_request');
          if(paired && paired.sourceId!==p.sourceId)throw new ProtocolError('receiver_already_paired',409);
          // Lost pairing acknowledgments can be retried by the same installation until expiry.
          if(!paired){const next={...p,token:randomBytes(32).toString('hex'),pairedAtEpochMs:now()};savePair({paired:next});paired=next;writeStatus();topdrop.changed();onEvent('device_paired');}
          lastContact=now();
          lastContact=now();
          reply(200,{sourceId:paired.sourceId,token:paired.token,capabilities:['calendar-snapshot','topdrop-v1','peer-discovery-v1',LEGACY,...(streamEnabled ? [STREAM] : []),...CAPABILITIES]});return;
        }
        if(!paired||!equal(token,paired.token))throw new ProtocolError('authorization_revoked',401);
        lastContact=now();
        const previous=state?.snapshot.sourceId===paired.sourceId?state:undefined;
        const result=decideSnapshot(previous,raw,paired.sourceId,now());
        if(!result.duplicate) {
          atomic(cachePath,result.state);state=result.state;writeStatus();
          try{fs.writeFileSync(path.join(directory,'calendar-preview.html'),renderPreview(state),'utf8');atomic(path.join(directory,'week-agenda.json'),buildAgenda(state));}catch{onEvent('preview_write_failed');}
          onEvent('snapshot_saved',{rowCount:state.snapshot.rowCount,sequence:state.snapshot.sequence});
        }
        reply(200,{accepted:true,duplicate:result.duplicate,snapshotId:state.snapshot.snapshotId,sequence:state.snapshot.sequence,rowCount:state.snapshot.rowCount,digest:state.digest,receivedAtEpochMs:state.receivedAtEpochMs});
      } catch(error) { reply(error instanceof ProtocolError?error.status:500,{error:error instanceof ProtocolError?error.code:'commit_failed'}); }
    });
  });
  server.requestTimeout=STREAM_TIMEOUT;server.headersTimeout=5000;server.maxConnections=8;server.setTimeout(15000,socket=>socket.destroy());
  await new Promise((resolve,reject)=>{server.once('error',reject);server.listen(port,host,resolve);});
  try {
    if(apkPath) {
      const apk=fs.readFileSync(apkPath),digest=createHash('sha256').update(apk).digest('hex'),apkName=path.basename(apkPath);
      androidPackage={bytes:apk,name:apkName,sha256:digest};
      download=http.createServer({maxHeaderSize:8192},(req,res)=>{
        if(!published){res.writeHead(503);res.end();return;}
        if(req.method!=='GET' || req.headers.origin){res.writeHead(404);res.end();return;}
        if(req.url==='/magic-calendar-lab.apk') {
          res.writeHead(200,{'Content-Type':'application/vnd.android.package-archive','Content-Disposition':'attachment; filename="'+apkName+'"','Content-Length':apk.length,'X-Content-Type-Options':'nosniff','Cache-Control':'no-store'});res.end(apk);onEvent('apk_requested');
        } else if(req.url==='/') {
          res.writeHead(200,{'Content-Type':'text/html; charset=utf-8','Cache-Control':'no-store','Content-Security-Policy':"default-src 'none'; style-src 'unsafe-inline'"});
          res.end(`<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>互联</title><style>body{font:18px system-ui;line-height:1.8;padding:24px;word-break:break-word}a{display:block;padding:16px;background:#e9efff}</style><h1>互联</h1><a href="/magic-calendar-lab.apk">下载 ${escape(apkName)}</a><p>SHA-256<br><small>${digest}</small></p>`);
        } else {res.writeHead(404);res.end();}
      });
      download.requestTimeout=10000;download.headersTimeout=5000;download.maxConnections=4;download.setTimeout(10000,socket=>socket.destroy());
      await new Promise((resolve,reject)=>{download.once('error',reject);download.listen(downloadPort,host,resolve);});
    }
    if(!bound())throw Error('listener_address_mismatch');
    published=true;
  } catch(error) {await stopListener(server);await stopListener(download);throw error;}
  writeStatus();
  return {androidPackage:()=>androidPackage,get port(){return server.address()?.port??port;},get host(){return host;},get listening(){return !!endpoint();},get peerId(){return identity.id;},get downloadPort(){return download?.address()?.port??downloadPort;},state:()=>structuredClone(state),paired:()=>!!paired,topdrop,
    updateCertificate:next=>{if(new PeerIdentity({certificate:next,getPair:()=>paired,getEndpoint:()=>''}).id!==identity.id)throw Error('receiver_identity_changed');server.setSecureContext({key,cert:next});cert=next;},
    networkCommitted:()=>{
      if(!bound())throw Object.assign(Error('listener_address_mismatch'),{status:422,code:'listener_address_mismatch'});
      published=true;writeStatus();topdrop.changed();
    },
    nativeState:()=>({paired:!!paired,pairingExpires:endpoint()?activeExpires:0}),
    pauseNetwork:async()=>{
      published=false;
      topdrop.disconnect('network_unavailable');streams.revoke();companions.stopCast();lastContact=null;
      await stopListener(server);await stopListener(download);writeStatus();
      topdrop.changed();
    },
    rebind:async(nextHost,nextPort=port,nextCertificate=cert)=>{
      if(!privateAddress(nextHost)||!PHONE_PORTS.includes(nextPort))throw Error('invalid_listener_address');
      if(new PeerIdentity({certificate:nextCertificate,getPair:()=>paired,getEndpoint:()=>''}).id!==identity.id)throw Error('receiver_identity_changed');
      published=false;
      topdrop.disconnect('network_changed');streams.revoke();companions.stopCast();lastContact=null;
      try{
      const result=await moveListeners({secure:server,download,host:nextHost,port:nextPort,downloadPort,context:{key,cert:nextCertificate},previousContext:{key,cert}});
      host=result.host;port=result.port;cert=nextCertificate;downloadPort=result.downloadPort;
      return result;
      }catch(error){
        // A half-rebound pair of listeners must not advertise an address that
        // config/QR did not commit. Retain identity and pairing, stay offline.
        topdrop.changed();throw error;
      }
    },
    setClipboardOptIn:(id,on)=>{
      if(!paired||id!==paired.sourceId||typeof on!=='boolean')throw new ProtocolError('device_changed',409);
      if(on&&(!connectionEnabled||!topdrop.phone?.acknowledged||!topdrop.phone.clipboardCapable||!topdrop.view().online))
        throw new ProtocolError('clipboard_phone_update_required',409);
      const next={...paired,clipboardOptIn:on};
      savePair({paired:next});paired=next;clipboard.changed();
    },
    nativeDevice:()=>{
      if(!paired)return null;
      const {capable,pcOn,phoneOn}=clipboard.view('pc');
      return {id:paired.sourceId,clipboard:{capable,pcOn,phoneOn},name:paired.model,platform:'Android API '+paired.androidApi,
        connected:connectionEnabled&&(topdrop.view().online||lastContact!==null&&now()-lastContact<30000)};
    },
    setConnectionEnabled:enabled=>{connectionEnabled=enabled;clipboard.changed();topdrop.enabled=enabled&&nativeFeatures.files;if(!enabled){if(topdrop.job)topdrop.fail(topdrop.job,'connection_paused');streams.revoke();companions.stopCast();}topdrop.changed();},
    connectionEnabled:()=>connectionEnabled,
    setNativeFeature:(key,enabled)=>{if(!Object.hasOwn(nativeFeatures,key)||typeof enabled!=='boolean')throw Error('invalid_feature');nativeFeatures[key]=enabled;if(key==='files'){topdrop.enabled=enabled&&connectionEnabled;if(!enabled&&topdrop.job)topdrop.fail(topdrop.job,'files_disabled');if(!enabled)streams.revoke();}if(key==='cast'&&!enabled)companions.stopCast();if(key==='input'&&!enabled)companions.input.close();topdrop.changed();},
    panelState:()=>{
      const current=owner(), channels=companions.view(), address=endpoint();
      return {
        paired:!!paired, listening:!!address, connected:!!address&&!!paired&&connectionEnabled&&(topdrop.view().online||lastContact!==null&&now()-lastContact<30000),
        host:address?host:null,port:address?.port??null,pairingExpires:address?activeExpires:0,
        device:paired?{model:paired.model,androidApi:paired.androidApi}:null,
        lastContact, streamEnabled, agendaReceivedAt:paired&&state?.snapshot.sourceId===paired.sourceId?state.receivedAtEpochMs:null,
        ...channels,
        notifications:history.notifications(current,{...channels.notifications,enabled:(nativeFeatures.notifications||nativeFeatures.phone)&&channels.notifications.enabled,entries:channels.notifications.entries.filter(e=>e.kind==='notification'?nativeFeatures.notifications:nativeFeatures.phone)}),
        files:current?history.files(current,[...files.panelRecords(current),...topdrop.panelRecords(current)].sort((a,b)=>b.at-a.at).slice(0,128)):[]
      };
    },
    removePanelHistory:request=>{
      const current=owner();
      return history.remove(current,request,current?[...files.panelRecords(current),...topdrop.panelRecords(current)]:[],companions.notifications);
    },
    panelAgenda:()=>paired&&state?.snapshot.sourceId===paired.sourceId?buildAgenda(state):null,
    panelCast:()=>companions.view().cast,
    panelFrame:revision=>companions.frame(revision),
    watchCast:listener=>companions.watchCast(listener),
    forwardCastInput:payload=>{if(!connectionEnabled||!nativeFeatures.input)throw new ProtocolError('input_disabled',403);return companions.forwardInput(payload);},
    stopCast:()=>companions.stopCast(),
    offerFromPanel:async (name,size,body)=>{
      if(!connectionEnabled||!nativeFeatures.files)throw new ProtocolError('files_disabled',403);
      const current=owner();
      if(!current)throw new ProtocolError('pair_phone_first',409);
      const offer=await files.offerStream(current,name,size,body,()=>owner()===current);
      onEvent('file_offered',{size:offer.size,sha256:offer.sha256});
      return offer;
    },
    offerFile:async source=>{const current=owner();if(!current)throw Error('pair_phone_first');const result=await files.offer(current,source,()=>owner()===current);onEvent('file_offered',{size:result.size,sha256:result.sha256});return result;},
    refreshPairing:()=>{if(!endpoint())throw new ProtocolError('network_unavailable',409);activePairKey=randomBytes(32).toString('hex');activeExpires=now()+15*60*1000;writeStatus();onEvent('pairing_refreshed');return {pairKey:activePairKey,expiresAtEpochMs:activeExpires};},
    pairingInfo:()=>activeExpires>now()?{pairKey:activePairKey,expiresAtEpochMs:activeExpires}:null,
    revokePairing:()=>{topdrop.revoke();savePair({paired:null,revokedAtEpochMs:now()});paired=undefined;streams.revoke();companions.reset();lastContact=null;activePairKey=randomBytes(32).toString('hex');activeExpires=0;writeStatus();onEvent('pairing_revoked');},
    close:async()=>{
      topdrop.close();
      companions.stopCast();
      const drained = streams.drain();
      const servers = [server,download].filter(Boolean);
      await Promise.all([drained,...servers.map(s=>{s.closeAllConnections();return new Promise(resolve=>s.close(resolve));})]);
      try{atomic(path.join(directory,'status.json'),{running:false});}catch{}
    }};
}
