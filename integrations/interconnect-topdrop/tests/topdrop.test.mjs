import {test} from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import http from 'node:http';
import {Readable} from 'node:stream';
import {randomUUID,createHash} from 'node:crypto';
import {fileURLToPath} from 'node:url';
import {TopDropBroker,startNativeTopDrop,PRE_BYTES,MAX_BYTES} from '../receiver/topdrop.mjs';

const artifacts=path.resolve(process.env.MAGIC_TEST_ARTIFACTS??path.join(path.dirname(fileURLToPath(import.meta.url)),'../test-artifacts'));
fs.mkdirSync(artifacts,{recursive:true});
const directory=fs.mkdtempSync(path.join(artifacts,'protocol-'));
const source=path.join(directory,'source.bin'),bytes=Buffer.alloc(PRE_BYTES+12345,0x79);
fs.writeFileSync(source,bytes);const sha=createHash('sha256').update(bytes).digest('hex');
const wait=async condition=>{const end=Date.now()+2000;while(!condition()){if(Date.now()>end)throw Error('condition timed out');await new Promise(r=>setTimeout(r,5));}};
async function fixture(t,options={}){
  let authorized=true;
  const broker=new TopDropBroker(auth=>authorized&&auth==='Bearer phone-token'?'owner-one':null,options);
  const server=http.createServer((req,res)=>{void broker.handle(req,res);});
  await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
  const origin='http://127.0.0.1:'+server.address().port;
  const native=await startNativeTopDrop(broker,{port:0,key:'private-native-test-key',settings:options.settings});
  let link;
  t.after(async()=>{link?.abort();broker.close();await native.close();server.closeAllConnections();await new Promise(resolve=>server.close(resolve));});
  // Each owned ephemeral server has its own lifetime. Do not let undici reuse a
  // pooled socket from a previous fixture if Windows quickly recycles its port.
  const phone=async(route,body)=>fetch(origin+'/v3/topdrop/'+route,{method:'POST',headers:{Authorization:'Bearer phone-token','Content-Type':'application/json',Connection:'close'},body:JSON.stringify(body)});
  const connect=async()=>{
    link=new AbortController();
    const response=await new Promise((resolve,reject)=>{
      const request=http.request(origin+'/v3/topdrop/link',{method:'POST',agent:false,signal:link.signal,
        headers:{Authorization:'Bearer phone-token'}},resolve);
      request.on('error',reject);request.end('{}');
    });
    assert.equal(response.statusCode,200);
    const reader=Readable.toWeb(response).getReader();
    assert.match(new TextDecoder().decode((await reader.read()).value),/ready/);
    return {reader,disconnect:async()=>{link.abort();await wait(()=>!broker.view().ready);}};
  };
  const control=(route,body,headers={})=>new Promise((resolve,reject)=>{
    const request=http.request(native.url+route,{method:'POST',agent:false,headers:{'X-Interconnect-Native':'private-native-test-key','Content-Type':'application/json',...headers}},response=>{
      const chunks=[];response.on('data',chunk=>chunks.push(chunk));response.on('end',()=>resolve(new Response(Buffer.concat(chunks),{status:response.statusCode})));
    });request.on('error',reject);request.end(JSON.stringify(body));
  });
  return {broker,server,phone,connect,control,nativeUrl:native.url,revoke:()=>{authorized=false;broker.revoke();}};
}
test('native device menu advertises only the current stream and cannot retarget a selection',async t=>{
  const settings={snapshot:()=>({revision:1,device:{id:'private-id',name:'测试手机',connected:true,token:'private-pairing'}})};
  const f=await fixture(t,{settings});
  async function event(){
    const response=await fetch(f.nativeUrl+'/events',{headers:{'X-Interconnect-Native':'private-native-test-key'}});
    const reader=response.body.getReader();
    try{
      let raw='';
      while(!raw.includes('\n')){const next=await reader.read();assert.equal(next.done,false);raw+=new TextDecoder().decode(next.value);}
      assert.doesNotMatch(raw,/private-id|private-pairing|phone-token/);
      return JSON.parse(raw.split('\n')[0]);
    }finally{await reader.cancel();}
  }
  assert.equal((await event()).sendTarget,null);
  const first=await f.connect(),before=(await event()).sendTarget;
  assert.equal(before.name,'测试手机');assert.equal(before.channel,f.broker.phone.id);
  const drag=randomUUID(),body={drag,paths:[source],channel:before.channel};
  assert.equal((await f.control('/menu-begin',{drag,paths:[source]})).status,409);
  await first.disconnect();await f.connect();
  assert.equal((await f.control('/menu-begin',body)).status,409);
  assert.equal(f.broker.job,null);
  const channel=(await event()).sendTarget.channel;
  assert.notEqual(channel,before.channel);
  const response=await f.control('/menu-begin',{...body,channel});
  assert.equal(response.status,200);
  const id=(await response.json()).job.id;
  assert.equal((await f.control('/menu-begin',{...body,drag:randomUUID(),channel})).status,409);
  assert.equal((await f.control('/menu-commit',{drag,id,channel:before.channel})).status,409);
  assert.equal(f.broker.job.state,'preparing');
  assert.equal((await f.control('/menu-commit',{drag,id,channel})).status,200);
  assert.equal(f.broker.job.state,'committed');
});
// Hold a real filesystem check at a known stage. No timing assumptions about
// when the HTTP client reads its last byte or when Windows schedules the stat.
function pauseSourceStat(t, file, ordinal) {
  const entered = Promise.withResolvers(), resume = Promise.withResolvers();
  const stat = fs.promises.stat;
  let calls = 0;
  t.mock.method(fs.promises, 'stat', async function (name, ...args) {
    if (name === file && ++calls === ordinal) {
      entered.resolve();
      await resume.promise;
    }
    return stat.call(this, name, ...args);
  });
  t.after(resume.resolve);
  return {entered: entered.promise, release: resume.resolve};
}

