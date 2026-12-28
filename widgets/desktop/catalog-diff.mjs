import {createHash} from 'node:crypto';

const FORMAT='Magic.CardCatalog.Discovery/1';
const ALGORITHM='type-size-set-diff-v1';
const TYPE=/^[a-z0-9._/-]{1,96}$/;
const HASH=/^[0-9a-fA-F]{64}$/;
const COMMIT=/^[0-9a-fA-F]{40}$/;
const IDENTITY_KEYS=['releaseVersion','sourceCommit','sourceSHA256','payloadManifestSHA256','sourcePath'];
const own=(value,key)=>Object.prototype.hasOwnProperty.call(value,key);
const object=value=>value!==null&&typeof value==='object'&&!Array.isArray(value)&&
    (Object.getPrototypeOf(value)===Object.prototype||Object.getPrototypeOf(value)===null);

// A build-owned JSON declaration, never executable code or user state.
function cloneJson(value,seen=new WeakSet(),depth=0) {
    if(depth>32)throw new TypeError('Catalog JSON nesting exceeds 32 levels.');
    if(value===null||typeof value==='string'||typeof value==='boolean')return value;
    if(typeof value==='number') {
        if(!Number.isFinite(value))throw new TypeError('Catalog numbers must be finite.');
        return value;
    }
    if(!Array.isArray(value)&&!object(value))throw new TypeError('Catalog must contain plain JSON values only.');
    if(seen.has(value))throw new TypeError('Catalog JSON cannot contain cycles.');
    seen.add(value);
    const result=Array.isArray(value)
        ? value.map(item=>cloneJson(item,seen,depth+1))
        : Object.fromEntries(Object.keys(value).map(key=>[key,cloneJson(value[key],seen,depth+1)]));
    seen.delete(value);
    return result;
}
function withoutDiscovery(value) {
    const result=cloneJson(value);
    delete result.discovery;
    if(Array.isArray(result.types))for(const type of result.types)if(object(type))delete type.newSizes;
    return result;
}
function canonical(value) {
    if(Array.isArray(value))return value.map(canonical);
    if(object(value))return Object.fromEntries(Object.keys(value).sort().map(key=>[key,canonical(value[key])]));
    return value;
}
function digest(value) {
    return createHash('sha256').update(JSON.stringify(canonical(value)),'utf8').digest('hex').toUpperCase();
}
function validate(value,label) {
    if(!object(value)||value.apiVersion!==1||!Array.isArray(value.types)||value.types.length>128)
        throw new TypeError(label+' must be an apiVersion 1 catalog with at most 128 types.');
    const types=new Map();
    for(const definition of value.types) {
        if(!object(definition)||typeof definition.type!=='string'||!TYPE.test(definition.type))
            throw new TypeError(label+' has an invalid type identity.');
        if(types.has(definition.type))throw new TypeError(label+' has a duplicate type: '+definition.type);
        if(!Array.isArray(definition.sizes)||definition.sizes.length<1||definition.sizes.length>16)
            throw new TypeError(label+' has an invalid size list: '+definition.type);
        const sizes=new Set();
        for(const size of definition.sizes) {
            if(!object(size)||!Number.isInteger(size.columns)||!Number.isInteger(size.rows)||
                size.columns<1||size.columns>8||size.rows<1||size.rows>8)
                throw new TypeError(label+' has an invalid size: '+definition.type);
            const key=size.columns+'x'+size.rows;
            if(sizes.has(key))throw new TypeError(label+' has a duplicate size: '+definition.type+'/'+key);
            sizes.add(key);
        }
        types.set(definition.type,sizes);
    }
    return types;
}
function identity(value,label) {
    if(value===undefined)return {};
    if(!object(value)||Object.keys(value).some(key=>!IDENTITY_KEYS.includes(key)))
        throw new TypeError(label+' provenance has an unsupported field.');
    const result={};
    for(const key of IDENTITY_KEYS) {
        if(!own(value,key))continue;
        const text=value[key];
        if(typeof text!=='string'||text.length<1||text.length>1024||/[\u0000-\u001f]/.test(text))
            throw new TypeError(label+' provenance has an invalid '+key+'.');
        if(key==='sourceCommit'&&!COMMIT.test(text))throw new TypeError(label+' sourceCommit must be a full Git identity.');
        if((key==='sourceSHA256'||key==='payloadManifestSHA256')&&!HASH.test(text))
            throw new TypeError(label+' '+key+' must be a SHA256 digest.');
        if(key==='sourcePath'&&(/^(?:[a-zA-Z]:|[\\/]|[a-zA-Z][a-zA-Z\d+.-]*:)/.test(text)||
            text.split(/[\\/]/).some(part=>part==='..'||part==='.'||part==='')))
            throw new TypeError(label+' sourcePath must be an ordinary relative artifact path.');
        if(key==='releaseVersion'&&text.length>128)throw new TypeError(label+' releaseVersion is too long.');
        result[key]=key==='sourceCommit'?text.toLowerCase():key.endsWith('SHA256')?text.toUpperCase():text;
    }
    return result;
}

/**
 * Return a fresh catalog preserving all declarations and ordering, with exactly
 * one newSizes list per current type. Missing baselines are errors, not "all new".
 *
 * catalogSHA256 is a canonical semantic digest excluding prior discovery and
 * newSizes metadata. sourceSHA256 / payloadManifestSHA256, when supplied, are
 * provenance supplied and verified by the caller; this pure function reads no
 * release folders, clocks, network, layouts, installed app or source files.
 *
 * options: {current?, baseline?}; either identity may contain releaseVersion,
 * sourceCommit, sourceSHA256, payloadManifestSHA256 and relative sourcePath.
 */
export function generateCatalog(currentCatalog,previousCatalog,options={}) {
    if(previousCatalog===undefined||previousCatalog===null)
        throw new TypeError('A verified previous-release catalog is required.');
    if(!object(currentCatalog)||!object(previousCatalog))
        throw new TypeError('Current and previous catalogs must be JSON objects.');
    if(!object(options)||Object.keys(options).some(key=>key!=='current'&&key!=='baseline'))
        throw new TypeError('Catalog generation options must contain only current/baseline provenance.');
    const current=withoutDiscovery(currentCatalog),previous=withoutDiscovery(previousCatalog);
    validate(current,'Current catalog');
    const prior=validate(previous,'Previous catalog');
    const result={
        ...current,
        types:current.types.map(definition=>{
            const known=prior.get(definition.type);
            const newSizes=definition.sizes
                .filter(size=>!known||!known.has(size.columns+'x'+size.rows))
                .map(size=>({columns:size.columns,rows:size.rows}));
            return {...definition,newSizes};
        }),
        discovery:{
            format:FORMAT,
            algorithm:ALGORITHM,
            current:{catalogSHA256:digest(current),...identity(options.current,'Current')},
            baseline:{catalogSHA256:digest(previous),...identity(options.baseline,'Previous')}
        }
    };
    if(Buffer.byteLength(JSON.stringify(result),'utf8')>65536)
        throw new TypeError('Generated catalog exceeds the existing 64 KiB runtime limit.');
    return result;
}
