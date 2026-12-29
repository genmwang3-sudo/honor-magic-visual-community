import assert from 'node:assert/strict';
import test from 'node:test';
import fs from 'node:fs';
import path from 'node:path';
import https from 'node:https';
import { checkServerIdentity } from 'node:tls';
import { randomUUID, randomBytes, createHash, X509Certificate } from 'node:crypto';
import { fileURLToPath } from 'node:url';
import { decideSnapshot, validateSnapshot } from './protocol.mjs';
import { startReceiver } from './receiver.mjs';
const root=path.dirname(fileURLToPath(import.meta.url));
const sourceId='11111111-1111-4111-8111-111111111111';
const instant=Date.parse;
function timed(id,start,end){return {calendarId:'10',eventId:id,title:'Synthetic class',location:'Test room',eventTimeZone:'Asia/Shanghai',beginEpochMs:instant(start),endEpochMs:instant(end),allDay:false};}
function sample(sequence=1){return {
  schemaVersion:1,sourceId,snapshotId:randomUUID(),sequence,generatedAtEpochMs:Date.now(),complete:true,truncated:false,
  window:{startDate:'2026-11-04',endDateExclusive:'2026-11-07',timeZone:'Asia/Shanghai',startEpochMs:instant('2026-11-04T00:00:00+08:00'),endEpochMs:instant('2026-11-07T00:00:00+08:00')},
  calendars:[{id:'10',displayName:'Synthetic calendar'}],rowCount:5,instances:[
    timed('1','2026-11-04T10:05:00+08:00','2026-11-04T11:50:00+08:00'),
    timed('1','2026-11-05T10:05:00+08:00','2026-11-05T11:50:00+08:00'),
    {...timed('2','2026-11-04T00:00:00Z','2026-11-05T00:00:00Z'),title:'Synthetic all-day',allDay:true,startDate:'2026-11-04',endDateExclusive:'2026-11-05'},
    timed('3','2026-11-03T23:30:00+08:00','2026-11-04T01:00:00+08:00'),
    timed('4','2026-11-04T00:00:00+08:00','2026-11-04T00:00:00+08:00')
  ]};}
