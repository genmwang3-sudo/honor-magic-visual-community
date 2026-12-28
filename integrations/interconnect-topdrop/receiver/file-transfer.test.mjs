import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import https from 'node:https';
import {randomUUID,randomBytes,createHash} from 'node:crypto';
import {FileStore,CHUNK,MAX_FILE,sha,hashFile,safeName} from './file-transfer.mjs';
import {startDeviceServer} from './device-server.mjs';
const root=path.resolve(process.env.MAGIC_TEST_ARTIFACTS??'test-artifacts'),owner='synthetic-owner';
function store(){return new FileStore(path.join(root,'files-'+randomUUID()));}
function meta(bytes,name='测试文件.bin'){return {transferId:randomUUID(),name,size:bytes.length,sha256:sha(bytes)};}
test('file names, maximum size, owner isolation, chunk order and corruption fail closed',async()=>{
  const s=store(),bytes=randomBytes(31),m=meta(bytes);s.begin(owner,m);
  for(const name of ['../outside','C:\\secret.txt','file:stream','CON.txt','.hidden','trailing.','bad\u0000name'])assert.throws(()=>safeName(name));
  assert.throws(()=>s.begin(owner,{...m,transferId:randomUUID(),size:MAX_FILE+1}));assert.throws(()=>s.status('other',m.transferId),/wrong_transfer_owner/);
  assert.throws(()=>s.chunk(owner,m.transferId,1,bytes,sha(bytes)),/invalid_chunk|offset_conflict/);
  assert.throws(()=>s.chunk(owner,m.transferId,0,bytes,'0'.repeat(64)),/chunk_digest_mismatch/);
  await assert.rejects(()=>s.complete(owner,m.transferId),/file_incomplete/);
  s.chunk(owner,m.transferId,0,bytes,sha(bytes));assert.equal(s.chunk(owner,m.transferId,0,bytes,sha(bytes)).duplicate,true);
  const conflicting=Buffer.from(bytes);conflicting[0]^=1;assert.throws(()=>s.chunk(owner,m.transferId,0,conflicting,sha(conflicting)),/chunk_retry_conflict/);
  await assert.rejects(()=>s.complete(owner,m.transferId,()=>false),/authorization_revoked/);
  const part=path.join(s.incoming,m.transferId,'payload.part');const fd=fs.openSync(part,'r+');fs.writeSync(fd,Buffer.from([bytes[0]^1]),0,1,0);fs.closeSync(fd);
  await assert.rejects(()=>s.complete(owner,m.transferId),/file_digest_mismatch/);assert.equal(s.status(owner,m.transferId).complete,false);
});
test('restart truncates only unacknowledged tail; lost final receipt and rename-before-metadata recover',async()=>{
  let s=store();const bytes=randomBytes(CHUNK+17),m=meta(bytes);s.begin(owner,m);s.chunk(owner,m.transferId,0,bytes.subarray(0,CHUNK),sha(bytes.subarray(0,CHUNK)));
  fs.appendFileSync(path.join(s.incoming,m.transferId,'payload.part'),Buffer.alloc(100,7));s=new FileStore(s.directory);
  assert.equal(s.status(owner,m.transferId).offset,CHUNK);s.chunk(owner,m.transferId,CHUNK,bytes.subarray(CHUNK),sha(bytes.subarray(CHUNK)));
  fs.renameSync(path.join(s.incoming,m.transferId,'payload.part'),path.join(s.incoming,m.transferId,m.name));
  s=new FileStore(s.directory);const result=await s.complete(owner,m.transferId);assert.equal(result.complete,true);assert.equal(await hashFile(path.join(s.incoming,m.transferId,m.name)),sha(bytes));
  assert.equal((await s.complete(owner,m.transferId)).duplicate,true);
});
test('boundary and large files transfer both directions with exact hashes',async()=>{
  const s=store(),results=[];const pattern=randomBytes(CHUNK);
  for(const size of [0,1,CHUNK-1,CHUNK,CHUNK+1,8*CHUNK+17,64*CHUNK+31]){
    const source=path.join(s.directory,'synthetic-'+size+'.bin');const fd=fs.openSync(source,'wx');const expected=createHash('sha256');
    try{for(let offset=0;offset<size;offset+=CHUNK){const b=pattern.subarray(0,Math.min(CHUNK,size-offset));fs.writeSync(fd,b);expected.update(b);}fs.fsyncSync(fd);}finally{fs.closeSync(fd);}
    const digest=expected.digest('hex'),m={transferId:randomUUID(),name:'往返-'+size+'.bin',size,sha256:digest};const start=performance.now();s.begin(owner,m);
    for(let offset=0;offset<size;offset+=CHUNK){const b=pattern.subarray(0,Math.min(CHUNK,size-offset));s.chunk(owner,m.transferId,offset,b,sha(b));}
    await s.complete(owner,m.transferId);const offer=await s.offer(owner,source);const received=createHash('sha256');
    for(let offset=0;offset<size;offset+=CHUNK){const r=s.download(owner,offer.transferId,offset);assert.equal(r.digest,sha(r.bytes));received.update(r.bytes);}
    assert.equal(received.digest('hex'),digest);assert.equal(await hashFile(path.join(s.incoming,m.transferId,m.name)),digest);
    results.push({size,sha256:digest,roundTripVerified:true,elapsedMs:Math.round(performance.now()-start)});
  }
  fs.writeFileSync(path.join(root,'file-size-results.json'),JSON.stringify(results,null,2));
});
test('HTTPS interruption, duplicate chunks, restart resume, download and authorization revocation',async()=>{
  const options={host:'127.0.0.1',port:0,downloadPort:0,key:fs.readFileSync(path.join(root,'localhost-key.pem')),cert:fs.readFileSync(path.join(root,'localhost-cert.pem')),pairKey:randomBytes(32).toString('hex'),pairExpiresAt:Date.now()+60000,directory:path.join(root,'file-http-'+randomUUID())};
  let server=await startDeviceServer(options),token;
  const post=(route,body,extra={},binary=false)=>new Promise((resolve,reject)=>{
    const bytes=Buffer.isBuffer(body)?body:Buffer.from(JSON.stringify(body));const req=https.request({host:'127.0.0.1',port:server.port,method:'POST',path:route,ca:options.cert,agent:false,headers:{Authorization:'Bearer '+(token??options.pairKey),'Content-Type':Buffer.isBuffer(body)?'application/octet-stream':'application/json','Content-Length':bytes.length,...extra}},res=>{const chunks=[];res.on('data',c=>chunks.push(c));res.on('end',()=>{const b=Buffer.concat(chunks);resolve({status:res.statusCode,body:binary&&res.statusCode===200?b:JSON.parse(b),headers:res.headers});});});req.on('error',reject);req.end(bytes);
  });
  try{
    token=(await post('/v1/pair',{sourceId:randomUUID(),model:'Synthetic',androidApi:37,appVersion:'0.3.0-lab'})).body.token;
    const bytes=randomBytes(2*CHUNK+13),m=meta(bytes);assert.equal((await post('/v1/files/begin',m)).status,200);
    await new Promise(resolve=>{const req=https.request({host:'127.0.0.1',port:server.port,path:'/v1/files/chunk/'+m.transferId,method:'POST',ca:options.cert,headers:{Authorization:'Bearer '+token,'Content-Type':'application/octet-stream','Content-Length':CHUNK,'X-Offset':'0','X-Chunk-SHA256':sha(bytes.subarray(0,CHUNK))}});req.on('error',()=>resolve());req.write(bytes.subarray(0,CHUNK/2));setTimeout(()=>{req.destroy();resolve();},40);});
    assert.equal((await post('/v1/files/status',{transferId:m.transferId})).body.offset,0);
    const first=bytes.subarray(0,CHUNK),headers={'X-Offset':'0','X-Chunk-SHA256':sha(first)};assert.equal((await post('/v1/files/chunk/'+m.transferId,first,headers)).body.offset,CHUNK);
    assert.equal((await post('/v1/files/chunk/'+m.transferId,first,headers)).body.duplicate,true);
    await server.close();server=await startDeviceServer(options);assert.equal((await post('/v1/files/status',{transferId:m.transferId})).body.offset,CHUNK);
    for(let offset=CHUNK;offset<bytes.length;offset+=CHUNK){const b=bytes.subarray(offset,offset+CHUNK);assert.equal((await post('/v1/files/chunk/'+m.transferId,b,{'X-Offset':String(offset),'X-Chunk-SHA256':sha(b)})).status,200);}
    assert.equal((await post('/v1/files/complete',{transferId:m.transferId})).body.sha256,sha(bytes));
    const source=path.join(options.directory,'offered-source.bin');fs.writeFileSync(source,bytes);const offer=await server.offerFile(source);
    assert.equal((await post('/v1/files/offers',{})).body.files.length,1);const all=[];
    for(let offset=0;offset<bytes.length;offset+=CHUNK){const r=await post('/v1/files/download',{transferId:offer.transferId,offset},{},true);assert.equal(r.status,200);assert.equal(r.headers['x-chunk-sha256'],sha(r.body));all.push(r.body);}assert.equal(sha(Buffer.concat(all)),sha(bytes));
    server.revokePairing();assert.equal((await post('/v1/files/offers',{})).status,401);assert.equal((await post('/v1/files/status',{transferId:m.transferId})).status,401);
  }finally{await server.close();}
});
