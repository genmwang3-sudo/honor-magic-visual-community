// A revocable copy, not a filesystem move. Only the local native OLE client can
// create offers; the already paired phone explicitly enables the inbound link.
import fs from 'node:fs';
import path from 'node:path';
import http from 'node:http';
import {createHash,randomBytes,randomUUID,timingSafeEqual} from 'node:crypto';
import {EventEmitter} from 'node:events';

export const PRE_BYTES=8*1024*1024, MAX_BYTES=10*1024**3, MAX_FILES=16;
export const PHONE_FRESH_MS=35000;
const MENU_CONFIRM_MS=4500,FIRST_DATA_MS=12000,TRANSFER_IDLE_MS=30000;
export const SAVE_ACK_MS=60000, SAVED_RECEIPT_MS=120000;
const uuid=value=>typeof value==='string'&&/^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$/i.test(value);
class Reject extends Error {constructor(code,status=409){super(code);this.code=code;this.status=status;}}
const reject=(code,status)=>{throw new Reject(code,status);};
const reply=(res,status,data)=>{if(!res.destroyed&&!res.headersSent){res.writeHead(status,{'Content-Type':'application/json','Cache-Control':'no-store','X-Content-Type-Options':'nosniff'});res.end(JSON.stringify(data));}};
async function json(req){let size=0,chunks=[];for await(const b of req){size+=b.length;if(size>32768)reject('body_too_large',413);chunks.push(b);}try{return JSON.parse(Buffer.concat(chunks).toString('utf8'));}catch{reject('invalid_json',400);}}
const same=(a,b)=>a.size===b.size&&a.mtimeMs===b.mtimeMs&&a.ino===b.ino&&a.dev===b.dev;
const drain=res=>new Promise((resolve,reject)=>{
  const clear=()=>{res.off('drain',onDrain);res.off('close',onClose);res.off('error',onClose);};
  const onDrain=()=>{clear();resolve();},onClose=()=>{clear();reject(new Reject('download_interrupted'));};
  res.once('drain',onDrain);res.once('close',onClose);res.once('error',onClose);
  if(res.destroyed)onClose();
});