for (const stage of ['pre', 'rest']) {
  test('slow final stat withholds HTTP completion for ' + stage, {timeout: 10000}, async t => {
    const f = await fixture(t);
    await f.connect();
    const drag = randomUUID();
    const {job: {id}} = await (await f.control('/begin', {paths: [source], drag})).json();
    const read = async phase => {
      const response = await f.phone('data', {id, index: 0, stage: phase});
      assert.equal(response.status, 200);
      const expected = phase === 'pre' ? bytes.subarray(0, PRE_BYTES) : bytes.subarray(PRE_BYTES);
      assert.equal(Number(response.headers.get('content-length')), expected.length);
      assert.ok(Buffer.from(await response.arrayBuffer()).equals(expected), 'exact response bytes');
    };
    const commit = async () => assert.equal((await f.control('/commit', {id, drag})).status, 200);
    if (stage === 'rest') {
      await read('pre');
      await commit();
    }

    const gate = pauseSourceStat(t, source, 2);
    let submitted = 0;
    f.server.prependOnceListener('request', (req, res) => {
      assert.equal(req.url, '/v3/topdrop/data');
      for (const method of ['write', 'end']) {
        const send = res[method];
        t.mock.method(res, method, function (data, ...args) {
          if (Buffer.isBuffer(data)) submitted += data.length;
          return send.call(this, data, ...args);
        });
      }
    });
    const phaseRead = read(stage);
    await gate.entered;
    const beforeValidation = submitted;
    gate.release();
    await phaseRead;
    if (stage === 'pre') {
      await commit();
      await read('rest');
    }
    assert.equal((await f.phone('verify', {id, index: 0, sha256: sha})).status, 200);
    assert.equal((await f.phone('saved', {id, index: 0})).status, 200);
    assert.equal(f.broker.view().job.state, 'complete');
    const length = stage === 'pre' ? PRE_BYTES : bytes.length - PRE_BYTES;
    assert.ok(beforeValidation > 0 && beforeValidation < length,
      'expected a streaming, incomplete body during the final stat; submitted ' + beforeValidation + '/' + length);
  });
}

