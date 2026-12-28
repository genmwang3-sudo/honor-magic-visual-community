import fs from 'node:fs';
import path from 'node:path';
import {once} from 'node:events';
import {createHash} from 'node:crypto';

// Verify only when the user asks for a separate viewer. The installed lock
// supplies digests, never paths to execute. Inline casting does not need it.
export async function verifiedCastWindow(receiver) {
  const viewer=path.join(receiver,'viewer-runtime');
  const files=['Interconnect.CastWindow.exe','Interconnect.CastWindow.dll',
    'Interconnect.CastWindow.deps.json','Interconnect.CastWindow.runtimeconfig.json',
    'Microsoft.Web.WebView2.Core.dll','Microsoft.Web.WebView2.WinForms.dll',
    'WebView2Loader.dll','runtimes/win-x64/native/WebView2Loader.dll'];
  const marker=path.resolve(receiver,'../../../interconnect-managed.lock.json');
  const regular=(file,limit)=>{
    const info=fs.lstatSync(file);
    if(!info.isFile()||!info.size||info.size>limit)throw Error('cast_window_unavailable');
  };
  for(const dir of [receiver,viewer,path.join(receiver,'panel'),...['runtimes','runtimes/win-x64','runtimes/win-x64/native'].map(p=>path.join(viewer,p))])
    if(!fs.lstatSync(dir).isDirectory())throw Error('cast_window_unavailable');
  for(const name of ['cast-window.html','cast-window.css','cast-window.js','cast-feed.js','cast-video.js'])
    regular(path.join(receiver,'panel',name),2*1024*1024);
  regular(marker,65536);
  const lock=JSON.parse(fs.readFileSync(marker,'utf8').replace(/^\uFEFF/,''));
  if(lock.format!=='Magic.Interconnect.Managed/1'||!Array.isArray(lock.files))throw Error('cast_window_unavailable');
  for(const name of files){
    const expected=lock.files.filter(row=>row.path==='receiver/viewer-runtime/'+name);
    if(expected.length!==1)throw Error('cast_window_unavailable');
    const file=path.join(viewer,name);
    regular(file,16*1024*1024);
    const hash=createHash('sha256');
    for await(const chunk of fs.createReadStream(file))hash.update(chunk);
    if(hash.digest('hex').toUpperCase()!==expected[0].sha256?.toUpperCase())throw Error('cast_window_unavailable');
  }
  return path.join(viewer,files[0]);
}

function hasDesktop10(root) {
  try {
    return ['Microsoft.NETCore.App','Microsoft.WindowsDesktop.App'].every(framework =>
      fs.readdirSync(path.join(root, 'shared', framework)).some(version => /^10\.0\.\d+$/.test(version)));
  } catch { return false; }
}

export function castWindowEnvironment(runtime,source=process.env) {
  const env = { ...source };
  if(runtime){
    if(!hasDesktop10(runtime))throw Error('cast_runtime_unavailable');
    return {...env,DOTNET_ROOT:runtime,DOTNET_ROOT_X64:runtime,DOTNET_MULTILEVEL_LOOKUP:'0'};
  }
  // Compatibility for the standalone diagnostic caller.
  for (const name of Object.keys(env)) {
    if (/^DOTNET_ROOT(?:_X64)?$/i.test(name) && !hasDesktop10(env[name])) delete env[name];
  }
  return env;
}

export async function closeOwnedCastWindow(child){
  if(!child||child.exitCode!==null||child.signalCode!==null)return;
  const exited=once(child,'exit',{signal:AbortSignal.timeout(2000)}).catch(()=>{});
  // Use the ChildProcess handle captured at spawn, never an image name or a recorded PID.
  if(child.kill())await exited;
}
