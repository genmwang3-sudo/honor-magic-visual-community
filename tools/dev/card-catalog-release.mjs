import {createHash} from 'node:crypto';
import {lstat,open,realpath} from 'node:fs/promises';
import {dirname,isAbsolute,relative,resolve,sep} from 'node:path';
import {fileURLToPath} from 'node:url';
import {generateCatalog} from '../../widgets/desktop/catalog-diff.mjs';

const FORMAT='Magic.CardCatalog.ReleaseSnapshot/1';
const CATALOG_PATH='desktop-widget/card-catalog.json';
const CATALOG_LIMIT=65536,MANIFEST_LIMIT=8*1024*1024,SNAPSHOT_LIMIT=256*1024;
const HEX64=/^[a-fA-F0-9]{64}$/,HEX40=/^[a-fA-F0-9]{40}$/;
const own=(value,key)=>Object.prototype.hasOwnProperty.call(value,key);
const object=value=>value!==null&&typeof value==='object'&&!Array.isArray(value);
const hash=bytes=>createHash('sha256').update(bytes).digest('hex').toUpperCase();
const fail=message=>{throw new TypeError(message);};

function bytesOf(value) {
    if(typeof value==='string')return Buffer.from(value,'utf8');
    if(value instanceof Uint8Array)return Buffer.from(value);
    return fail('Expected snapshot bytes or a UTF-8 JSON string.');
}
function text(bytes,label) {
    try{return new TextDecoder('utf-8',{fatal:true}).decode(bytes);}
    catch{return fail(label+' is not valid UTF-8.');}
}
// JSON.parse silently accepts duplicate object keys. Detect them first, while
// leaving number/string parsing and value construction to the platform parser.
function json(bytes,label,limit) {
    if(bytes.length<1||bytes.length>limit)fail(label+' exceeds its byte limit.');
    const source=text(bytes,label);let at=0;
    const whitespace=()=>{while(at<source.length&&/\s/.test(source[at]))at++;};
    function string() {
        const start=at++;
        while(at<source.length) {
            const c=source[at++];
            if(c==='\\'){at++;continue;}
            if(c==='"')return JSON.parse(source.slice(start,at));
        }
        return fail(label+' has an unterminated JSON string.');
    }
    function value(depth) {
        if(depth>32)fail(label+' nesting exceeds 32 levels.');
        whitespace();const c=source[at];
        if(c==='"'){string();return;}
        if(c==='{') {
            at++;whitespace();const names=new Set();
            if(source[at]==='}'){at++;return;}
            while(at<source.length) {
                whitespace();if(source[at]!=='"')fail(label+' has invalid object syntax.');
                const name=string();if(names.has(name))fail(label+' has a duplicate JSON key: '+name);names.add(name);
                whitespace();if(source[at++]!==':')fail(label+' has invalid object syntax.');
                value(depth+1);whitespace();const next=source[at++];
                if(next==='}')return;if(next!==',')fail(label+' has invalid object syntax.');
            }
            return fail(label+' has an unterminated object.');
        }
        if(c==='[') {
            at++;whitespace();if(source[at]===']'){at++;return;}
            while(at<source.length) {value(depth+1);whitespace();const next=source[at++];if(next===']')return;if(next!==',')fail(label+' has invalid array syntax.');}
            return fail(label+' has an unterminated array.');
        }
        const token=source.slice(at).match(/^(?:true|false|null|-?(?:0|[1-9]\d*)(?:\.\d+)?(?:[eE][+-]?\d+)?)/);
        if(!token)fail(label+' has invalid JSON syntax.');at+=token[0].length;
    }
    try {value(0);whitespace();if(at!==source.length)fail(label+' has trailing JSON data.');return JSON.parse(source);}
    catch(error){if(error instanceof TypeError)throw error;return fail(label+' has invalid JSON.');}
}
function version(value,label) {
    if(typeof value!=='string'||!/^(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)$/.test(value)||
        value.split('.').some(part=>Number(part)>65535))fail(label+' must be a canonical Windows four-part version.');
    return value;
}
function commit(value,label) {
    if(typeof value!=='string'||!HEX40.test(value))fail(label+' must be a full 40-digit source commit.');
    return value.toLowerCase();
}
function sha(value,label) {
    if(typeof value!=='string'||!HEX64.test(value))fail(label+' must be a SHA256 digest.');
    return value.toUpperCase();
}
function relativePath(value,label) {
    if(typeof value!=='string'||value.length<1||value.length>1024||isAbsolute(value)||/^[a-zA-Z]:/.test(value)||
        value.split('/').some(part=>part===''||part==='.'||part==='..'||/[<>:"|?*\\\u0000-\u001f]/.test(part)||/[. ]$/.test(part)||
            /^(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\.|$)/i.test(part)))
        fail(label+' must be an ordinary relative Windows payload path.');
    return value;
}
async function ordinary(path,{directory=false}={}) {
    const absolute=resolve(path);
    let cursor=absolute;
    while(true) {
        const info=await lstat(cursor);
        if(info.isSymbolicLink())fail('Source/output paths must not contain directory links.');
        if(cursor===absolute&&(directory?!info.isDirectory():!info.isFile()))fail('Expected an ordinary '+(directory?'directory.':'file.'));
        const parent=dirname(cursor);if(parent===cursor)break;cursor=parent;
    }
    return absolute;
}
async function readBounded(path,limit) {
    const absolute=await ordinary(path);const file=await open(absolute,'r');
    try {
        const info=await file.stat();if(!info.isFile()||info.size<1||info.size>limit)fail('Source file exceeds its byte limit.');
        const result=await file.readFile();if(result.length!==info.size||result.length>limit)fail('Source file changed while being read.');
        return result;
    }finally{await file.close();}
}
function validateCatalog(catalog) {
    if(!object(catalog)||!Array.isArray(catalog.types))fail('Catalog must be an object with types.');
    // Reuse the one type/size validator. Discard unrelated declarations only in
    // this temporary validation projection, never in the snapshot itself.
    const projection={apiVersion:catalog.apiVersion,types:catalog.types.map(type=>object(type)?{type:type.type,sizes:type.sizes}:type)};
    generateCatalog(projection,projection);
}
function payloadIdentity(manifest) {
    if(!object(manifest)||manifest.protocol!=='Magic.Install/1'||manifest.payloadFormat!=='directory'||
        (own(manifest,'installKind')&&manifest.installKind!=='win32')||!Array.isArray(manifest.payloadFiles)||
        manifest.payloadFiles.length<1||manifest.payloadFiles.length>100000)fail('Expected a Magic.Install/1 directory payload manifest.');
    const sourceCommit=commit(manifest.sourceCommit,'Payload sourceCommit'),payloadVersion=version(manifest.version,'Payload version');
    const seen=new Set();let catalogEntry;
    for(const entry of manifest.payloadFiles) {
        if(!object(entry))fail('Payload entries must be objects.');
        const path=relativePath(entry.path,'Payload entry path'),key=path.toLowerCase();
        if(seen.has(key))fail('Duplicate payload path: '+path);seen.add(key);
        if(!Number.isSafeInteger(entry.bytes)||entry.bytes<0)fail('Payload entry bytes must be a nonnegative safe integer.');
        sha(entry.sha256,'Payload entry sha256');
        if(path===CATALOG_PATH)catalogEntry=entry;
    }
    if(!catalogEntry)fail('The payload must declare exactly one '+CATALOG_PATH+'.');
    if(catalogEntry.bytes<1||catalogEntry.bytes>CATALOG_LIMIT)fail('Declared catalog exceeds the existing 64 KiB limit.');
    return {sourceCommit,version:payloadVersion,catalogEntry};
}
function applicationVersion(value,windowsVersion) {
    if(typeof value!=='string'||value.length>128)fail('Release applicationVersion is invalid.');
    const match=value.match(/^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)(?:-r([1-9]\d*))?$/);
    if(!match||[match[1],match[2],match[3],match[4]??'0'].join('.')!==windowsVersion)
        fail('Release applicationVersion does not match its Windows file version.');
    return value;
}
function releaseIdentity(release,payload,manifestHash) {
    if(!object(release)||release.format!=='Magic.LocalCandidate.Delivery/2')fail('Expected a Magic.LocalCandidate.Delivery/2 release manifest.');
    const windowsFileVersion=version(release.windowsFileVersion,'Release windowsFileVersion');
    if(windowsFileVersion!==payload.version)fail('Release and payload Windows versions differ.');
    const sourceCommit=commit(release.sourceCommit,'Release sourceCommit');
    const applicationPayloadSourceCommit=own(release,'applicationPayloadSourceCommit')
        ?commit(release.applicationPayloadSourceCommit,'Release applicationPayloadSourceCommit'):sourceCommit;
    if(applicationPayloadSourceCommit!==payload.sourceCommit)fail('Release and payload application source identities differ.');
    if(sha(release.payloadManifestSHA256,'Release payloadManifestSHA256')!==manifestHash)fail('Release payload manifest digest differs.');
    const result={format:release.format,applicationVersion:applicationVersion(release.applicationVersion,windowsFileVersion),
        windowsFileVersion,sourceCommit,applicationPayloadSourceCommit,payloadManifestSHA256:manifestHash};
    if(own(release,'releaseName')) {
        if(typeof release.releaseName!=='string'||release.releaseName.length<1||release.releaseName.length>128||/[\u0000-\u001f]/.test(release.releaseName))
            fail('Release name is invalid.');
        result.releaseName=release.releaseName;
    }
    return result;
}
async function snapshotFromBytes(manifestBytes,payloadDirectory) {
    const manifest=json(manifestBytes,'Payload manifest',MANIFEST_LIMIT),identity=payloadIdentity(manifest);
    const root=await ordinary(payloadDirectory,{directory:true}),catalogPath=resolve(root,...CATALOG_PATH.split('/'));
    const realRoot=await realpath(root),realFile=await realpath(await ordinary(catalogPath));
    const rel=relative(realRoot,realFile);
    if(rel==='..'||rel.startsWith('..'+sep)||isAbsolute(rel))fail('Catalog escaped the payload directory.');
    const raw=await readBounded(catalogPath,CATALOG_LIMIT);
    if(raw.length!==identity.catalogEntry.bytes||hash(raw)!==identity.catalogEntry.sha256.toUpperCase())fail('Catalog does not match payload bytes/hash.');
    const catalog=json(raw,'Catalog',CATALOG_LIMIT);validateCatalog(catalog);
    return {format:FORMAT,version:identity.version,sourceCommit:identity.sourceCommit,payloadManifestSHA256:hash(manifestBytes),
        catalogPath:CATALOG_PATH,catalogBytes:raw.length,catalogSHA256:hash(raw),catalogBase64:raw.toString('base64'),catalog};
}