test('duplicate data request cannot enter a slow initial stat', {timeout: 10000}, async t => {
  const f = await fixture(t);
  await f.connect();
  const {job: {id}} = await f.broker.begin([source], randomUUID());
  const request = {id, index: 0, stage: 'pre'};
  const gate = pauseSourceStat(t, source, 1);
  const first = f.phone('data', request).then(async res =>
    res.ok && Buffer.from(await res.arrayBuffer()).equals(bytes.subarray(0, PRE_BYTES))).catch(() => false);
  await gate.entered;
  let duplicate, error;
  try {
    duplicate = await f.phone('data', request);
    if (duplicate.ok) await duplicate.arrayBuffer();
    else error = (await duplicate.json()).error;
  } finally {
    gate.release();
  }
  assert.equal(duplicate.status, 409, 'second request must not read or hash the same range');
  assert.equal(error, 'file_not_available');
  assert.ok(await first);
  assert.equal(f.broker.job.files[0].offset, PRE_BYTES);
});

for (const interruption of ['cancel', 'revoke', 'source changed']) {
  test('incomplete HTTP body on ' + interruption + ' during final stat', {timeout: 10000}, async t => {
    const f = await fixture(t);
    await f.connect();
    const file = path.join(directory, 'interruption-' + interruption + '.bin');
    const content = Buffer.alloc(8193, 0x27);
    fs.writeFileSync(file, content);
    const drag = randomUUID();
    const {job: {id}} = await f.broker.begin([file], drag);
    const gate = pauseSourceStat(t, file, 2);
    const complete = f.phone('data', {id, index: 0, stage: 'pre'}).then(async res =>
      res.ok && Buffer.from(await res.arrayBuffer()).equals(content)).catch(() => false);
    await gate.entered;
    try {
      if (interruption === 'cancel') await f.control('/cancel', {id});
      else if (interruption === 'revoke') f.revoke();
      else fs.appendFileSync(file, 'changed');
    } finally {
      gate.release();
    }
    assert.equal(await complete, false, 'the receiver must not expose a complete copy');
    await wait(() => !f.broker.job.files[0].busy);
    assert.equal(f.broker.job.files[0].digest, null);
    assert.equal(f.broker.job.state, interruption === 'cancel' ? 'canceled' : 'failed');
    assert.notEqual((await f.phone('saved', {id, index: 0})).status, 200);
  });
}