export class TopDropBroker extends EventEmitter {
  constructor(getOwner,{now=Date.now,historyFile}={}){super();this.getOwner=getOwner;this.now=now;this.phone=null;this.job=null;this.stopped=false;this.historyFile=historyFile;this.receipts=[];
    if(historyFile&&fs.existsSync(historyFile)){
      const size=fs.statSync(historyFile).size;if(size>128*1024)throw Error('topdrop_history_too_large');
      const rows=JSON.parse(fs.readFileSync(historyFile,'utf8'));
      if(!Array.isArray(rows)||rows.length>64||rows.some(r=>!uuid(r.id)||typeof r.owner!=='string'||typeof r.name!=='string'||!Number.isSafeInteger(r.bytes)||!Number.isSafeInteger(r.at)))throw Error('invalid_topdrop_history');this.receipts=rows;
    }
  }
  fileOutcome(j,f){return f.saved?'confirmed':j.state==='failed'||j.state==='canceled'?(f.verified&&!f.notSaved?'unknown':'not_saved'):'pending';}
  result(j){
    const files=j.files.map((f,index)=>{const outcome=this.fileOutcome(j,f);return {index,id:f.id,name:f.name,outcome,confirmed:outcome==='confirmed',unknown:outcome==='unknown',not_saved:outcome==='not_saved'};});
    const confirmed=files.filter(f=>f.confirmed).length,unknown=files.filter(f=>f.unknown).length,notSaved=files.filter(f=>f.not_saved).length;
    const terminal=['complete','failed','canceled'].includes(j.state);
    const outcome=!terminal?null:confirmed===files.length&&files.length?'complete':confirmed?'partial':unknown?'unknown':'not_saved';
    const message=!terminal?null:outcome==='complete'?'已确认 '+confirmed+' 个文件已保存到手机':
      (confirmed?'已确认保存 '+confirmed+'/'+files.length+' 个文件':'')+(unknown?(confirmed?' · ':'')+unknown+' 个文件保存确认未知':'')+
      (notSaved?(confirmed||unknown?' · ':'')+notSaved+' 个文件未保存':'')+(unknown?'；请先在手机核对，勿重复发送确认未知的文件':'');
    return {outcome,message,confirmed,unknown,notSaved,files};
  }
  panelRecords(owner){
    const j=this.job,result=j?this.result(j):null;
    return this.receipts.filter(row=>row.owner===owner).map(({owner,...row})=>({...row,...(j&&row.batch===j.id&&result.outcome?{batchOutcome:result.outcome,batchMessage:result.message}:{})}));
  }
  record(j,f,status){
    // A legacy /failed or timeout must never overwrite a positive saved receipt.
    const old=this.receipts.find(r=>r.id===f.id&&r.owner===j.owner);
    if(old?.status==='complete'&&status!=='complete')return;
    const row={id:f.id,owner:j.owner,name:f.name,bytes:f.size,direction:'outgoing',offset:f.offset,status,
      outcome:status==='complete'?'confirmed':status==='confirmation_unknown'?'unknown':'not_saved',batch:j.id,at:this.now()};
    const rows=[row,...this.receipts.filter(r=>r.id!==f.id)].slice(0,64);
    if(this.historyFile){const temporary=this.historyFile+'.pending';fs.writeFileSync(temporary,JSON.stringify(rows),{mode:0o600});fs.renameSync(temporary,this.historyFile);}this.receipts=rows;
  }
  saved(j,f){this.record(j,f,'complete');}
  armSaved(j){
    clearTimeout(j.saveTimer);j.saveTimer=null;
    if(this.job!==j||j.state!=='committed')return;
    const pending=j.files.filter(f=>f.verified&&!f.saved&&!f.notSaved);
    if(!pending.length)return;
    clearTimeout(j.idleTimer);j.idleTimer=null;
    const deadline=Math.min(...pending.map(f=>f.verifiedAt+SAVE_ACK_MS));
    j.saveDeadline=deadline;j.saveTimer=setTimeout(()=>this.expireSaved(j),Math.max(1,deadline-this.now()));j.saveTimer.unref();
  }
  expireSaved(j){
    if(this.job!==j||j.state!=='committed')return;
    if(j.files.some(f=>f.verified&&!f.saved&&!f.notSaved&&this.now()-f.verifiedAt>=SAVE_ACK_MS))this.fail(j,'save_confirmation_unknown');
    else this.armSaved(j);
  }
  view(){const j=this.job,p=this.phone,online=!this.stopped&&!!p&&!p.res.destroyed&&this.now()-p.lastAck<PHONE_FRESH_MS&&this.getOwner(p.auth)===p.owner;return {online,ready:online&&p.acknowledged&&this.enabled!==false,
    reason:this.stopped?'receiver_closed':!online?'phone_offline':this.enabled===false?'files_disabled':!p.acknowledged?'waiting_phone_ack':null,
    job:j?{id:j.id,state:j.state,names:j.files.map(f=>f.name),size:j.files.reduce((n,f)=>n+f.size,0),
      staged:j.files.reduce((n,f)=>n+f.offset,0),saved:j.files.filter(f=>f.saved).length,error:j.error??null,...this.result(j)}:null};}
  changed(){this.emit('change',this.view());}
  requestFeature(feature,enabled,mirror=false){
    this.featureRequests??=new Map();
    const request={type:'feature',id:randomUUID(),feature,enabled,mirror};
    this.featureRequests.set(feature,request);this.send(request);
  }
  send(value){const p=this.phone;if(p&&!p.res.destroyed){if(p.res.writableLength>65536){p.res.destroy();return;}p.res.write(JSON.stringify(value)+'\n');}}
  requirePhone(){if(!this.view().ready)reject('enable_top_receive_on_phone');return this.phone.owner;}
  lease(id,owner){const j=this.job;if(!j||j.id!==id||j.owner!==owner||['canceled','failed'].includes(j.state)||this.getOwner(j.auth)!==j.owner)reject('offer_expired',410);return j;}
  // A menu selection is bound to the live, acknowledged stream shown when
  // the menu opened. A reconnect must never turn it into a different target.
  requireMenuPhone(channel){
    this.requirePhone();
    if(!uuid(channel)||channel!==this.phone.id)reject('device_changed',409);
  }
  ping(p){
    if(this.phone!==p)return;
    p.previousNonce=p.nonce;p.nonce=randomBytes(16).toString('hex');
    this.send({type:'ping',linkId:p.id,nonce:p.nonce});
  }
  // Only a click (not listing targets) challenges the selected live channel.
  // The old unextended phone has no nonce; it still gets the data deadline.
  confirmMenu(j,p){
    return new Promise((resolve,rejectWait)=>{
      const finish=error=>{
        if(j.challenge?.finish!==finish)return;
        clearTimeout(j.challenge.timer);j.challenge=null;
        if(error)rejectWait(new Reject(error));else resolve();
      };
      const timer=setTimeout(()=>{
        if(this.job!==j||this.phone!==p||j.state!=='checking')return finish('device_changed');
        p.acknowledged=false; // Cancel must not republish the unresponsive target.
        finish('phone_unresponsive');
        this.cancel(j.id);
        this.disconnect('phone_unresponsive');
      },MENU_CONFIRM_MS);
      timer.unref();
      j.challenge={finish,timer};
      this.ping(p);
    });
  }
  // One idle timer for this committed batch. Move its deadline on real byte
  // progress rather than re-allocating a timer on every chunk. Heartbeats
  // never extend it. A verified file has its own immutable receipt deadline.
  track(j,started=true){
    if(started)j.receiving=true;
    if(this.job!==j||j.state!=='committed'||j.saveTimer)return;
    j.idleDeadline=this.now()+(j.receiving?TRANSFER_IDLE_MS:FIRST_DATA_MS);
    if(j.idleTimer)return;
    const check=()=>{
      if(this.job!==j||j.state!=='committed'||j.saveTimer)return;
      const left=j.idleDeadline-this.now();
      if(left<=0){this.fail(j,j.receiving?'transfer_stalled':'phone_not_receiving');return;}
      j.idleTimer=setTimeout(check,left);j.idleTimer.unref();
    };
    check();
  }
  stopWaiting(j){
    j.challenge?.finish('device_changed');
    clearTimeout(j.idleTimer);j.idleTimer=null;
    clearTimeout(j.timer);clearTimeout(j.saveTimer);
  }
  async begin(paths,drag,channel=null){
    const owner=this.requirePhone();
    if(channel!==null)this.requireMenuPhone(channel);
    if(!uuid(drag)||!Array.isArray(paths)||!paths.length||paths.length>MAX_FILES)reject('invalid_drop',400);
    if(this.job?.drag===drag&&this.job.owner===owner&&!['failed','canceled'].includes(this.job.state))return this.view();
    if(this.job?.state==='committed'||(channel!==null&&['checking','preparing'].includes(this.job?.state)))reject('transfer_in_progress');
    // Reserve this generation before asynchronous stat calls. A leave or newer
    // drag cannot be undone by a late filesystem completion.
    if(this.job)this.cancel(this.job.id);
    const j={id:randomUUID(),drag,owner,auth:this.phone.auth,state:'checking',files:[],streams:new Set()};this.job=j;
    try {
      if(channel!==null&&this.phone.strict){
        await this.confirmMenu(j,this.phone);
        if(this.job!==j||j.state!=='checking')reject('offer_expired',410);
        this.requireMenuPhone(channel);
      }
      let remaining=PRE_BYTES,total=0;const distinct=new Set();
      for(const source of paths){
        if(typeof source!=='string'||!path.isAbsolute(source)||(process.platform==='win32'&&source.startsWith('\\\\')))reject('local_regular_files_only',400);
        const canonical=await fs.promises.realpath(source),key=process.platform==='win32'?canonical.toLowerCase():canonical;
        if(distinct.has(key))reject('duplicate_file',400);distinct.add(key);
        const stat=await fs.promises.stat(canonical);
        if(!stat.isFile()||!Number.isSafeInteger(stat.size)||stat.size>MAX_BYTES)reject('file_size_or_type',413);
        total+=stat.size;if(total>MAX_BYTES)reject('batch_exceeds_10_gib',413);
        const pre=Math.min(remaining,stat.size);remaining-=pre;
        if(process.platform==='win32'&&canonical.startsWith('\\\\'))reject('local_regular_files_only',400);
        j.files.push({id:randomUUID(),path:canonical,name:path.basename(canonical),size:stat.size,stat,pre,offset:0,hash:createHash('sha256'),digest:null,busy:false,saved:false});
      }
      if(this.job!==j||j.state!=='checking'||this.requirePhone()!==owner)reject('offer_expired',410);
      if(channel!==null)this.requireMenuPhone(channel);
      j.state='preparing';j.timer=setTimeout(()=>this.cancel(j.id),30000);j.timer.unref();
      this.send({type:'prepare',id:j.id,files:j.files.map((f,index)=>({index,transferId:f.id,name:f.name,size:f.size,pre:f.pre}))});this.changed();return this.view();
    } catch(e){if(this.job===j)this.fail(j,e.code??'source_unavailable');throw e;}
  }
  commit(id,drag){const j=this.lease(id,this.requirePhone());if(j.drag!==drag)reject('drag_changed');
    if(j.state==='committed'||j.state==='complete')return this.view();
    if(j.state!=='preparing')reject('offer_not_ready');
    clearTimeout(j.timer);j.state='committed';j.timer=setTimeout(()=>this.fail(j,'transfer_timeout'),2*60*60*1000);j.timer.unref();
    this.track(j,false);
    this.send({type:'commit',id});this.changed();return this.view();}
  cancel(id){const j=this.job;if(!j||j.id!==id)return this.view();
    // OLE sends DragLeave/DragEnd after Drop as well. It must never revoke an
    // accepted copy. Only an explicit failure/revoke can end a committed job.
    if(!['checking','preparing'].includes(j.state))return this.view();
    j.state='canceled';this.stopWaiting(j);for(const stream of j.streams)stream.destroy();
    this.send({type:'cancel',id});this.changed();return this.view();}
  fail(j,error){if(this.job!==j||['complete','canceled','failed'].includes(j.state))return;
    j.state='failed';j.error=error;this.stopWaiting(j);for(const stream of j.streams)stream.destroy();
    for(const f of j.files)if(!f.saved){try{this.record(j,f,f.verified&&!f.notSaved?'confirmation_unknown':'not_saved');}catch{j.historyError='receipt_history_unavailable';}}
    this.send({type:'cancel',id:j.id});this.changed();}
  async link(req,res,auth,owner){
    const hello=await json(req);if(this.stopped)reject('receiver_closed',410);
    if(this.getOwner(auth)!==owner)reject('authorization_revoked',401);
    if(!hello||typeof hello!=='object'||Array.isArray(hello)||hello.heartbeat!==undefined&&hello.heartbeat!==1)reject('invalid_link_hello',400);
    if(this.phone){if(this.job?.state==='committed')this.fail(this.job,'phone_link_replaced');else this.cancel(this.job?.id);this.phone.res.destroy();}
    const p={res,auth,owner,id:randomUUID(),nonce:randomBytes(16).toString('hex'),previousNonce:null,strict:hello.heartbeat===1,acknowledged:hello.heartbeat!==1,clipboardCapable:hello.heartbeat===1&&hello.clipboard===1,clipboardOn:false,lastAck:this.now()};this.phone=p;
    res.writeHead(200,{'Content-Type':'application/x-ndjson','Cache-Control':'no-store','X-Content-Type-Options':'nosniff'});
    res.write(JSON.stringify({type:'ready',protocol:1,preBytes:PRE_BYTES,linkId:p.id,nonce:p.nonce})+'\n');this.changed();
    this.remoteFeatures=null;this.clipboard?.changed();
    for(const request of this.featureRequests?.values()??[])this.send(request);
    const ping=setInterval(()=>{
      if(this.phone!==p||this.getOwner(auth)!==owner||this.now()-p.lastAck>=PHONE_FRESH_MS){res.destroy();return;}
      if(!this.job?.challenge)this.ping(p);
    },10000);ping.unref();
    res.once('close',()=>{clearInterval(ping);if(this.phone===p){this.phone=null;this.clipboard?.changed();if(this.job?.owner===owner){if(this.job.state==='committed')this.fail(this.job,'phone_offline');else this.cancel(this.job.id);}this.changed();}});
  }
  async data(req,res,j,index,stage){
    const f = j.files[index];
    if (!f || f.busy || f.saved) reject('file_not_available');
    if (stage !== 'pre' && stage !== 'rest') reject('invalid_stage', 400);
    const start = f.offset;
    if (stage === 'pre' ? start !== 0 : j.state !== 'committed' || start !== f.pre) reject('offset_mismatch');
    const end = stage === 'pre' ? f.pre : f.size;
    const amount = end - start;
    const headers={'Content-Type':'application/octet-stream','Content-Length':amount,'Cache-Control':'no-store','X-Topdrop-Offset':start};
    const checkActive=()=>{
      this.lease(j.id,j.owner);
      if(res.destroyed)reject('download_interrupted');
    };

    // Reserve this file before either stat can yield to a second request.
    f.busy=true;
    this.track(j);
    j.streams.add(res);
    let stream,finalByte;
    try {
      const before=await fs.promises.stat(f.path);
      checkActive();
      if(!same(f.stat,before))reject('source_changed');
      if(amount){
        stream=fs.createReadStream(f.path,{start,end:end-1,highWaterMark:256*1024});
        j.streams.add(stream);
        for await(const bytes of stream){
          checkActive();
          f.hash.update(bytes);
          f.offset+=bytes.length;
          let part=bytes;
          if(f.offset===end){
            // Content-Length lets a phone finish without waiting for res.end().
            // Hold one byte until the source and next protocol stage are ready.
            finalByte=Buffer.from([bytes[bytes.length-1]]);
            part=bytes.subarray(0,-1);
          }
          if(part.length){
            if(!res.headersSent)res.writeHead(200,headers);
            if(!res.write(part))await drain(res);
          }
          this.track(j);
          const now=this.now();if(!j.lastProgress||now-j.lastProgress>100){j.lastProgress=now;this.changed();}
        }
      }
      const after=await fs.promises.stat(f.path);
      checkActive();
      if(f.offset!==end||!same(f.stat,after))reject('source_changed');
      if(f.offset===f.size&&!f.digest)f.digest=f.hash.digest('hex');
    } catch(error){
      // Before any headers, handle() can still report the ordinary JSON error.
      // A partial binary response must end short of its declared length.
      if(res.headersSent)res.destroy();
      else j.streams.delete(res);
      this.fail(j,error.code??'download_interrupted');
      throw error;
    } finally {
      f.busy=false;
      if(stream)j.streams.delete(stream);
      j.streams.delete(res);
    }
    // No await between releasing the file and exposing HTTP completion.
    if(!res.headersSent)res.writeHead(200,headers);
    res.end(finalByte);
    this.track(j);this.changed();
  }
  async handle(req,res){if(!req.url.startsWith('/v3/topdrop/'))return false;
    try {
      if(req.method!=='POST'||req.headers.origin)reject('route_not_supported',404);
      const auth=req.headers.authorization,owner=this.getOwner(auth);if(!owner)reject('unauthorized',401);
      if(req.url==='/v3/topdrop/link'){await this.link(req,res,auth,owner);return true;}
      if(req.url==='/v3/topdrop/feature-state'){
        const body=await json(req),keys=['notificationsAuthorized','notificationsEnabled','castActive','controlActive','accessibilityAuthorized'];
        if(this.getOwner(auth)!==owner)reject('unauthorized',401);
        if(!this.phone||this.phone.owner!==owner||keys.some(k=>typeof body[k]!=='boolean'))reject('invalid_feature_state',400);
        const p=this.phone;
        if(p.strict&&(body.linkId!==p.id||typeof body.heartbeat!=='string'||!p.nonce||body.heartbeat!==p.nonce&&body.heartbeat!==p.previousNonce))reject('stale_phone_heartbeat',409);
        const clipWasOnline=p.acknowledged&&this.now()-p.lastAck<PHONE_FRESH_MS;
        if(p.clipboardCapable&&!clipWasOnline)this.clipboard?.sync();
        p.lastAck=this.now();p.acknowledged=true;
        if(p.strict&&body.heartbeat===p.nonce)this.job?.challenge?.finish();
        const consent=body.clipboardEnabled===true&&uuid(body.clipboardConsent)?body.clipboardConsent:'';
        if(p.clipboardCapable&&(!clipWasOnline||p.clipboardConsent!==consent)){
          p.clipboardConsent=consent;p.clipboardOn=!!consent;this.clipboard?.changed();
        }
        const next=Object.fromEntries(keys.map(k=>[k,body[k]]));
        if(!clipWasOnline||JSON.stringify(next)!==JSON.stringify(this.remoteFeatures)){this.remoteFeatures=next;this.changed();}
        reply(res,200,{accepted:true});return true;
      }
      const body=await json(req);
      // A slow request body cannot retain an authorization that was revoked.
      if(this.getOwner(auth)!==owner)reject('unauthorized',401);
      if(req.url==='/v3/topdrop/clipboard/publish'||req.url==='/v3/topdrop/clipboard/take'){
        if(!this.clipboard||this.phone?.owner!==owner)reject('clipboard_unavailable',403);
        reply(res,200,this.clipboard.action('phone',req.url.split('/').at(-1),body));return true;
      }
      if(req.url==='/v3/topdrop/saved'){
        // Receipts remain safe after a lost final response or control disconnect.
        // They never reopen data or accept a different pairing's same-named job.
        const j=this.job;
        if(!j||j.id!==body.id||j.owner!==owner||j.auth!==auth||this.getOwner(j.auth)!==j.owner||j.error==='authorization_revoked')reject('offer_expired',410);
        const f=j.files[body.index];if(!f)reject('file_not_available');
        if(!f.verified&&['failed','canceled'].includes(j.state))reject('offer_expired',410);
        if(!f.verified||f.notSaved)reject('not_verified');
        if(!f.saved){
          // The first verify starts one immutable receipt window. Confirmed
          // duplicates are read-only; an unknown save cannot be adopted forever.
          if(!Number.isSafeInteger(f.verifiedAt)||this.now()-f.verifiedAt>=SAVED_RECEIPT_MS)reject('saved_receipt_expired',410);
          this.saved(j,f);f.saved=true;
          if(j.files.every(x=>x.saved)){j.state='complete';j.error=null;this.stopWaiting(j);}
          else {this.armSaved(j);this.track(j);}
          this.changed();
        }
        reply(res,200,{saved:true});return true;
      }
      if(this.enabled===false)reject('files_disabled',403);
      const j=this.lease(body.id,owner);
      if(req.url==='/v3/topdrop/data'){await this.data(req,res,j,body.index,body.stage);return true;}
      const f=j.files[body.index];if(!f)reject('file_not_available');
      if(req.url==='/v3/topdrop/failed'){
        // Old v22 sends this even after losing a saved response. Verify alone
        // cannot prove whether publication happened, so retain unknown unless a
        // new phone explicitly reports this index failed before publication.
        if(j.state==='complete'||f.saved&&j.files.every(x=>x.saved)){reply(res,200,{accepted:true});return true;}
        if(body.notSaved===true&&!f.saved)f.notSaved=true;
        this.fail(j,'phone_save_failed');reply(res,200,{accepted:true});return true;
      }
      if(j.state!=='committed')reject('offer_not_committed');
      if(req.url==='/v3/topdrop/verify'){
        if(f.busy||!f.digest)reject('download_not_complete');
        if(f.digest!==body.sha256||!same(f.stat,await fs.promises.stat(f.path))){this.fail(j,'checksum_mismatch');reject('checksum_mismatch');}
        if(this.getOwner(auth)!==owner)reject('unauthorized',401);
        if(this.job!==j||j.state!=='committed')reject('offer_expired',410);
        if(!f.verified){f.verified=true;f.verifiedAt=this.now();}
        this.armSaved(j);reply(res,200,{verified:true});return true;
      }
      reject('route_not_supported',404);
    } catch(e){reply(res,e.status??500,{error:e.code??'topdrop_failed'});}return true;
  }
  disconnect(reason='phone_offline'){if(this.job)this.fail(this.job,reason);this.phone?.res.destroy();this.phone=null;this.remoteFeatures=null;this.clipboard?.changed();this.changed();}
  revoke(){this.disconnect('authorization_revoked');this.featureRequests?.clear();}
  close(){this.stopped=true;this.revoke();this.clipboard?.close();}
}

