import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import https from 'node:https';
import { randomBytes, randomUUID } from 'node:crypto';
import { setTimeout as delay } from 'node:timers/promises';
import { startDeviceServer } from './device-server.mjs';
import { sha, CHUNK, hashFile } from './file-transfer.mjs';
import { CHECKPOINT, LEGACY, STREAM } from './file-stream.mjs';

const root = path.resolve(process.env.MAGIC_TEST_ARTIFACTS??'test-artifacts');
const cert = fs.readFileSync(path.join(root, 'localhost-cert.pem'));
const key = fs.readFileSync(path.join(root, 'localhost-key.pem'));
async function fixture(t, streamEnabled = true) {
  const options = { host:'127.0.0.1', port:0, key, cert, directory: fs.mkdtempSync(path.join(root,'streams-')),
    pairKey:randomBytes(32).toString('hex'), pairExpiresAt:Date.now()+180000, streamEnabled };
  let api = await startDeviceServer(options);
  let token = options.pairKey;
  t.after(() => api.close());
  function call(route, body = {}, extra = {}, auth = token) {
    const bytes = Buffer.isBuffer(body) ? body : Buffer.from(JSON.stringify(body));
    return new Promise((resolve, reject) => {
      const req = https.request({host:options.host,port:api.port,method:'POST',path:route,ca:cert,agent:false,
        headers:{Authorization:'Bearer '+auth,'Content-Length':bytes.length,
          'Content-Type':Buffer.isBuffer(body)?'application/octet-stream':'application/json',...extra}},res=>{
          const chunks=[];res.on('error',reject);res.on('data',b=>chunks.push(b));res.on('end',()=>{
            const data=Buffer.concat(chunks);
            resolve({status:res.statusCode, headers:res.headers, data:res.headers['content-type']==='application/octet-stream'?data:JSON.parse(data)});
          });
        });
      req.on('error',reject);req.end(bytes);
    });
  }
  async function pair() {
    const code=api.refreshPairing().pairKey;
    const result=await call('/v1/pair',{sourceId:randomUUID(),androidApi:33,model:'Synthetic',appVersion:'0.3.0-lab'}, {}, code);
    assert.equal(result.status,200);token=result.data.token;return result.data;
  }
  const paired=await pair();
  async function begin(bytes) {
    const meta={transferId:randomUUID(),name:'example.bin',size:bytes.length,sha256:sha(bytes)};
    assert.equal((await call('/v1/files/begin',meta)).status,200);return meta;
  }
  function partial(meta, prefix) {
    const req = https.request({host:options.host,port:api.port,method:'POST',path:'/v2/files/upload/'+meta.transferId,ca:cert,agent:false,
      headers:{Authorization:'Bearer '+token,'Content-Length':meta.size,'Content-Type':'application/octet-stream','X-Offset':'0'}});
    req.on('error',()=>{});req.write(prefix);return req;
  }
  function rejectUpload(meta, offset) {
    // The server decides a conflict from the headers; do not race the HTTP reply with a large unwanted body.
    return new Promise((resolve,reject)=>{
      const req=https.request({host:options.host,port:api.port,method:'POST',path:'/v2/files/upload/'+meta.transferId,ca:cert,agent:false,
        headers:{Authorization:'Bearer '+token,'Content-Length':meta.size-offset,'Content-Type':'application/octet-stream','X-Offset':offset}},res=>{
          res.resume();res.once('end',()=>{resolve(res.statusCode);req.destroy();});
      });
      req.on('error',reject);req.setTimeout(5000,()=>req.destroy(Error('Missing conflict response')));req.flushHeaders();
    });
  }
  async function checkpoint(id, expected) {
    for(let i=0;i<200;i++){
      const result=await call('/v1/files/status',{transferId:id});
      if(result.data.offset===expected)return;
      await delay(10);
    }
    throw Error('Durable checkpoint was not reached');
  }
  return {call,begin,partial,checkpoint,pair,paired,options,rejectUpload, api:()=>api, token:()=>token,
    restart:async(enabled=options.streamEnabled)=>{await api.close();options.streamEnabled=enabled;api=await startDeviceServer(options);}};
}

