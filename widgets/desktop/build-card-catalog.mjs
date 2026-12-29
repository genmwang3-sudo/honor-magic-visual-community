import {createHash} from 'node:crypto';
import {lstat,mkdir,readFile,writeFile} from 'node:fs/promises';
import {dirname,resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {generateCatalog} from './catalog-diff.mjs';
import {loadSnapshot} from '../../tools/dev/card-catalog-release.mjs';

import {communityVersion} from '../../tools/dev/community-version.mjs';

export const seriesOf=version=>version.split('.').slice(0,2).join('.');
const sourceRoot=fileURLToPath(new URL('../../',import.meta.url));
const sha=bytes=>createHash('sha256').update(bytes).digest('hex').toUpperCase();
export async function ordinaryPath(path){
    for(let at=resolve(path);;at=dirname(at)){
        try{if((await lstat(at)).isSymbolicLink())throw new Error('Catalog paths must not contain directory links.');}
        catch(error){if(error.code!=='ENOENT')throw error;}
        if(dirname(at)===at)break;
    }
}
export async function readCatalogBaseline(root=sourceRoot){
    const directory=resolve(root,'widgets/desktop');
    const lockPath=resolve(directory,'catalog-baseline.lock.json');
    await ordinaryPath(lockPath);
    const bytes=await readFile(lockPath);
    if(bytes.length>4096)throw new Error('Catalog baseline lock is too large.');
    const lock=JSON.parse(new TextDecoder('utf-8',{fatal:true}).decode(bytes));
    if(lock.format!=='Magic.CardCatalog.BaselineLock/1')throw new Error('Invalid catalog baseline lock.');
    const latest=await readFrozen(directory,lock);
    const series=lock.seriesBase?await readFrozen(directory,lock.seriesBase):latest;
    const current=lock.version.split('.').map(Number);
    const origin=series.snapshot.version.split('.').map(Number);
    const changed=current.findIndex((n,i)=>n!==origin[i]);
    if(changed>=0&&origin[changed]>current[changed])
        throw new Error('Discovery base cannot be newer than the current frozen catalog.');
    return {...latest,series};
}
async function readFrozen(directory,lock){
    if(
        !/^catalog-baselines\/[0-9A-Za-z.-]+\.json$/.test(lock.snapshot)||
        !/^[A-Fa-f0-9]{64}$/.test(lock.sha256))throw new Error('Invalid catalog baseline lock.');
    const path=resolve(directory,lock.snapshot);await ordinaryPath(path);
    const snapshotBytes=await readFile(path);
    const snapshot=loadSnapshot(snapshotBytes,{expectedSHA256:lock.sha256});
    if(!snapshot.release||lock.version!==snapshot.version)throw new Error('Baseline must originate in a verified frozen delivery.');
    return {lock,snapshot,snapshotBytes};
}
// This same path is used before packaging and for ordinary development preview.
// The installed app consumes only the resulting small offline JSON, not Node.
export async function buildCardCatalog({root=sourceRoot,output,version}={}){
    version??=await communityVersion(resolve(root,'src/MagicCommunity/MagicCommunity.csproj'));
    const sourcePath=resolve(root,'widgets/desktop/card-catalog.json');await ordinaryPath(sourcePath);
    const raw=await readFile(sourcePath);if(raw.length>65536)throw new Error('Catalog source exceeds 64KiB.');
    const source=JSON.parse(new TextDecoder('utf-8',{fatal:true}).decode(raw));
    // Carry the same verified comparison point through every patch/revision.
    // At a series boundary compare with the last delivery of the old series.
    const latest=await readCatalogBaseline(root);
    const {snapshot}=seriesOf(version)===seriesOf(latest.lock.version)?latest.series:latest;
    const catalog=generateCatalog(source,snapshot.catalog,{
        current:{sourceSHA256:sha(raw),sourcePath:'widgets/desktop/card-catalog.json'},
        baseline:{releaseVersion:snapshot.release.applicationVersion,sourceCommit:snapshot.sourceCommit,
            sourceSHA256:snapshot.catalogSHA256,payloadManifestSHA256:snapshot.payloadManifestSHA256,
            sourcePath:snapshot.catalogPath}
    });
    catalog.discovery.series=seriesOf(version);
    catalog.discovery.previousRelease=latest.snapshot.release.applicationVersion;
    const bytes=Buffer.from(JSON.stringify(catalog,null,2)+'\n');
    if(bytes.length>65536)throw new Error('Generated catalog exceeds the runtime 64KiB limit.');
    if(output!==undefined){
        const destination=resolve(output);await ordinaryPath(destination);
        await mkdir(dirname(destination),{recursive:true});await writeFile(destination,bytes);
    }
    return {catalog,bytes,sha256:sha(bytes),baseline:snapshot.release.applicationVersion};
}
