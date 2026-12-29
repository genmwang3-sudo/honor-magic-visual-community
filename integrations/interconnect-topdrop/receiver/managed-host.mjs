import path from 'node:path';
import fs from 'node:fs';
import {randomUUID} from 'node:crypto';
import {fileURLToPath} from 'node:url';
import {execFile,execFileSync} from 'node:child_process';
import {promisify} from 'node:util';

const execute=promisify(execFile);
const installedReceiver=path.dirname(fileURLToPath(import.meta.url));
export function managedHost(receiver=installedReceiver){
  // All executable locations are relative to installed product code.
  const component=path.dirname(receiver);
  const runtime=path.resolve(component,'../../dotnet');
  const exe=path.join(runtime,'dotnet.exe');
  const dll=path.join(component,'host','Magic.Interconnect.Host.dll');
  const env={...process.env,DOTNET_ROOT:runtime,DOTNET_ROOT_X64:runtime,DOTNET_MULTILEVEL_LOOKUP:'0'};
  for(const name of Object.keys(env)){
    if(/^(DOTNET_STARTUP_HOOKS|DOTNET_ADDITIONAL_DEPS|DOTNET_SHARED_STORE|DOTNET_ROLL_FORWARD|DOTNET_ROLL_FORWARD_TO_PRERELEASE)$/i.test(name))delete env[name];
  }
  const options={encoding:'utf8',windowsHide:true,timeout:15000,maxBuffer:2*1024*1024,env};
  return {
    // These outputs can contain a clear credential. Child-process errors must not expose buffers.
    credential(operation,input){
      try{return execFileSync(exe,[dll,operation],{...options,input});}
      catch{throw Error('credential_operation_failed');}
    },
    downloads(){return execFileSync(exe,[dll,'downloads'],options).trim();},
    verifyLan(next,usbOnly){return execute(exe,[dll,usbOnly?'verify-usb':'verify-lan',next.host,next.interfaceId,next.interfaceName],{...options,timeout:3500});},
    openDownloads(){return execute(exe,[dll,'open-downloads'],options);},
    renew(directory,host,peer){return execute(exe,[dll,'renew',directory,host,peer],{...options,timeout:12000});},
    runtime,environment:env
  };
}

// The launcher owns stdin until the desktop authenticates this receiver. On a
// crashed or canceled launch, no orphan receiver is allowed to keep listening.
export function provisionalReceiver(directory){
  let ready=false,adopted=false,accepting=false,pending='';
  const journal=new Map();
  const bindingFile=path.join(directory,'pairing-state-v2.json');
  function binding(){
    const stat=fs.lstatSync(bindingFile,{throwIfNoEntry:false});
    if(!stat)return null;
    if(!stat.isFile()||stat.size>32768)throw Error('unexpected_pairing_record');
    return fs.readFileSync(bindingFile);
  }
  const initialBinding=binding();
  let awaitingConfig=true,acceptConfig;
  const configuration=new Promise(resolve=>{acceptConfig=resolve;});
  function replace(file,bytes){
    const temporary=file+'.pending-'+randomUUID();
    try{fs.writeFileSync(temporary,bytes,{flag:'wx',mode:0o600});fs.renameSync(temporary,file);}
    finally{fs.rmSync(temporary,{force:true});}
  }
  function publish(name,value){
    const file=path.join(directory,name),bytes=Buffer.from(value);
    if(!adopted&&!journal.has(file)){
      const stat=fs.lstatSync(file,{throwIfNoEntry:false});
      if(stat&&(!stat.isFile()||stat.size>262144))throw Error('unexpected_receiver_record');
      journal.set(file,{before:stat?fs.readFileSync(file):null});
    }
    replace(file,bytes);
    if(!adopted)journal.get(file).written=bytes;
  }
  process.once('exit',()=>{
    for(const [file,entry] of journal){
      try{
        if(file===path.join(directory,'config.json')){
          const current=binding();
          if(current&&(!initialBinding||!current.equals(initialBinding)))continue;
        }
        const stat=fs.lstatSync(file,{throwIfNoEntry:false});
        if(!entry.written||!stat?.isFile()||stat.size!==entry.written.length||!fs.readFileSync(file).equals(entry.written))continue;
        if(entry.before===null)fs.unlinkSync(file);else replace(file,entry.before);
      }catch{ /* Preserve a concurrently changed or unavailable record. */ }
    }
  });
  const abort=()=>{if(!adopted)process.exit(1);};
  const eof=()=>{if(!accepting)abort();};
  const timer=setTimeout(abort,33000);timer.unref();
  process.stdin.setEncoding('ascii');
  process.stdin.on('end',eof);process.stdin.on('error',eof);
  const read=part=>{
    pending+=part;
    if(awaitingConfig){
      const end=pending.indexOf('\n');
      if((end<0?pending.length:end)>65536)return abort();
      if(end<0)return;
      const line=pending.slice(0,end),bytes=Buffer.from(line,'base64');
      if(!bytes.length||bytes.toString('base64')!==line)return abort();
      awaitingConfig=false;acceptConfig(bytes);pending=pending.slice(end+1);
      if(!pending.length)return;
    }
    if(!['adopt\n','adopt\r\n'].some(line=>line.startsWith(pending)))return abort();
    if(!pending.endsWith('\n'))return;
    if(!ready)return abort();
    accepting=true;process.stdin.off('data',read);process.stdin.pause();
    process.stdout.write('adopted\n',error=>{
      if(error)return abort();
      adopted=true;journal.clear();clearTimeout(timer);
    });
  };
  process.stdin.on('data',read);
  return {configuration,publish,ready(){ready=true;process.stdout.write('ready\n');}};
}