const bytes=s=>Buffer.from(JSON.stringify(s));
test('ordinary, recurrence occurrences, all-day, cross-day and zero-duration coexist',()=>{
  const s=validateSnapshot(sample());assert.equal(s.instances.length,5);assert.equal(s.instances[2].startDate,'2026-11-04');
});
test('retry identical bytes is idempotent; old or conflicting sequence cannot roll back',()=>{
  const raw=bytes(sample(2));const first=decideSnapshot(undefined,raw,sourceId,100).state;
  const retry=decideSnapshot(first,raw,sourceId,200);assert.equal(retry.duplicate,true);assert.equal(retry.state.receivedAtEpochMs,100);
  assert.throws(()=>decideSnapshot(first,bytes(sample(1)),sourceId),/stale_or_conflicting_sequence/);
  assert.throws(()=>decideSnapshot(first,bytes(sample(2)),sourceId),/stale_or_conflicting_sequence/);
});
test('incomplete/truncated snapshots and count mismatches never replace cache',()=>{
  for(const patch of [{complete:false},{truncated:true},{rowCount:0}])assert.throws(()=>validateSnapshot({...sample(),...patch}));
});
test('complete zero-row snapshot clears current window; an error is not a zero-row snapshot',()=>{
  const first=decideSnapshot(undefined,bytes(sample()),sourceId).state;
  const empty={...sample(2),instances:[],rowCount:0};
  assert.equal(decideSnapshot(first,bytes(empty),sourceId).state.snapshot.instances.length,0);
  assert.throws(()=>decideSnapshot(first,bytes({error:'permission_denied'}),sourceId));assert.equal(first.snapshot.rowCount,5);
});
test('reject wrong paired source, unselected calendars, duplicated instances and invalid dates',()=>{
  assert.throws(()=>decideSnapshot(undefined,bytes(sample()),randomUUID()),/wrong_paired_device/);
  const s=sample();s.instances[0].calendarId='20';assert.throws(()=>validateSnapshot(s),/unselected_calendar/);
  const d=sample();d.instances.push(structuredClone(d.instances[0]));d.rowCount++;assert.throws(()=>validateSnapshot(d),/duplicate_instance/);
  const a=sample();a.instances[2].startDate='2026-02-30';assert.throws(()=>validateSnapshot(a),/invalid_date/);
});
test('exclusive end, all-day UTC and window timezone consistency are enforced',()=>{
  const s=sample();s.instances[4]=timed('4','2026-11-07T00:00:00+08:00','2026-11-07T00:00:00+08:00');assert.throws(()=>validateSnapshot(s),/outside_window/);
  const a=sample();a.instances[2].beginEpochMs-=8*3600000;assert.throws(()=>validateSnapshot(a),/all_day_not_utc_dates/);
  const w=sample();w.window.startEpochMs+=3600000;assert.throws(()=>validateSnapshot(w),/window_date_mismatch/);
});
test('TLS transmission, certificate check, auth, atomic persistence and restart recovery',async()=>{
  const dir=path.resolve(process.env.MAGIC_TEST_ARTIFACTS??path.join(root,'test-artifacts'));const cert=fs.readFileSync(path.join(dir,'localhost-cert.pem'));const key=fs.readFileSync(path.join(dir,'localhost-key.pem'));
  const pin=createHash('sha256').update(new X509Certificate(cert).raw).digest('hex');
  const token=randomBytes(32).toString('hex'),cachePath=path.join(dir,'cache-'+randomUUID()+'.json');
  let receiver=await startReceiver({key,cert,token,sourceId,cachePath});
  const send=(value,{auth=token,expectedPin=pin}={})=>new Promise((resolve,reject)=>{
    const body=bytes(value);
    const req=https.request({hostname:'127.0.0.1',port:receiver.port,method:'POST',path:'/v1/calendar-snapshot',ca:cert,servername:'localhost',agent:false,
      checkServerIdentity:(host,peer)=>{const error=checkServerIdentity(host,peer);if(error)return error;if(createHash('sha256').update(peer.raw).digest('hex')!==expectedPin)return Error('certificate_pin_mismatch');},
      headers:{Authorization:'Bearer '+auth,'Content-Type':'application/json','Content-Length':body.length}},res=>{let text='';res.on('data',c=>text+=c);res.on('end',()=>resolve({status:res.statusCode,body:JSON.parse(text)}));});
    req.on('error',reject);req.end(body);
  });
  try {
    await assert.rejects(()=>send(sample(),{expectedPin:'0'.repeat(64)}),/certificate_pin_mismatch/);
    assert.equal((await send(sample(),{auth:'wrong'})).status,401);assert.equal(fs.existsSync(cachePath),false);
    const first=sample();assert.equal((await send(first)).status,200);
    assert.equal((await send(first)).body.duplicate,true);
    assert.equal((await send({...sample(2),complete:false})).status,422);
    assert.equal(JSON.parse(fs.readFileSync(cachePath)).snapshot.rowCount,5);
    const next=sample(2);next.instances=next.instances.slice(1);next.rowCount=4;
    assert.equal((await send(next)).status,200);assert.equal(receiver.state().snapshot.rowCount,4);
    await receiver.close();receiver=await startReceiver({key,cert,token,sourceId,cachePath});
    assert.equal((await send(first)).status,409);assert.equal(receiver.state().snapshot.rowCount,4);
    const empty={...sample(3),instances:[],rowCount:0};assert.equal((await send(empty)).status,200);
    assert.equal(JSON.parse(fs.readFileSync(cachePath)).snapshot.rowCount,0);
  } finally {await receiver.close();}
});
