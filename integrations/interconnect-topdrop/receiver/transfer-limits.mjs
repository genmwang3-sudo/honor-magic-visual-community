import fs from 'node:fs';
export const MAX_FILE=10*1024**3,MAX_TOTAL=64*1024**3;
export const STREAM_TIMEOUT=2*60*60*1000,FINALIZE_TIMEOUT=30*60*1000,IDLE_TIMEOUT=60000;
const RESERVE=256*1024**2;
export class StorageSpaceError extends Error {
  constructor(){super('insufficient_disk_space');this.code='insufficient_disk_space';}
}
export function requireStorage(cacheDirectory,remaining,downloadDirectory,finalSize=0){
  if(!Number.isSafeInteger(remaining)||remaining<0||!Number.isSafeInteger(finalSize)||finalSize<0)throw Error('Invalid storage estimate');
  const available=directory=>{const s=fs.statfsSync(directory);return s.bavail*s.bsize;};
  const same=downloadDirectory&&fs.statSync(cacheDirectory).dev===fs.statSync(downloadDirectory).dev;
  if(available(cacheDirectory)<remaining+(same?finalSize:0)+RESERVE)throw new StorageSpaceError();
  if(downloadDirectory&&!same&&available(downloadDirectory)<finalSize+RESERVE)throw new StorageSpaceError();
}
