// Loopback-only transport experiment. Pairing, LAN exposure and Magic integration are NOT implemented.
import https from 'node:https';
import fs from 'node:fs';
import path from 'node:path';
import { randomUUID, timingSafeEqual } from 'node:crypto';
import { MAX_BYTES, ProtocolError, decideSnapshot, validateSnapshot } from './protocol.mjs';

export async function startReceiver({key,cert,token,sourceId,cachePath}) {
  if (!/^[a-f0-9]{64}$/.test(token)) throw Error('Expected a 256-bit test token');
  let state;
  if (fs.existsSync(cachePath)) {
    if (fs.statSync(cachePath).size > MAX_BYTES + 4096) throw Error('Cache exceeds limit');
    state = JSON.parse(fs.readFileSync(cachePath,'utf8'));
    validateSnapshot(state.snapshot);
    if (state.snapshot.sourceId !== sourceId || !/^[a-f0-9]{64}$/.test(state.digest)) throw Error('Cache identity mismatch');
  }
  const auth = Buffer.from(`Bearer ${token}`);
  const server = https.createServer({key,cert,minVersion:'TLSv1.2',maxHeaderSize:8192}, (req,res)=>{
    const reply = (status,value) => {
      if (res.destroyed) return;
      const body=JSON.stringify(value);
      res.writeHead(status,{'Content-Type':'application/json','Content-Length':Buffer.byteLength(body),'Cache-Control':'no-store','Connection':'close'});
      res.end(body);
    };
    const supplied=Buffer.from(req.headers.authorization??'');
    if (supplied.length !== auth.length || !timingSafeEqual(supplied,auth)) {reply(401,{error:'unauthorized'});req.resume();return;}
    if (req.headers.origin || req.method!=='POST' || req.url!=='/v1/calendar-snapshot') {reply(404,{error:'route_not_supported'});req.resume();return;}
    const length=Number(req.headers['content-length']);
    if (req.headers['transfer-encoding'] || !Number.isSafeInteger(length) || length<=0 || length>MAX_BYTES) {reply(413,{error:'body_size_rejected'});req.resume();return;}
    if (!/^application\/json(?:;\s*charset=utf-8)?$/i.test(req.headers['content-type']??'')) {reply(415,{error:'json_required'});req.resume();return;}
    const chunks=[]; let bytes=0;
    req.on('data',chunk=>{bytes+=chunk.length;if(bytes>MAX_BYTES){req.destroy();return;}chunks.push(chunk);});
    req.on('error',()=>{});
    req.on('end',()=>{
      if(bytes!==length){reply(400,{error:'length_mismatch'});return;}
      try {
        const result=decideSnapshot(state,Buffer.concat(chunks),sourceId);
        if(!result.duplicate){
          fs.mkdirSync(path.dirname(cachePath),{recursive:true});
          const pending=cachePath+'.pending-'+randomUUID();
          // One serialized synchronous commit in this small experiment; ack only follows rename.
          fs.writeFileSync(pending,JSON.stringify(result.state),{encoding:'utf8',flag:'wx',mode:0o600});
          fs.renameSync(pending,cachePath); state=result.state;
        }
        reply(200,{accepted:true,duplicate:result.duplicate,snapshotId:state.snapshot.snapshotId,sequence:state.snapshot.sequence,rowCount:state.snapshot.rowCount,digest:state.digest});
      } catch(error) {reply(error instanceof ProtocolError?error.status:500,{error:error instanceof ProtocolError?error.code:'commit_failed'});}
    });
  });
  server.requestTimeout=10000;server.headersTimeout=5000;server.maxConnections=4;
  server.setTimeout(10000,socket=>socket.destroy());
  await new Promise((resolve,reject)=>{server.once('error',reject);server.listen(0,'127.0.0.1',resolve);});
  return {port:server.address().port,state:()=>structuredClone(state),close:()=>new Promise((resolve,reject)=>server.close(error=>error?reject(error):resolve()))};
}
