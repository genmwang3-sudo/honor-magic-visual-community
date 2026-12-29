import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {randomUUID} from 'node:crypto';
import {FileStore,sha,hashFile} from './file-transfer.mjs';

function fixture(){
  const root=path.resolve(process.env.MAGIC_TEST_ARTIFACTS??'test-artifacts','downloads-'+randomUUID());
  const downloadDirectory=path.join(root,'模拟重定向下载');
  const directory=path.join(root,'private');
  return {root,downloadDirectory,directory,store:new FileStore(directory,{downloadDirectory})};
}
function prepare(store,name='手机文件.txt'){
  const bytes=Buffer.from('Magic transfer fixture '+randomUUID());
  const meta={transferId:randomUUID(),name,size:bytes.length,sha256:sha(bytes)};
  store.begin('owner',meta);store.chunk('owner',meta.transferId,0,bytes,sha(bytes));
  return {meta,bytes};
}
test('Downloads appear after complete; existing names survive, duplicate receipts do not recopy',async()=>{
  const f=fixture(),{meta,bytes}=prepare(f.store);
  fs.mkdirSync(f.downloadDirectory,{recursive:true});fs.writeFileSync(path.join(f.downloadDirectory,meta.name),'existing');
  assert.deepEqual(fs.readdirSync(f.downloadDirectory),[meta.name]);
  await f.store.complete('owner',meta.transferId);
  const m=f.store.load(meta.transferId,'owner');
  assert.equal(m.savedName,'手机文件 (1).txt');assert.equal(path.isAbsolute(m.savedName),false);
  assert.equal(fs.readFileSync(path.join(f.downloadDirectory,meta.name),'utf8'),'existing');
  assert.deepEqual(fs.readFileSync(path.join(f.downloadDirectory,m.savedName)),bytes);
  // Editing the user copy must not damage private retry data or cause a duplicate export.
  fs.writeFileSync(path.join(f.downloadDirectory,m.savedName),'user edited');
  assert.equal((await f.store.complete('owner',meta.transferId)).duplicate,true);
  assert.equal(fs.readdirSync(f.downloadDirectory).length,2);
  assert.equal(await hashFile(path.join(f.store.incoming,meta.transferId,meta.name)),meta.sha256);
});
test('copy-before-receipt crash recovers without a second copy',async()=>{
  const f=fixture(),{meta}=prepare(f.store);await f.store.complete('owner',meta.transferId);
  const m=f.store.load(meta.transferId,'owner');
  fs.writeFileSync(f.store.recordPath(meta.transferId),JSON.stringify({...m,complete:false,savedName:undefined}));
  fs.writeFileSync(f.store.recordPath(meta.transferId)+'.download',JSON.stringify({state:'copying',name:m.savedName}));
  const restarted=new FileStore(f.directory,{downloadDirectory:f.downloadDirectory});
  assert.equal((await restarted.complete('owner',meta.transferId)).complete,true);
  assert.deepEqual(fs.readdirSync(f.downloadDirectory),[m.savedName]);
});
test('unavailable Downloads never acknowledge success; retry needs no upload',async()=>{
  const f=fixture(),{meta}=prepare(f.store);
  const blocked=path.join(f.root,'blocked');fs.writeFileSync(blocked,'directory is temporarily unavailable');
  f.store=new FileStore(f.directory,{downloadDirectory:blocked});
  await assert.rejects(()=>f.store.complete('owner',meta.transferId),/downloads_save_failed/);
  assert.equal(f.store.status('owner',meta.transferId).complete,false);
  assert.equal(f.store.status('owner',meta.transferId).offset,meta.size);
  const recovered=path.join(f.root,'restored-downloads');
  const restarted=new FileStore(f.directory,{downloadDirectory:recovered});
  assert.equal((await restarted.complete('owner',meta.transferId)).complete,true);
  assert.equal(await hashFile(path.join(recovered,meta.name)),meta.sha256);
});
test('simultaneous same-name files use exclusive destinations',async()=>{
  const f=fixture(),a=prepare(f.store),b=prepare(f.store);
  await Promise.all([f.store.complete('owner',a.meta.transferId),f.store.complete('owner',b.meta.transferId)]);
  const ma=f.store.load(a.meta.transferId,'owner'),mb=f.store.load(b.meta.transferId,'owner');
  assert.notEqual(ma.savedName,mb.savedName);
  for(const m of [ma,mb])assert.equal(await hashFile(path.join(f.downloadDirectory,m.savedName)),m.sha256);
});
test('failed hash or revoked authorization cannot publish a download',async()=>{
  const f=fixture(),{meta}=prepare(f.store);
  await assert.rejects(()=>f.store.complete('owner',meta.transferId,()=>false),/authorization_revoked/);
  assert.deepEqual(fs.readdirSync(f.downloadDirectory),[]);
  fs.writeFileSync(path.join(f.store.incoming,meta.transferId,'payload.part'),'bad');
  await assert.rejects(()=>f.store.complete('owner',meta.transferId),/file_digest_mismatch/);
  assert.deepEqual(fs.readdirSync(f.downloadDirectory),[]);
});
test('received filenames cannot collide with private publication receipts',async()=>{
  const f=fixture();
  for(const name of ['download-receipt.json','payload.part']){
    const {meta,bytes}=prepare(f.store,name);
    assert.equal((await f.store.complete('owner',meta.transferId)).complete,true);
    assert.deepEqual(fs.readFileSync(path.join(f.downloadDirectory,name)),bytes);
  }
});