/** Read only the explicitly supplied ordinary payload manifest and catalog. */
export async function createSnapshot({payloadManifestPath,payloadDirectory}={}) {
    if(typeof payloadManifestPath!=='string'||typeof payloadDirectory!=='string')fail('Supply the payload manifest and payload directory.');
    return snapshotFromBytes(await readBounded(payloadManifestPath,MANIFEST_LIMIT),payloadDirectory);
}
/** Validate a delivery manifest against the exact raw payload manifest/catalog. */
export async function readReleasedBaseline({releaseManifestPath,payloadManifestPath,payloadDirectory}={}) {
    if(typeof releaseManifestPath!=='string'||typeof payloadManifestPath!=='string'||typeof payloadDirectory!=='string')fail('Supply release manifest, payload manifest and payload directory.');
    const releaseBytes=await readBounded(releaseManifestPath,SNAPSHOT_LIMIT);
    const manifestBytes=await readBounded(payloadManifestPath,MANIFEST_LIMIT);
    const payload=payloadIdentity(json(manifestBytes,'Payload manifest',MANIFEST_LIMIT));
    const identity=releaseIdentity(json(releaseBytes,'Release manifest',SNAPSHOT_LIMIT),payload,hash(manifestBytes));
    const snapshot=await snapshotFromBytes(manifestBytes,payloadDirectory);
    snapshot.release={...identity,manifestSHA256:hash(releaseBytes)};
    return snapshot;
}
function canonical(value) {
    if(Array.isArray(value))return value.map(canonical);
    return object(value)?Object.fromEntries(Object.keys(value).sort().map(key=>[key,canonical(value[key])])):value;
}
/**
 * Validate internal consistency. Supplying expectedSHA256 additionally pins the
 * complete snapshot to a trusted build/source lock; internal self-described
 * digests alone cannot authenticate an external release that is not supplied.
 */