// Different port and DPAPI-protected secret from the web panel. This API cannot
// be invoked by page scripts (no CORS, no Origin, exact loopback Host + token).
export async function startNativeTopDrop(broker,{port,key,settings,onNetworkUpdate}){
  let origin;const watchers=new Set();
  const snapshot=()=>{
    const view=broker.view(),state=settings?.snapshot(false);
    // Private native channel only. Do not forward pairing data to the renderer.
    const sendTarget=view.ready&&broker.phone&&state?.device?.connected
      ?{channel:broker.phone.id,name:state.device.name}:null;
    return {...view,...(broker.clipboard?{clipboard:broker.clipboard.view('pc')}:{}),settingsRevision:state?.revision??0,sendTarget};
  };
  const publish=()=>{for(const res of watchers)if(!res.destroyed&&res.writableLength<65536)res.write(JSON.stringify(snapshot())+'\n');else res.destroy();};
  const server=http.createServer(async(req,res)=>{
    try {
      const supplied=Buffer.from(req.headers['x-interconnect-native']??''),expected=Buffer.from(key);
      if(req.headers.host!==origin||req.headers.origin||req.headers['sec-fetch-site']||supplied.length!==expected.length||!timingSafeEqual(supplied,expected))reject('unauthorized',403);
      if(req.url==='/events'&&req.method==='GET'){
        res.writeHead(200,{'Content-Type':'application/x-ndjson','Cache-Control':'no-store'});
        watchers.add(res);broker.clipboard?.attach(true);
        res.write(JSON.stringify(snapshot())+'\n');
        res.once('close',()=>{watchers.delete(res);if(!watchers.size)broker.clipboard?.attach(false);});
        return;
      }
      if(req.method!=='POST')reject('method_not_allowed',405);
      const data=await json(req);let result;
      if(req.url==='/settings/state'&&settings)result=settings.snapshot(true);
      else if(req.url==='/settings/action'&&settings)result=await settings.execute(data);
      else if((req.url==='/clipboard/publish'||req.url==='/clipboard/take')&&broker.clipboard)result=broker.clipboard.action('pc',req.url.split('/').at(-1),data);
      else if(req.url==='/network/update'&&onNetworkUpdate)result=await onNetworkUpdate(data);
      else if(req.url==='/menu-begin'){
        broker.requireMenuPhone(data.channel);
        result=await broker.begin(data.paths,data.drag,data.channel);
      }else if(req.url==='/menu-commit'){
        broker.requireMenuPhone(data.channel);
        result=broker.commit(data.id,data.drag);
      }
      else if(req.url==='/begin')result=await broker.begin(data.paths,data.drag);
      else if(req.url==='/commit')result=broker.commit(data.id,data.drag);
      else if(req.url==='/cancel')result=broker.cancel(data.id??(data.drag===broker.job?.drag?broker.job.id:null));
      else reject('route_not_supported',404);
      reply(res,200,result);
    }catch(e){reply(res,e.status??500,{error:e.code??'native_drop_failed'});}
  });
  server.requestTimeout=15000;server.headersTimeout=5000;server.maxConnections=8;
  await new Promise((resolve,reject)=>{server.once('error',reject);server.listen(port,'127.0.0.1',resolve);});origin='127.0.0.1:'+server.address().port;
  broker.on('change',publish);const ping=setInterval(publish,10000);ping.unref();
  return {url:'http://'+origin,close:async()=>{clearInterval(ping);broker.off('change',publish);server.closeAllConnections();await new Promise(resolve=>server.close(resolve));}};
}