test('requires an explicitly enabled paired phone before reading a source',async t=>{
  const f=await fixture(t);const response=await f.control('/begin',{paths:[source],drag:randomUUID()});assert.equal(response.status,409);assert.equal(f.broker.job,null);
});
test('permission replies require the active paired link and remain available with files disabled',async t=>{
  const f=await fixture(t),state={notificationsAuthorized:false,notificationsEnabled:false,castActive:false,controlActive:false,accessibilityAuthorized:false};
  assert.equal((await f.phone('feature-state',state)).status,400);
  await f.connect();f.broker.enabled=false;let changes=0;f.broker.on('change',()=>changes++);
  assert.equal((await f.phone('feature-state',state)).status,200);assert.equal(changes,1);
  assert.equal((await f.phone('feature-state',state)).status,200);assert.equal(changes,1,'identical replies do not repaint settings');
  assert.equal((await f.phone('feature-state',{...state,castActive:'yes'})).status,400);
  f.revoke();assert.equal((await f.phone('feature-state',state)).status,401);assert.equal(f.broker.remoteFeatures,null);
});
test('pretransfer is capped; Drop unlocks remaining bytes; SHA and saved ack finish',async t=>{
  const f=await fixture(t);await f.connect();const drag=randomUUID();
  const begin=await (await f.control('/begin',{paths:[source],drag})).json(),id=begin.job.id;
  let response=await f.phone('data',{id,index:0,stage:'pre'});assert.equal(response.status,200);assert.equal((await response.arrayBuffer()).byteLength,PRE_BYTES);
  response=await f.phone('data',{id,index:0,stage:'rest'});assert.equal(response.status,409);assert.equal(f.broker.view().job.state,'preparing');
  assert.equal((await f.control('/commit',{id,drag})).status,200);
  // The synthetic post-Drop DragLeave must not revoke a committed copy.
  await f.control('/cancel',{id});assert.equal(f.broker.view().job.state,'committed');
  response=await f.phone('data',{id,index:0,stage:'rest'});assert.deepEqual(Buffer.from(await response.arrayBuffer()),bytes.subarray(PRE_BYTES));
  assert.equal((await f.phone('saved',{id,index:0})).status,409);
  assert.equal((await f.phone('verify',{id,index:0,sha256:sha})).status,200);
  assert.equal(f.broker.view().job.state,'committed');
  assert.equal((await f.phone('saved',{id,index:0})).status,200);assert.equal(f.broker.view().job.state,'complete');
  assert.deepEqual(fs.readFileSync(source),bytes,'the dragged original is not moved or modified');
});
test('leaving/Esc before Drop revokes cached bytes and late commits',async t=>{
  const f=await fixture(t);await f.connect();const drag=randomUUID();const begin=await (await f.control('/begin',{paths:[source],drag})).json();const id=begin.job.id;
  const pre=await f.phone('data',{id,index:0,stage:'pre'});await pre.arrayBuffer();
  await f.control('/cancel',{drag});assert.equal(f.broker.view().job.state,'canceled');
  assert.equal((await f.control('/commit',{id,drag})).status,410);
  assert.equal((await f.phone('data',{id,index:0,stage:'rest'})).status,410);
});
test('cancel wins while filesystem validation is still pending',async t=>{
  const f=await fixture(t);await f.connect();const drag=randomUUID();const pending=f.broker.begin([source],drag);
  const id=f.broker.job.id;f.broker.cancel(id);await assert.rejects(pending);assert.equal(f.broker.job.state,'canceled');
});
test('an old leave never cancels a newer drag',async t=>{
  const f=await fixture(t);await f.connect();const first=await f.broker.begin([source],randomUUID());
  const next=await f.broker.begin([source],randomUUID());await f.control('/cancel',{id:first.job.id});
  assert.equal(f.broker.view().job.id,next.job.id);assert.equal(f.broker.view().job.state,'preparing');
});
test('disconnect revokes uncommitted pretransfer',async t=>{
  const f=await fixture(t);const connection=await f.connect();await f.broker.begin([source],randomUUID());await connection.disconnect();assert.equal(f.broker.view().job.state,'canceled');
});
test('closing phone reception releases a committed slot instead of blocking later drags',async t=>{
  const f=await fixture(t);const connection=await f.connect();const drag=randomUUID();const {job:{id}}=await f.broker.begin([source],drag);
  f.broker.commit(id,drag);await connection.disconnect();assert.equal(f.broker.view().job.state,'failed');
  await f.connect();const next=await f.broker.begin([source],randomUUID());assert.equal(next.job.state,'preparing');
});
test('browser Origin, wrong token and LAN Host cannot invoke native controls',async t=>{
  const f=await fixture(t);await f.connect();
  for(const headers of [{Origin:'http://localhost'},{'X-Interconnect-Native':'bad'},{Host:'192.168.1.2'},{'Sec-Fetch-Site':'same-origin'}])assert.equal((await f.control('/begin',{paths:[source],drag:randomUUID()},headers)).status,403);
  const response=await f.phone('data',{id:randomUUID(),index:0,stage:'pre'});assert.equal(response.status,410);
});
test('modified sources cannot be verified or saved',async t=>{
  const f=await fixture(t);await f.connect();const changed=path.join(directory,'changed.bin');fs.writeFileSync(changed,'before');
  const drag=randomUUID();const {job:{id}}=await f.broker.begin([changed],drag);fs.writeFileSync(changed,'after changed');
  assert.equal((await f.phone('data',{id,index:0,stage:'pre'})).status,409);assert.equal((await f.phone('saved',{id,index:0})).status,410);
});
test('folders, duplicate paths, overlarge file metadata and too many paths are refused',async t=>{
  const f=await fixture(t);await f.connect();
  await assert.rejects(f.broker.begin([directory],randomUUID()));
  await assert.rejects(f.broker.begin([source,source],randomUUID()));
  await assert.rejects(f.broker.begin(Array(17).fill(source),randomUUID()));
  // Exercise the size boundary without allocating a multi-GiB test file.
  const original=fs.promises.stat;
  t.mock.method(fs.promises,'stat',async source=>new Proxy(await original(source),{get:(target,key)=>key==='size'?MAX_BYTES+1:Reflect.get(target,key)}));
  await assert.rejects(f.broker.begin([source],randomUUID()));
});
test('empty files and a shared batch pre-budget are well defined',async t=>{
  const f=await fixture(t);await f.connect();const empty=path.join(directory,'empty.txt');fs.writeFileSync(empty,'');
  const second=path.join(directory,'second.bin');fs.writeFileSync(second,'x');
  const drag=randomUUID();const {job:{id}}=await f.broker.begin([source,second,empty],drag);
  assert.equal(f.broker.job.files.reduce((n,x)=>n+x.pre,0),PRE_BYTES);assert.equal(f.broker.job.files[1].pre,0);
  const zero=await f.phone('data',{id,index:2,stage:'pre'});assert.equal(zero.status,200);assert.equal((await zero.arrayBuffer()).byteLength,0);
  const emptyHash=createHash('sha256').update('').digest('hex');
  assert.equal(f.broker.job.files[2].digest,emptyHash);
  f.broker.commit(id,drag);
  assert.equal((await f.phone('verify',{id,index:2,sha256:emptyHash})).status,200);
  // The Android receiver skips pre for nonempty files once the batch budget is spent.
  const rest=await f.phone('data',{id,index:1,stage:'rest'});
  assert.equal(rest.status,200);
  assert.equal(await rest.text(),'x');
  assert.equal((await f.phone('verify',{id,index:1,sha256:createHash('sha256').update('x').digest('hex')})).status,200);
});
test('empty response reports a source change before sending success headers', {timeout: 10000}, async t => {
  const f = await fixture(t);
  await f.connect();
  const empty = path.join(directory, 'empty-changed-at-stat.txt');
  fs.writeFileSync(empty, '');
  const {job: {id}} = await f.broker.begin([empty], randomUUID());
  const gate = pauseSourceStat(t, empty, 2);
  const pending = f.phone('data', {id, index: 0, stage: 'pre'});
  await gate.entered;
  try {
    fs.appendFileSync(empty, 'changed');
  } finally {
    gate.release();
  }
  const response = await pending;
  assert.equal(response.status, 409);
  assert.deepEqual(await response.json(), {error: 'source_changed'});
  assert.equal(f.broker.job.files[0].digest, null);
});
test('pair revocation rejects all previous capabilities',async t=>{
  const f=await fixture(t);await f.connect();const drag=randomUUID();const {job:{id}}=await f.broker.begin([source],drag);
  f.revoke();assert.equal(f.broker.view().ready,false);assert.equal(f.broker.view().job.state,'failed');
  assert.equal((await f.phone('data',{id,index:0,stage:'pre'})).status,401);
});
test('a mismatched digest permanently rejects publication',async t=>{
  const f=await fixture(t);await f.connect();const small=path.join(directory,'digest.txt');fs.writeFileSync(small,'checksum');
  const drag=randomUUID();const {job:{id}}=await f.broker.begin([small],drag);
  await (await f.phone('data',{id,index:0,stage:'pre'})).arrayBuffer();f.broker.commit(id,drag);
  assert.equal((await f.phone('verify',{id,index:0,sha256:'0'.repeat(64)})).status,409);
  assert.equal(f.broker.view().job.state,'failed');assert.equal((await f.phone('saved',{id,index:0})).status,410);
});
test('phone preflight failure makes a subsequent drop invalid',async t=>{
  const f=await fixture(t);await f.connect();const drag=randomUUID();const {job:{id}}=await f.broker.begin([source],drag);
  assert.equal((await f.phone('failed',{id,index:0})).status,200);assert.equal((await f.control('/commit',{id,drag})).status,410);
});
test('only acknowledged phone saves create persistent outgoing records',async t=>{
  const historyFile=path.join(directory,'receipts.json');const f=await fixture(t,{historyFile});await f.connect();
  const small=path.join(directory,'history.txt');fs.writeFileSync(small,'saved');const drag=randomUUID();const {job:{id}}=await f.broker.begin([small],drag);
  assert.equal(f.broker.panelRecords('owner-one').length,0);
  await (await f.phone('data',{id,index:0,stage:'pre'})).arrayBuffer();f.broker.commit(id,drag);
  const digest=createHash('sha256').update('saved').digest('hex');await f.phone('verify',{id,index:0,sha256:digest});
  assert.equal(f.broker.panelRecords('owner-one').length,0);await f.phone('saved',{id,index:0});
  const restored=new TopDropBroker(()=>null,{historyFile});assert.equal(restored.panelRecords('owner-one').length,1);
  assert.equal(restored.panelRecords('other').length,0);assert.equal(restored.panelRecords('owner-one')[0].status,'complete');restored.close();
});
