import test from 'node:test';
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {randomUUID} from 'node:crypto';
import http from 'node:http';
import {createInterface} from 'node:readline';
import {fileURLToPath} from 'node:url';

// Compiles neither a substitute r4 server nor a new product. Use the exact old
// broker from Git; its imports are all Node builtins.
test('r4 PC accepts the newer phone hello; original heartbeat still works; no clipboard fallback',{timeout:6000},async t=>{
  const root=fileURLToPath(new URL('../../../../',import.meta.url));
  const source=execFileSync('git',['show','1e8fa7ffa5f51478bb81bee1f80679966c527a54:integrations/interconnect-topdrop/receiver/topdrop.mjs'],{cwd:root});
  const {TopDropBroker}=await import('data:text/javascript;base64,'+source.toString('base64'));
  const broker=new TopDropBroker(value=>value==='Bearer owned'?'owned-pair':null);
  const server=http.createServer((req,res)=>void broker.handle(req,res));
  await new Promise(r=>server.listen(0,'127.0.0.1',r));
  let stream;
  t.after(async()=>{stream?.destroy();broker.close();server.closeAllConnections();await new Promise(r=>server.close(r));});
  const url='http://127.0.0.1:'+server.address().port+'/v3/topdrop/';
  stream=await new Promise((resolve,reject)=>{
    const req=http.request(url+'link',{method:'POST',agent:false,headers:{Authorization:'Bearer owned'}},resolve);
    req.on('error',reject);req.end(JSON.stringify({heartbeat:1,clipboard:1}));
  });
  assert.equal(stream.statusCode,200);
  const reader=createInterface({input:stream});const {value:line}=await reader[Symbol.asyncIterator]().next();
  const ready=JSON.parse(line);assert.equal(ready.type,'ready');
  const post=(route,body)=>fetch(url+route,{method:'POST',headers:{Authorization:'Bearer owned','Content-Type':'application/json',Connection:'close'},body:JSON.stringify(body)});
  const state={notificationsAuthorized:false,notificationsEnabled:false,castActive:false,
    controlActive:false,accessibilityAuthorized:false,linkId:ready.linkId,heartbeat:ready.nonce,
    clipboardEnabled:true,clipboardConsent:randomUUID()};
  assert.equal((await post('feature-state',state)).status,200);assert.equal(broker.view().ready,true);
  // The legacy dispatcher checks its file-offer lease before rejecting unknown commands.
  const unsupported=await post('clipboard/take',{id:randomUUID()});
  assert.equal(unsupported.status,410);
  assert.deepEqual(await unsupported.json(),{error:'offer_expired'});
  assert.equal(broker.view().ready,true);
});
