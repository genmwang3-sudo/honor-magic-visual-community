import fs from 'node:fs';
import path from 'node:path';
import {createHash,randomUUID} from 'node:crypto';
import {requireStorage} from './transfer-limits.mjs';

function record(file,value){
  const pending=file+'.pending-'+randomUUID(),fd=fs.openSync(pending,'wx');
  try{fs.writeFileSync(fd,JSON.stringify(value));fs.fsyncSync(fd);}finally{fs.closeSync(fd);}
  fs.renameSync(pending,file);
}
async function matches(file,meta){
  try{
    const stat=await fs.promises.lstat(file);
    if(!stat.isFile()||stat.isSymbolicLink()||stat.size!==meta.size)return false;
    const hash=createHash('sha256');
    for await(const bytes of fs.createReadStream(file))hash.update(bytes);
    return hash.digest('hex')===meta.sha256;
  }catch(e){if(e.code==='ENOENT')return false;throw e;}
}
export class DownloadDestination {
  constructor(directory){
    if(!path.isAbsolute(directory))throw Error('Downloads must be resolved by the OS');
    this.directory=directory;
  }
  async save(meta,source,receipt,authorized){
    fs.mkdirSync(this.directory,{recursive:true});
    const prior=fs.existsSync(receipt)?JSON.parse(fs.readFileSync(receipt,'utf8')):null;
    const validName=name=>typeof name==='string'&&name===path.basename(name)&&!/[\\/:*?"<>|\x00-\x1f]/.test(name)&&!name.startsWith('.');
    if(prior && validName(prior.name)){
      if(prior.state==='saved')return prior.name; // User may move/edit their completed copy later.
      if(prior.state==='copying' && await matches(path.join(this.directory,prior.name),meta)){
        if(!authorized())throw Error('authorization_revoked');
        record(receipt,{state:'saved',name:prior.name});return prior.name;
      }
    }
    const ext=path.extname(meta.name),base=meta.name.slice(0,meta.name.length-ext.length);
    for(let number=0;number<10000;number++){
      if(!authorized())throw Error('authorization_revoked');
      const name=number?base+' ('+number+')'+ext:meta.name;
      const target=path.join(this.directory,name);
      // An existing file, directory or symlink is never replaced.
      try{await fs.promises.lstat(target);continue;}catch(e){if(e.code!=='ENOENT')throw e;}
      requireStorage(this.directory,meta.size);
      record(receipt,{state:'copying',name});
      try{await fs.promises.copyFile(source,target,fs.constants.COPYFILE_EXCL);}
      catch(e){if(e.code==='EEXIST')continue;throw e;}
      const fd=fs.openSync(target,'r+');
      try{fs.fsyncSync(fd);}finally{fs.closeSync(fd);}
      if(!authorized())throw Error('authorization_revoked');
      record(receipt,{state:'saved',name});return name;
    }
    throw Error('Too many matching download names');
  }
}
