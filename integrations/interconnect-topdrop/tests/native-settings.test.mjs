import {test} from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {EventEmitter} from 'node:events';
import {inflateSync} from 'node:zlib';
import {NativeReceiverSettings} from '../receiver/native-settings.mjs';
import {qrPng} from '../receiver/qr-png.mjs';

const root=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'../test-artifacts');fs.mkdirSync(root,{recursive:true});
function fixture(){
  const directory=fs.mkdtempSync(path.join(root,'settings-'));let expires=Date.now()+60000,paired=true,refreshes=0,stops=0;
  const applied={};const topdrop=new EventEmitter();topdrop.view=()=>({ready:true,online:true});topdrop.changed=()=>topdrop.emit('change');
  const receiver={port:18451,topdrop,panelState:()=>({paired,pairingExpires:expires}),nativeDevice:()=>paired?{id:'test-phone',name:'Synthetic Phone',platform:'Android API 33'}:null,setNativeFeature:(key,value)=>applied[key]=value};
  const config={host:'192.168.1.2',panelPort:18455,deviceName:'Fixture PC'};
  const options={receiver,config,directory,pin:'a'.repeat(64),getQr:()=>qrPng('synthetic pairing JSON'),refreshPairing:()=>{refreshes++;expires+=60000;},revokePairing:()=>{paired=false;},stop:()=>{stops++;}};
  return {settings:new NativeReceiverSettings(options),options,applied,refreshes:()=>refreshes,stops:()=>stops};
}
test('native settings expose real identity and QR without opening any browser',()=>{
  const f=fixture(),s=f.settings.snapshot();assert.equal(s.name,'Fixture PC');assert.equal(s.address,'https://192.168.1.2:18451');assert.equal(s.device.id,'test-phone');assert.equal(s.ready,true);
  assert.deepEqual(Buffer.from(s.qr,'base64').subarray(0,8),Buffer.from([137,80,78,71,13,10,26,10]));assert.equal(s.panel,'http://127.0.0.1:18455/');
  assert.equal('token' in s,false);assert.equal('pairKey' in s,false);assert.equal(f.refreshes(),0);
});
test('rename persists; stale settings and foreign device revocation cannot apply',async()=>{
  const f=fixture(),before=f.settings.snapshot();await f.settings.execute({action:'rename',revision:before.revision,value:'New PC'});
  const restored=new NativeReceiverSettings(f.options);assert.equal(restored.snapshot().name,'New PC');assert.equal(restored.snapshot().id,before.id);
  await assert.rejects(f.settings.execute({action:'rename',revision:before.revision,value:'stale'}),/settings_changed/);
  await assert.rejects(f.settings.execute({action:'unpair',revision:f.settings.snapshot().revision,deviceId:'other-phone'}),/device_changed/);
});
test('file and calendar switches actually invoke receiver gates; refresh and unpair are applied',async()=>{
  const f=fixture();await f.settings.execute({action:'feature',revision:f.settings.snapshot().revision,value:'file-transfer',enabled:false});assert.equal(f.applied.files,false);
  await f.settings.execute({action:'feature',revision:f.settings.snapshot().revision,value:'calendar-sync',enabled:false});assert.equal(f.applied.calendar,false);
  await f.settings.execute({action:'refresh-pairing',revision:f.settings.snapshot().revision});assert.equal(f.refreshes(),1);
  await f.settings.execute({action:'unpair',revision:f.settings.snapshot().revision,deviceId:'test-phone'});assert.equal(f.settings.snapshot().device,null);
});
test('QR encoder produces a bounded grayscale PNG with an intact quiet zone',()=>{
  const png=qrPng(JSON.stringify({kind:'magic-calendar-pair',version:1,endpoint:'https://192.168.1.2:18451',pin:'b'.repeat(64),pairKey:'a'.repeat(64),expiresAtEpochMs:Date.now()+60000}));
  assert.ok(png.length<262144);const width=png.readUInt32BE(16);assert.ok(width<1024&&width>100);const idat=[];
  for(let n=8;n<png.length;){const length=png.readUInt32BE(n),type=png.subarray(n+4,n+8).toString();if(type==='IDAT')idat.push(png.subarray(n+8,n+8+length));n+=length+12;}
  const pixels=inflateSync(Buffer.concat(idat));assert.equal(pixels.length,(width+1)*width);
  for(let x=0;x<width;x++)assert.equal(pixels[x+1],255);
  assert.ok(pixels.includes(0));
});
test('all six feature switches drive gates; phone permission state is never fabricated',async()=>{
  const f=fixture(),commands=[];f.options.receiver.topdrop.requestFeature=(...args)=>commands.push(args);
  for(const [id,key] of Object.entries({'notifications-sync':'notifications','phone-call':'phone','km-share':'input','screen-cast':'cast'})){
    await f.settings.execute({action:'feature',revision:f.settings.snapshot().revision,value:id,enabled:true});
    assert.equal(f.applied[key],true);assert.equal(f.settings.snapshot().features[key],true);
  }
  assert.equal(commands.length,4);assert.match(f.settings.snapshot().featureReasons.cast,/手机确认/);
  f.options.receiver.topdrop.remoteFeatures={castActive:true,controlActive:true,notificationsEnabled:true};
  assert.equal(f.settings.snapshot().featureReasons.cast,null);assert.equal(f.settings.snapshot().featureReasons.input,null);
});
test('connect/disconnect uses the actual paired identity and connection gate',async()=>{
  const f=fixture();let connected=true;
  f.options.receiver.setConnectionEnabled=value=>{connected=value;};
  f.options.receiver.connectionEnabled=()=>connected;
  const device=f.options.receiver.nativeDevice;
  f.options.receiver.nativeDevice=()=>({...device(),connected});
  await f.settings.execute({action:'disconnect',revision:f.settings.snapshot().revision,deviceId:'test-phone'});
  assert.equal(f.settings.snapshot().device.connected,false);assert.match(f.settings.snapshot().device.status,/暂停/);
  await f.settings.execute({action:'connect',revision:f.settings.snapshot().revision,deviceId:'test-phone'});
  assert.equal(f.settings.snapshot().device.connected,true);
});
test('keyboard sharing enables its capture prerequisite and stopping cast also disables input',async()=>{
  const f=fixture(),commands=[];f.options.receiver.topdrop.requestFeature=(...args)=>commands.push(args);
  await f.settings.execute({action:'feature',revision:f.settings.snapshot().revision,value:'km-share',enabled:true});
  assert.equal(f.applied.cast,true);assert.equal(f.settings.snapshot().features.input,true);
  await f.settings.execute({action:'feature',revision:f.settings.snapshot().revision,value:'screen-cast',enabled:false});
  assert.equal(f.applied.input,false);assert.equal(f.settings.snapshot().features.input,false);assert.ok(commands.some(c=>c[0]==='km-share'&&c[1]===false));
});
