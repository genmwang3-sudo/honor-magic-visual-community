import {createHash,randomUUID} from 'node:crypto';
import {lstat,mkdir,open,readFile,rename,unlink} from 'node:fs/promises';
import {resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {readReleasedBaseline} from './card-catalog-release.mjs';
import {ordinaryPath,readCatalogBaseline,seriesOf} from '../../widgets/desktop/build-card-catalog.mjs';
const sha=bytes=>createHash('sha256').update(bytes).digest('hex').toUpperCase();
function compareVersion(a,b){
    const x=a.split('.').map(Number),y=b.split('.').map(Number);
    for(let n=0;n<4;n++)if(x[n]!==y[n])return x[n]-y[n];return 0;
}
export async function updateBaseline({sourceRoot=fileURLToPath(new URL('../../',import.meta.url)),releaseManifestPath,payloadManifestPath,payloadDirectory}={}){
    const snapshot=await readReleasedBaseline({releaseManifestPath,payloadManifestPath,payloadDirectory});
    const root=resolve(sourceRoot),directory=resolve(root,'widgets/desktop');
    await ordinaryPath(directory);
    if(!(await lstat(directory)).isDirectory())throw new Error('Expected an existing source catalog directory.');
    const lockPath=resolve(directory,'catalog-baseline.lock.json');
    let previous,exists=false;
    try{await lstat(lockPath);exists=true;}
    catch(error){if(error.code!=='ENOENT')throw error;}
    if(exists)previous=await readCatalogBaseline(root);
    if(previous){
        const compared=compareVersion(snapshot.version,previous.snapshot.version);
        if(compared<0||compared===0&&snapshot.catalogSHA256!==previous.snapshot.catalogSHA256)
            throw new Error('Refusing a baseline downgrade or changed catalog under the same release version.');
    }
    const bytes=Buffer.from(JSON.stringify(snapshot,null,2)+'\n'),digest=sha(bytes);
    const relative='catalog-baselines/'+snapshot.version+'-'+digest.slice(0,16).toLowerCase()+'.json';
    const destination=resolve(directory,relative);
    await ordinaryPath(destination);await mkdir(resolve(directory,'catalog-baselines'),{recursive:true});
    let file;
    try{file=await open(destination,'wx');await file.writeFile(bytes);}
    catch(error){if(error.code!=='EEXIST'||!(await readFile(destination)).equals(bytes))throw error;}
    finally{if(file)await file.close();}
    // Keep only one immutable reference. Never chain earlier lock files.
    const base=previous&&(seriesOf(snapshot.version)===seriesOf(previous.lock.version)?previous.series.lock:previous.lock);
    const seriesBase=base&&{version:base.version,snapshot:base.snapshot,sha256:base.sha256};
    const next=Buffer.from(JSON.stringify({format:'Magic.CardCatalog.BaselineLock/1',version:snapshot.version,snapshot:relative,sha256:digest,seriesBase},null,2)+'\n');
    try{if((await readFile(lockPath)).equals(next))return {changed:false,snapshot:relative,sha256:digest,version:snapshot.version};}
    catch(error){if(error.code!=='ENOENT')throw error;}
    const temporary=lockPath+'.tmp-'+randomUUID();let pending;
    try{
        pending=await open(temporary,'wx');await pending.writeFile(next);await pending.close();pending=undefined;
        await rename(temporary,lockPath);
    }finally{
        if(pending)await pending.close();
        try{await unlink(temporary);}catch(error){if(error.code!=='ENOENT')throw error;}
    }
    return {changed:true,snapshot:relative,sha256:digest,version:snapshot.version};
}
async function main(args){
    const allowed=new Set(['--source-root','--release-manifest','--payload-manifest','--payload-root']),values={};
    for(let n=0;n<args.length;n+=2){
        if(!allowed.has(args[n])||Object.hasOwn(values,args[n])||!args[n+1]||args[n+1].startsWith('--'))throw new Error('Invalid baseline update argument.');
        values[args[n]]=args[n+1];
    }
    if([...allowed].some(key=>!values[key]))throw new Error('Supply the source root and exact frozen release/payload inputs.');
    return updateBaseline({sourceRoot:values['--source-root'],releaseManifestPath:values['--release-manifest'],payloadManifestPath:values['--payload-manifest'],payloadDirectory:values['--payload-root']});
}
if(process.argv[1]&&resolve(process.argv[1])===fileURLToPath(import.meta.url)){
    main(process.argv.slice(2)).then(result=>process.stdout.write(JSON.stringify(result)+'\n')).catch(error=>{process.stderr.write(error.message+'\n');process.exitCode=1;});
}