test('negotiation requires current authorization, both directions are optional for legacy clients', async t => {
  for (const enabled of [true,false]) {
    const f=await fixture(t,enabled);
    assert.equal(f.paired.capabilities.includes(STREAM),enabled);
    assert.equal((await f.call('/v1/files/capabilities',{protocols:[STREAM,LEGACY]}, {}, 'bad')).status,401);
    const shared=await f.call('/v1/files/capabilities',{protocols:[STREAM,LEGACY]});
    assert.equal(shared.data.protocol,enabled?STREAM:LEGACY);
    assert.equal((await f.call('/v1/files/capabilities',{protocols:[LEGACY]})).data.protocol,LEGACY);
    assert.equal((await f.call('/v1/files/capabilities',{protocols:['unknown']})).status,406);
    if(!enabled)assert.equal((await f.call('/v2/files/download',{})).status,404);
  }
});
test('upload interruption, exclusive writer, restart and lost final receipt', async t => {
  const f=await fixture(t), bytes=randomBytes(2*CHECKPOINT+17), meta=await f.begin(bytes), id=meta.transferId;
  const req=f.partial(meta,bytes.subarray(0,CHECKPOINT+65536));
  try {
    await f.checkpoint(id,CHECKPOINT);
    const block=bytes.subarray(0,CHUNK);
    assert.equal((await f.call('/v1/files/chunk/'+id,block,{'X-Offset':0,'X-Chunk-SHA256':sha(block)})).status,409);
    assert.equal((await f.call('/v1/files/complete',{transferId:id})).status,409);
    assert.equal(await f.rejectUpload(meta,CHECKPOINT),409);
  } finally { req.destroy(); }
  await f.restart();
  assert.equal((await f.call('/v1/files/begin',meta)).data.offset,CHECKPOINT);
  assert.equal(await f.rejectUpload(meta,0),409);
  const suffix=await f.call('/v2/files/upload/'+id,bytes.subarray(CHECKPOINT),{'X-Offset':CHECKPOINT});
  assert.equal(suffix.data.offset,bytes.length);
  assert.equal((await f.call('/v1/files/complete',{transferId:id})).data.complete,true);
  assert.equal((await f.call('/v1/files/complete',{transferId:id})).data.duplicate,true);
  assert.equal(await hashFile(path.join(f.options.directory,'received-files',id,meta.name)),meta.sha256);
});
test('compatibility-only restart finishes an in-flight streaming record via the legacy APK routes', async t => {
  const f=await fixture(t), bytes=randomBytes(CHECKPOINT+CHUNK+173), meta=await f.begin(bytes), id=meta.transferId;
  const partial=f.partial(meta,bytes.subarray(0,CHECKPOINT+31));
  try {await f.checkpoint(id,CHECKPOINT);} finally {partial.destroy();}
  await f.restart(false);
  assert.equal((await f.call('/v1/files/capabilities',{protocols:[STREAM,LEGACY]})).data.protocol,LEGACY);
  let offset=(await f.call('/v1/files/begin',meta)).data.offset;
  assert.equal(offset,CHECKPOINT);
  while(offset<bytes.length) {
    const block=bytes.subarray(offset,offset+CHUNK);
    const result=await f.call('/v1/files/chunk/'+id,block,{'X-Offset':offset,'X-Chunk-SHA256':sha(block)});
    assert.equal(result.data.offset,offset+block.length);offset=result.data.offset;
  }
  assert.equal((await f.call('/v1/files/complete',{transferId:id})).data.sha256,sha(bytes));
});
test('legacy checkpoint can continue as a stream; failed full hash restarts safely at zero', async t => {
  const f=await fixture(t), bytes=randomBytes(CHECKPOINT+71), meta=await f.begin(bytes), id=meta.transferId;
  const first=bytes.subarray(0,CHUNK);
  await f.call('/v1/files/chunk/'+id,first,{'X-Offset':0,'X-Chunk-SHA256':sha(first)});
  const wrong=Buffer.from(bytes.subarray(CHUNK));wrong[1]^=255;
  assert.equal((await f.call('/v2/files/upload/'+id,wrong,{'X-Offset':CHUNK})).data.offset,bytes.length);
  assert.equal((await f.call('/v1/files/complete',{transferId:id})).data.error,'file_digest_mismatch');
  assert.equal((await f.call('/v1/files/status',{transferId:id})).data.offset,0);
  assert.equal((await f.call('/v2/files/upload/'+id,bytes,{'X-Offset':0})).data.offset,bytes.length);
  assert.equal((await f.call('/v1/files/complete',{transferId:id})).data.sha256,sha(bytes));
  const empty=await f.begin(Buffer.alloc(0));
  assert.equal((await f.call('/v1/files/complete',{transferId:empty.transferId})).data.complete,true);
});
test('bad request sizes, forged offsets, paths, wrong owners and corrupt offered lengths are rejected', async t => {
  const f=await fixture(t), bytes=randomBytes(55), meta=await f.begin(bytes), route='/v2/files/upload/'+meta.transferId;
  for(const [body,headers,status] of [[bytes,{'X-Offset':'-1'},422],[Buffer.alloc(5),{'X-Offset':0},409],
      [bytes,{'X-Offset':0,'Content-Type':'text/plain'},413],[bytes,{'X-Offset':0,Origin:'https://example.invalid'},404]]) {
    assert.equal((await f.call(route,body,headers)).status,status);
  }
  assert.equal((await f.call('/v2/files/upload/..',bytes,{'X-Offset':0})).status,422);
  assert.equal((await f.call(route,bytes,{'X-Offset':0},'bad')).status,401);
  const selected=path.join(f.options.directory,'offer.bin');fs.writeFileSync(selected,bytes);
  const offered=await f.api().offerFile(selected);
  const read=offset=>f.call('/v2/files/download',{transferId:offered.transferId,offset});
  const tail=await read(3);
  assert.equal(tail.status,200);assert.deepEqual(tail.data,bytes.subarray(3));
  assert.equal(tail.headers['x-file-sha256'],sha(bytes));assert.equal(tail.headers['x-transfer-id'],offered.transferId);
  assert.equal((await read(bytes.length)).data.length,0);
  assert.equal((await read(bytes.length+1)).status,409);
  fs.appendFileSync(path.join(f.options.directory,'offered-files',offered.transferId,'payload.bin'),Buffer.from('x'));
  assert.equal((await read(0)).status,409);
  f.api().revokePairing();await f.pair();
  assert.equal((await read(0)).status,403);
  assert.equal((await f.call(route,bytes,{'X-Offset':0})).status,403);
});
test('revoking a stalled upload stops the live writer and isolates the saved checkpoint', async t => {
  const f=await fixture(t), bytes=randomBytes(2*CHECKPOINT+777), meta=await f.begin(bytes);
  const req=f.partial(meta,bytes.subarray(0,CHECKPOINT+123));
  const closed=new Promise(resolve=>req.once('close',resolve));
  try {
    await f.checkpoint(meta.transferId,CHECKPOINT);
    f.api().revokePairing();
    await closed;
    assert.equal((await f.call('/v1/files/status',{transferId:meta.transferId})).status,401);
    await f.pair();assert.equal((await f.call('/v1/files/status',{transferId:meta.transferId})).status,403);
    const ledger=JSON.parse(fs.readFileSync(path.join(f.options.directory,'received-files',meta.transferId+'.json')));
    assert.equal(ledger.complete,false);assert.equal(ledger.offset,CHECKPOINT);
  } finally {req.destroy();}
});
test('revocation cuts off an already-open download with a slow reader', async t => {
  const f=await fixture(t), selected=path.join(f.options.directory,'large.bin');
  fs.writeFileSync(selected,randomBytes(3*CHECKPOINT));
  const offer=await f.api().offerFile(selected), body=Buffer.from(JSON.stringify({transferId:offer.transferId,offset:0}));
  const response=await new Promise((resolve,reject)=>{
    const req=https.request({host:'127.0.0.1',port:f.api().port,ca:cert,agent:false,path:'/v2/files/download',method:'POST',
      headers:{Authorization:'Bearer '+f.token(),'Content-Type':'application/json','Content-Length':body.length}},resolve);
    req.on('error',reject);req.end(body);
  });
  assert.equal(response.statusCode,200);
  f.api().revokePairing();
  let count=0;
  try {for await(const piece of response)count+=piece.length;} catch {}
  assert.ok(count<offer.size);
  assert.equal(response.complete,false);
});