export function loadSnapshot(input,{expectedSHA256}={}) {
    const bytes=bytesOf(input);
    if(expectedSHA256!==undefined&&hash(bytes)!==sha(expectedSHA256,'Expected snapshot digest'))fail('Snapshot differs from its trusted source lock.');
    const value=json(bytes,'Snapshot',SNAPSHOT_LIMIT);
    if(!object(value)||value.format!==FORMAT||value.catalogPath!==CATALOG_PATH)fail('Unsupported catalog release snapshot.');
    version(value.version,'Snapshot version');commit(value.sourceCommit,'Snapshot sourceCommit');sha(value.payloadManifestSHA256,'Snapshot payload manifest digest');
    if(!Number.isSafeInteger(value.catalogBytes)||value.catalogBytes<1||value.catalogBytes>CATALOG_LIMIT||
        typeof value.catalogBase64!=='string'||value.catalogBase64.length>4*Math.ceil(CATALOG_LIMIT/3)||
        !/^(?:[A-Za-z0-9+/]{4})*(?:[A-Za-z0-9+/]{2}==|[A-Za-z0-9+/]{3}=)?$/.test(value.catalogBase64))
        fail('Snapshot has invalid raw catalog encoding.');
    const raw=Buffer.from(value.catalogBase64,'base64');
    if(raw.toString('base64')!==value.catalogBase64||raw.length!==value.catalogBytes||hash(raw)!==sha(value.catalogSHA256,'Snapshot catalog digest'))
        fail('Snapshot raw catalog bytes/hash differ.');
    const catalog=json(raw,'Snapshot catalog',CATALOG_LIMIT);validateCatalog(catalog);
    if(JSON.stringify(canonical(catalog))!==JSON.stringify(canonical(value.catalog)))fail('Snapshot catalog object differs from its raw bytes.');
    if(own(value,'release')) {
        const identity=releaseIdentity(value.release,value,value.payloadManifestSHA256.toUpperCase());
        sha(value.release.manifestSHA256,'Snapshot release manifest digest');
        if(identity.sourceCommit!==value.release.sourceCommit.toLowerCase())fail('Snapshot release source identity differs.');
    }
    return value;
}
async function writeNewSnapshot(output,snapshot) {
    if(typeof output!=='string'||!output)fail('Supply a new snapshot output file.');
    const destination=resolve(output);await ordinary(dirname(destination),{directory:true});
    const data=Buffer.from(JSON.stringify(snapshot,null,2)+'\n','utf8');
    loadSnapshot(data);
    const file=await open(destination,'wx');
    try{await file.writeFile(data);}finally{await file.close();}
    return {output:destination,snapshotSHA256:hash(data)};
}
async function main(args) {
    const [mode,...tokens]=args;
    if(mode!=='export'&&mode!=='import')fail('Use export or import with explicit manifests, payload root and output.');
    const allowed=new Set(['--payload-manifest','--payload-root','--output',...(mode==='import'?['--release-manifest']:[])]);
    const values={};
    for(let n=0;n<tokens.length;n+=2) {
        if(!allowed.has(tokens[n])||own(values,tokens[n])||typeof tokens[n+1]!=='string'||tokens[n+1].startsWith('--'))fail('Invalid or duplicate CLI argument.');
        values[tokens[n]]=tokens[n+1];
    }
    if([...allowed].some(key=>!values[key]))fail('Missing required CLI argument.');
    const options={payloadManifestPath:values['--payload-manifest'],payloadDirectory:values['--payload-root']};
    const snapshot=mode==='import'?await readReleasedBaseline({...options,releaseManifestPath:values['--release-manifest']}):await createSnapshot(options);
    const written=await writeNewSnapshot(values['--output'],snapshot);
    console.log(JSON.stringify({allPass:true,format:FORMAT,version:snapshot.version,sourceCommit:snapshot.sourceCommit,
        catalogSHA256:snapshot.catalogSHA256,payloadManifestSHA256:snapshot.payloadManifestSHA256,...written}));
}
const invoked=process.argv[1]&&((process.platform==='win32'?resolve(process.argv[1]).toLowerCase():resolve(process.argv[1]))===
    (process.platform==='win32'?fileURLToPath(import.meta.url).toLowerCase():fileURLToPath(import.meta.url)));
if(invoked)main(process.argv.slice(2)).catch(error=>{console.error(error.message);process.exitCode=1;});
