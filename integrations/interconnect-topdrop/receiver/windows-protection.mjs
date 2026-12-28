import {managedHost} from './managed-host.mjs';

export function windowsCredentialCodec(host=managedHost()){
  if(process.platform!=='win32')throw Error('Windows DPAPI is required');
  return {encode:plain=>host.credential('protect',plain).trim(),decode:cipher=>host.credential('unprotect',cipher)};
}
