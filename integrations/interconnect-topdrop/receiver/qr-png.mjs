import qrcode from './vendor/qrcode-2.0.4.mjs';
import {deflateSync} from 'node:zlib';
const table=Array.from({length:256},(_,n)=>{for(let i=0;i<8;i++)n=n&1?0xedb88320^(n>>>1):n>>>1;return n>>>0;});
const crc=bytes=>{let c=0xffffffff;for(const b of bytes)c=table[(c^b)&255]^(c>>>8);return (c^0xffffffff)>>>0;};
function chunk(type,data){const name=Buffer.from(type),body=Buffer.concat([name,data]),out=Buffer.alloc(body.length+8);out.writeUInt32BE(data.length);body.copy(out,4);out.writeUInt32BE(crc(body),body.length+4);return out;}
export function qrPng(text){
  if(typeof text!=='string'||Buffer.byteLength(text)>4096)throw Error('QR payload too large');
  const qr=qrcode(0,'M');qr.addData(text);qr.make();const modules=qr.getModuleCount(),cell=6,quiet=4,width=(modules+quiet*2)*cell;
  const image=Buffer.alloc((width+1)*width,255);
  for(let y=0;y<width;y++){image[y*(width+1)]=0;for(let x=0;x<width;x++){const row=Math.floor(y/cell)-quiet,col=Math.floor(x/cell)-quiet;
    if(row>=0&&col>=0&&row<modules&&col<modules&&qr.isDark(row,col))image[y*(width+1)+1+x]=0;}}
  const header=Buffer.alloc(13);header.writeUInt32BE(width);header.writeUInt32BE(width,4);header[8]=8;header[9]=0;
  return Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),chunk('IHDR',header),chunk('IDAT',deflateSync(image)),chunk('IEND',Buffer.alloc(0))]);
}

// Encode both images from the same confirmed listener snapshot. Expiry or
// revocation must also retire the previous image in the offline start page.
export function publishEndpointCodes(publish,active,pin,pairing){
  const downloadUrl=`http://${active.host}:${active.downloadPort}/`;
  const payload=JSON.stringify(pairing?{kind:'magic-calendar-pair',version:1,
    endpoint:`https://${active.host}:${active.port}`,pin,pairKey:pairing.pairKey,
    expiresAtEpochMs:pairing.expiresAtEpochMs}:{revoked:true});
  const downloadQr=qrPng(downloadUrl),pairQr=pairing?qrPng(payload):null;
  publish('download-url.txt',downloadUrl);
  publish('download-qr.png',downloadQr);
  publish('pairing.json',payload);
  publish('pairing-qr.png',pairQr??'');
  return {downloadUrl,downloadQr,pairQr};
}
