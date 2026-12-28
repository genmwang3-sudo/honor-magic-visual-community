import {test} from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {EventEmitter} from 'node:events';
import {createHash} from 'node:crypto';
import {castWindowEnvironment,closeOwnedCastWindow,verifiedCastWindow} from '../receiver/cast-window-runtime.mjs';
test('only intact locked viewer inputs enable a separate window; no process is started',async()=>{
  const parent=process.env.MAGIC_TEST_ARTIFACTS??path.join(path.dirname(fileURLToPath(import.meta.url)),'../test-artifacts');
  fs.mkdirSync(parent,{recursive:true});
  const root=fs.mkdtempSync(path.join(parent,'optional-viewer-'));
  const receiver=path.join(root,'companions','interconnect','receiver'),viewer=path.join(receiver,'viewer-runtime');
  function put(file,content='inert'){
    fs.mkdirSync(path.dirname(file),{recursive:true});
    fs.writeFileSync(file,content);
  }
  await assert.rejects(verifiedCastWindow(receiver));
  const marker=path.join(root,'interconnect-managed.lock.json');
  const lock=JSON.parse(fs.readFileSync(new URL('../stage-a.lock.json',import.meta.url),'utf8'));
  const files=lock.files.filter(f=>f.path.startsWith('receiver/viewer-runtime/')&&/\.(exe|dll|json)$/i.test(f.path));
  for(const row of files){
    const file=path.join(root,'companions','interconnect',row.path);
    put(file);
    row.sha256=createHash('sha256').update('inert').digest('hex').toUpperCase();
  }
  for(const name of ['cast-window.html','cast-window.css','cast-window.js','cast-feed.js','cast-video.js'])
    put(path.join(receiver,'panel',name));
  await assert.rejects(verifiedCastWindow(receiver));
  put(marker,JSON.stringify(lock));
  const exe=path.join(viewer,'Interconnect.CastWindow.exe');
  assert.equal(await verifiedCastWindow(receiver),exe);
  for(const row of files){
    const file=path.join(root,'companions','interconnect',row.path);
    put(file,'wrong');
    await assert.rejects(verifiedCastWindow(receiver),/cast_window_unavailable/);
    put(file);
  }
  const script=path.join(receiver,'panel','cast-window.js');
  put(script,'');
  await assert.rejects(verifiedCastWindow(receiver),/cast_window_unavailable/);
  put(script);
  const original=files[0].path;
  files[0].path='receiver/viewer-runtime/../../untrusted.exe';
  put(marker,JSON.stringify(lock));
  await assert.rejects(verifiedCastWindow(receiver),/cast_window_unavailable/);
  files[0].path=original;
  put(marker,JSON.stringify(lock));
  assert.equal(await verifiedCastWindow(receiver),exe);
});
test('the .NET 10 cast window retains its bundled runtime and rejects an incompatible private root',()=>{
  const parent=process.env.MAGIC_TEST_ARTIFACTS??path.join(path.dirname(fileURLToPath(import.meta.url)),'../test-artifacts');
  fs.mkdirSync(parent,{recursive:true});const directory=fs.mkdtempSync(path.join(parent,'cast-runtime-'));
  const original={DOTNET_ROOT:process.env.DOTNET_ROOT,DOTNET_ROOT_X64:process.env.DOTNET_ROOT_X64};
  try{
    for(const major of [8,10])for(const framework of ['Microsoft.NETCore.App','Microsoft.WindowsDesktop.App'])
      fs.mkdirSync(path.join(directory,String(major),'shared',framework,major+'.0.13'),{recursive:true});
    process.env.DOTNET_ROOT=path.join(directory,'10');process.env.DOTNET_ROOT_X64=process.env.DOTNET_ROOT;
    let result=castWindowEnvironment();assert.equal(result.DOTNET_ROOT,process.env.DOTNET_ROOT);assert.equal(result.DOTNET_ROOT_X64,process.env.DOTNET_ROOT_X64);
    process.env.DOTNET_ROOT=path.join(directory,'8');process.env.DOTNET_ROOT_X64=process.env.DOTNET_ROOT;
    result=castWindowEnvironment();assert.equal(result.DOTNET_ROOT,undefined);assert.equal(result.DOTNET_ROOT_X64,undefined);
    assert.equal(process.env.DOTNET_ROOT,path.join(directory,'8'),'only the child environment copy changes');
    assert.equal(castWindowEnvironment(path.join(directory,'10')).DOTNET_ROOT,path.join(directory,'10'));
    assert.throws(()=>castWindowEnvironment(path.join(directory,'missing')),/cast_runtime_unavailable/);
  }finally{for(const [key,value]of Object.entries(original))if(value===undefined)delete process.env[key];else process.env[key]=value;}
});
test('receiver closes only the viewer handle it created',async()=>{
  function child(){
    const owned=new EventEmitter();Object.assign(owned,{exitCode:null,signalCode:null,stops:0});
    owned.kill=()=>{owned.stops++;queueMicrotask(()=>{owned.exitCode=0;owned.emit('exit',0);});return true;};return owned;
  }
  const active=child(),unrelated=child();
  await closeOwnedCastWindow(active);await closeOwnedCastWindow(active);
  assert.equal(active.stops,1);assert.equal(unrelated.stops,0);
});
