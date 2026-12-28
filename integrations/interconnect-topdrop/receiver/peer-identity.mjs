import {createHash,createHmac,timingSafeEqual,X509Certificate} from 'node:crypto';

export const PEER_SERVICE = '_magic-link._tcp';
export const PHONE_PORTS = Object.freeze([18443,18444,18445,18449,18451,18453]);
const HEX = /^[a-f0-9]{64}$/;
const UUID = /^[a-f0-9]{8}-(?:[a-f0-9]{4}-){3}[a-f0-9]{12}$/;
export function privateAddress(host) {
  if(typeof host!=='string'||!/^\d{1,3}(?:\.\d{1,3}){3}$/.test(host))return false;
  const p=host.split('.').map(Number);
  return p.every((v,i)=>v>=0&&v<=255&&String(v)===host.split('.')[i])&&
    (p[0]===10||p[0]===172&&p[1]>=16&&p[1]<=31||p[0]===192&&p[1]===168);
}
export function peerId(certificate) {
  return createHash('sha256').update(new X509Certificate(certificate).publicKey.export({type:'spki',format:'der'})).digest('hex');
}
export function proofMessage(nonce,id,sourceId,endpoint) {
  if(!HEX.test(nonce)||!HEX.test(id)||!UUID.test(sourceId)||
    !/^https:\/\/(?:\d{1,3}\.){3}\d{1,3}:\d{4,5}$/.test(endpoint))throw Error('invalid_peer_proof');
  const u=new URL(endpoint);
  if(u.origin!==endpoint||!PHONE_PORTS.includes(Number(u.port))||!privateAddress(u.hostname))throw Error('invalid_peer_endpoint');
  return ['MagicInterconnectPeer/1',nonce,id,sourceId,endpoint].join('\n');
}
export function signProof(token,nonce,id,sourceId,endpoint) {
  if(!HEX.test(token))throw Error('invalid_peer_credential');
  return createHmac('sha256',Buffer.from(token,'hex')).update(proofMessage(nonce,id,sourceId,endpoint),'ascii').digest('hex');
}
export function verifyProof(token,request,response,expectedEndpoint) {
  try {
    if(response.version!==1||response.nonce!==request.nonce||response.sourceId!==request.sourceId||response.endpoint!==expectedEndpoint||!HEX.test(response.proof))return false;
    return timingSafeEqual(Buffer.from(response.proof,'hex'),Buffer.from(signProof(token,response.nonce,response.peerId,response.sourceId,response.endpoint),'hex'));
  }catch{return false;}
}

// Discovery never receives a bearer credential. A fresh challenge is bound to
// this process' own TLS key and actual listener, then checked before migration.
export class PeerIdentity {
  constructor({certificate,getPair,getEndpoint,now=Date.now}) {
    this.id=peerId(certificate);Object.assign(this,{getPair,getEndpoint,now});this.rate=new Map();
  }
  challenge(body,remoteAddress) {
    const pair=this.getPair();
    if(!pair||!UUID.test(body?.sourceId)||body.sourceId!==pair.sourceId||!HEX.test(body?.nonce))return null;
    const key=String(remoteAddress),now=this.now();let entry=this.rate.get(key);
    if(!entry||now-entry.at>=60000){entry={at:now,count:0};this.rate.delete(key);this.rate.set(key,entry);}
    if(this.rate.size>64)this.rate.delete(this.rate.keys().next().value);
    if(++entry.count>12)throw Object.assign(Error('peer_rate_limited'),{status:429});
    const endpoint=this.getEndpoint();
    return {version:1,peerId:this.id,sourceId:pair.sourceId,nonce:body.nonce,endpoint,
      proof:signProof(pair.token,body.nonce,this.id,pair.sourceId,endpoint)};
  }
}

export function handlePeerProbe(identity,req,res,enabled=true) {
  if(req.method!=='POST'||req.headers.origin||req.headers.authorization||!enabled){res.writeHead(403);res.end();req.resume();return;}
  const size=Number(req.headers['content-length']);
  if(req.headers['transfer-encoding']||!Number.isInteger(size)||size<2||size>1024){res.writeHead(413);res.end();req.resume();return;}
  let bytes=0;const chunks=[];const deadline=setTimeout(()=>req.destroy(),5000);deadline.unref();
  req.once('close',()=>clearTimeout(deadline));req.on('error',()=>clearTimeout(deadline));
  req.on('data',b=>{bytes+=b.length;if(bytes>size)req.destroy();else chunks.push(b);});
  req.on('end',()=>{clearTimeout(deadline);try{
    const answer=bytes===size?identity.challenge(JSON.parse(Buffer.concat(chunks).toString('utf8')),req.socket.remoteAddress):null;
    res.writeHead(answer?200:401,{'Content-Type':'application/json','Cache-Control':'no-store'});res.end(JSON.stringify(answer??{error:'peer_not_authorized'}));
  }catch(error){res.writeHead(error.status===429?429:400,{'Content-Type':'application/json','Cache-Control':'no-store'});res.end(JSON.stringify({error:error.status===429?'peer_rate_limited':'invalid_peer_request'}));}});
}
