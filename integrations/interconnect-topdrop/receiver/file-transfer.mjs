import fs from 'node:fs';
import path from 'node:path';
import {createHash,randomUUID} from 'node:crypto';
import {DownloadDestination} from './download-destination.mjs';
import {MAX_FILE,MAX_TOTAL,FINALIZE_TIMEOUT,requireStorage} from './transfer-limits.mjs';
export {MAX_FILE,MAX_TOTAL} from './transfer-limits.mjs';
export const CHUNK=1024*1024;
export class TransferError extends Error{constructor(code,status=422){super(code);this.code=code;this.status=status;}}
const need=(value,code,status)=>{if(!value)throw new TransferError(code,status);};
const uuid=value=>typeof value==='string'&&/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i.test(value);
const hash=value=>typeof value==='string'&&/^[0-9a-f]{64}$/.test(value);
export const sha=bytes=>createHash('sha256').update(bytes).digest('hex');
export function safeName(name){need(typeof name==='string'&&name.length>0&&name.length<=120&&!/[\\/:*?"<>|\x00-\x1f]/.test(name)&&!/[. ]$/.test(name)&&!/^\./.test(name)&&! /^(con|prn|aux|nul|com[0-9]|lpt[0-9])(?:\.|$)/i.test(name),'invalid_filename');return name;}
function atomic(file,value){const temp=file+'.pending-'+randomUUID();const fd=fs.openSync(temp,'wx');try{fs.writeFileSync(fd,JSON.stringify(value));fs.fsyncSync(fd);}finally{fs.closeSync(fd);}fs.renameSync(temp,file);}
export async function hashFile(file){const digest=createHash('sha256');for await(const data of fs.createReadStream(file))digest.update(data);return digest.digest('hex');}
export class FileStore{
  constructor(directory,{downloadDirectory}={}){this.directory=directory;this.downloads=downloadDirectory?new DownloadDestination(downloadDirectory):null;this.incoming=path.join(directory,'received-files');this.outgoing=path.join(directory,'offered-files');for(const dir of [this.incoming,this.outgoing])fs.mkdirSync(dir,{recursive:true});this.busy=new Set();this.pendingOfferSize=null;}
  recordPath(id,out=false){need(uuid(id),'invalid_transfer_id');return path.join(out?this.outgoing:this.incoming,id+'.json');}
  load(id,owner,out=false){const file=this.recordPath(id,out);need(fs.existsSync(file),'transfer_not_found',404);const m=JSON.parse(fs.readFileSync(file,'utf8'));need(m.owner===owner,'wrong_transfer_owner',403);return m;}
  records(out=false){return fs.readdirSync(out?this.outgoing:this.incoming).filter(n=>/^[0-9a-f-]{36}\.json$/i.test(n)).map(n=>JSON.parse(fs.readFileSync(path.join(out?this.outgoing:this.incoming,n),'utf8')));}
  quota(size){const records=[...this.records(),...this.records(true)];need(records.length+Number(this.pendingOfferSize!==null)<128&&records.reduce((s,m)=>s+m.size,0)+(this.pendingOfferSize??0)+size<=MAX_TOTAL,'session_storage_limit',507);}
  uploadSpace(m){if(m.complete)return;if(this.downloads)fs.mkdirSync(this.downloads.directory,{recursive:true});try{requireStorage(this.directory,m.size-m.offset,this.downloads?.directory,m.size);}catch(e){if(e.code==='insufficient_disk_space')throw new TransferError(e.code,507);throw e;}}
  view(m){return {transferId:m.id,name:m.name,size:m.size,sha256:m.sha256,offset:m.offset,complete:!!m.complete,chunkSize:CHUNK};}
  begin(owner,p){need(p&&typeof p==='object'&&Object.keys(p).every(k=>['transferId','name','size','sha256'].includes(k)),'invalid_file_metadata');need(uuid(p.transferId)&&Number.isSafeInteger(p.size)&&p.size>=0&&p.size<=MAX_FILE&&hash(p.sha256),'invalid_file_metadata');safeName(p.name);
    const file=this.recordPath(p.transferId);if(fs.existsSync(file)){const m=this.load(p.transferId,owner);need(m.name===p.name&&m.size===p.size&&m.sha256===p.sha256,'transfer_metadata_conflict',409);this.uploadSpace(m);return this.view(m);}
    this.quota(p.size);this.uploadSpace({size:p.size,offset:0});const dir=path.join(this.incoming,p.transferId);fs.mkdirSync(dir,{recursive:true});const payload=path.join(dir,'payload.part');if(!fs.existsSync(payload))fs.writeFileSync(payload,Buffer.alloc(0),{flag:'wx'});
    const m={id:p.transferId,owner,name:p.name,size:p.size,sha256:p.sha256,offset:0,complete:false,createdAt:Date.now()};atomic(file,m);return this.view(m);
  }
  status(owner,id){return this.view(this.load(id,owner));}
  commitOffset(meta, offset) {
    const next = { ...meta, offset };
    atomic(this.recordPath(meta.id), next);
    return next;
  }
  chunk(owner,id,offset,bytes,digest){const m=this.load(id,owner);need(!this.busy.has(id),'transfer_busy',409);need(Number.isSafeInteger(offset)&&offset>=0&&bytes.length>0&&bytes.length<=CHUNK&&offset+bytes.length<=m.size&&hash(digest),'invalid_chunk');need(sha(bytes)===digest,'chunk_digest_mismatch');
    const dir=path.join(this.incoming,id),file=path.join(dir,m.complete?m.name:'payload.part');
    if(offset<m.offset){need(offset+bytes.length<=m.offset,'overlapping_chunk',409);const previous=Buffer.alloc(bytes.length),fd=fs.openSync(file,'r');let n;try{n=fs.readSync(fd,previous,0,previous.length,offset);}finally{fs.closeSync(fd);}need(n===bytes.length&&sha(previous)===digest,'chunk_retry_conflict',409);return {...this.view(m),duplicate:true};}
    need(!m.complete&&offset===m.offset,'offset_conflict',409);
    const fd=fs.openSync(file,'r+');try{const stat=fs.fstatSync(fd);need(stat.size>=m.offset,'partial_file_missing',409);if(stat.size>m.offset)fs.ftruncateSync(fd,m.offset);let written=0;while(written<bytes.length)written+=fs.writeSync(fd,bytes,written,bytes.length-written,m.offset+written);fs.fsyncSync(fd);}finally{fs.closeSync(fd);}
    return this.view(this.commitOffset(m, m.offset + bytes.length));
  }
  async complete(owner,id,authorized=()=>true){need(!this.busy.has(id),'transfer_busy',409);this.busy.add(id);try{
    const m=this.load(id,owner);need(m.offset===m.size,'file_incomplete',409);const dir=path.join(this.incoming,id),final=path.join(dir,m.name),part=path.join(dir,'payload.part');const file=fs.existsSync(final)?final:part;
    const intact = fs.statSync(file).size === m.size && await hashFile(file) === m.sha256;
    need(authorized(),'authorization_revoked',401);
    if (!intact) {
      // An incomplete upload with a bad digest must be able to retry from zero.
      if (!m.complete && file === part) this.commitOffset(m, 0);
      throw new TransferError('file_digest_mismatch');
    }
    if(!fs.existsSync(final))fs.renameSync(part,final);
    let savedName=m.savedName;
    if(this.downloads&&!m.complete){
      try{savedName=await this.downloads.save(m,final,this.recordPath(id)+'.download',authorized);}
      catch(error){need(authorized(),'authorization_revoked',401);throw new TransferError(error.code==='insufficient_disk_space'?error.code:'downloads_save_failed',507);}
    }
    need(authorized(),'authorization_revoked',401);
    const next={...m,...(savedName?{savedName}:{}),complete:true,completedAt:m.completedAt??Date.now()};atomic(this.recordPath(id),next);return {...this.view(next),duplicate:!!m.complete};
  }finally{this.busy.delete(id);}}
  async offer(owner,source,authorized){
    const stat=fs.statSync(source);
    need(stat.isFile(),'invalid_file_size');
    const input=fs.createReadStream(source);
    try{return await this.offerStream(owner,path.basename(source),stat.size,input,authorized);}
    finally{input.destroy();}
  }
  async offerStream(owner,name,size,input,authorized=()=>true){
    need(typeof owner==='string'&&owner.length>0,'pair_phone_first',409);
    need(Number.isSafeInteger(size)&&size>=0&&size<=MAX_FILE,'invalid_file_size',413);
    safeName(name);
    need(this.pendingOfferSize===null,'offer_in_progress',409);
    this.quota(size);
    try{requireStorage(this.directory,size);}catch(e){if(e.code==='insufficient_disk_space')throw new TransferError(e.code,507);throw e;}
    this.pendingOfferSize=size;
    const id=randomUUID(),dir=path.join(this.outgoing,id),target=path.join(dir,'payload.bin');
    let staged=false,committed=false;
    try{
      fs.mkdirSync(dir);
      staged=true;
      const file=await fs.promises.open(target,'wx');
      const digest=createHash('sha256');
      let bytes=0;
      try{
        for await(const chunk of input){
          need(authorized(),'authorization_revoked',401);
          need(bytes+chunk.length<=size,'source_changed_during_copy');
          digest.update(chunk);
          let consumed=0;
          while(consumed<chunk.length){
            const {bytesWritten}=await file.write(chunk,consumed,chunk.length-consumed,bytes+consumed);
            need(bytesWritten>0,'file_write_failed',500);
            consumed+=bytesWritten;
          }
          bytes+=chunk.length;
        }
        need(bytes===size,'source_changed_during_copy');
        await file.sync();
      }finally{await file.close();}
      need(authorized(),'authorization_revoked',401);
      const record={id,owner,name,size,sha256:digest.digest('hex'),offset:size,complete:true,createdAt:Date.now()};
      atomic(this.recordPath(id,true),record);
      committed=true;
      return this.view(record);
    }finally{
      this.pendingOfferSize=null;
      if(staged&&!committed){
        await fs.promises.unlink(target).catch(()=>{});
        await fs.promises.rmdir(dir).catch(()=>{});
      }
    }
  }
  panelRecords(owner){
    return [false,true].flatMap(out=>this.records(out).filter(m=>m.owner===owner).map(m=>({
      id:m.id,name:m.savedName??m.name,bytes:m.size,direction:out?'outgoing':'incoming',
      offset:m.offset,status:out?'offered':m.complete?'complete':this.busy.has(m.id)?'transferring':'interrupted',
      at:m.completedAt??m.createdAt
    }))).sort((a,b)=>b.at-a.at).slice(0,128);
  }
  offers(owner){return this.records(true).filter(m=>m.owner===owner).slice(-32).map(m=>this.view(m));}
  download(owner,id,offset){const m=this.load(id,owner,true);need(Number.isSafeInteger(offset)&&offset>=0&&offset<=m.size,'invalid_offset');const bytes=Buffer.alloc(Math.min(CHUNK,m.size-offset));const fd=fs.openSync(path.join(this.outgoing,id,'payload.bin'),'r');try{need(fs.readSync(fd,bytes,0,bytes.length,offset)===bytes.length,'offered_file_changed',409);}finally{fs.closeSync(fd);}return {bytes,offset,digest:sha(bytes),size:m.size};}
}
function readBody(req,limit,type){return new Promise((resolve,reject)=>{const length=Number(req.headers['content-length']);if(req.headers['transfer-encoding']||!Number.isSafeInteger(length)||length<0||length>limit||!(req.headers['content-type']??'').toLowerCase().startsWith(type)){reject(new TransferError('invalid_body',413));req.resume();return;}let size=0;const chunks=[];req.on('data',c=>{size+=c.length;if(size>limit){req.destroy();reject(new TransferError('body_too_large',413));}else chunks.push(c);});req.on('error',reject);req.on('aborted',()=>reject(new TransferError('upload_interrupted',400)));req.on('end',()=>size===length?resolve(Buffer.concat(chunks)):reject(new TransferError('length_mismatch',400)));});}
export async function handleFileRequest(req,res,{store,getOwner,onEvent=()=>{}}){
  const reply=(status,value)=>{if(res.destroyed)return;const body=JSON.stringify(value);res.writeHead(status,{'Content-Type':'application/json','Content-Length':Buffer.byteLength(body),'Cache-Control':'no-store','Connection':'close'});res.end(body);};
  try{
    need(req.method==='POST'&&!req.headers.origin,'unsupported_route',404);const owner=getOwner(req.headers.authorization);need(owner,'unauthorized',401);const authorized=()=>getOwner(req.headers.authorization)===owner;
    const chunkMatch=/^\/v1\/files\/chunk\/([a-f0-9-]{36})$/i.exec(req.url);let result;
    if(chunkMatch){const bytes=await readBody(req,CHUNK,'application/octet-stream');need(authorized(),'authorization_revoked',401);result=store.chunk(owner,chunkMatch[1],Number(req.headers['x-offset']),bytes,req.headers['x-chunk-sha256']);}
    else{
      const raw=await readBody(req,8192,'application/json');let p;try{p=JSON.parse(new TextDecoder('utf-8',{fatal:true}).decode(raw));}catch{throw new TransferError('invalid_json',400);}need(p&&typeof p==='object'&&!Array.isArray(p),'invalid_request');need(authorized(),'authorization_revoked',401);
      if(req.url==='/v1/files/begin'){result=store.begin(owner,p);onEvent('file_upload_begin',{size:result.size});}
      else if(req.url==='/v1/files/status')result=store.status(owner,p.transferId);
      else if(req.url==='/v1/files/complete'){req.setTimeout(FINALIZE_TIMEOUT);result=await store.complete(owner,p.transferId,authorized);onEvent('file_upload_complete',{size:result.size,sha256:result.sha256});}
      else if(req.url==='/v1/files/offers')result={files:store.offers(owner)};
      else if(req.url==='/v1/files/download'){const chunk=store.download(owner,p.transferId,p.offset);res.writeHead(200,{'Content-Type':'application/octet-stream','Content-Length':chunk.bytes.length,'X-Chunk-SHA256':chunk.digest,'X-Offset':String(chunk.offset),'Cache-Control':'no-store'});res.end(chunk.bytes);return;}
      else throw new TransferError('unsupported_route',404);
    }
    reply(200,result);
  }catch(e){reply(e instanceof TransferError?e.status:500,{error:e instanceof TransferError?e.code:'file_operation_failed'});}
}
