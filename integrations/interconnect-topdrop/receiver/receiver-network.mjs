import {privateAddress,PHONE_PORTS} from './peer-identity.mjs';
function failure(message,status=422) {
  return Object.assign(Error(message),{status,code:message});
}
export function networkRequest(config,body,interfaces,peerId) {
  if(typeof body?.interfaceId!=='string'||!body.interfaceId.trim()||body.interfaceId.length>128||
    typeof body.interfaceName!=='string'||body.interfaceName.length>256||
    /[\p{Cc}]/u.test(body.interfaceId+body.interfaceName))throw failure('invalid_interface');
  // /network/update is local and token-authenticated. Cross-adapter changes
  // also require a matching pinned receiver and a fresh Windows adapter check.
  const follow=body.followLan===true;
  if(body.usbOnly!==undefined&&typeof body.usbOnly!=='boolean')throw failure('invalid_usb_mode');
  if(body.usbOnly&&!follow&&body.host!==null)throw failure('usb_requires_verified_receiver',403);
  if(follow&&(!config.interfaceId||!(/^[a-f0-9]{64}$/).test(peerId)||body.peerId!==peerId))
    throw failure('receiver_identity_changed',403);
  if(config.interfaceId&&config.interfaceId!==body.interfaceId&&!follow)throw failure('interface_not_authorized',403);
  if(body.host===null)return {interfaceId:body.interfaceId,interfaceName:body.interfaceName,host:null};
  if(!privateAddress(body.host)||/vpn|virtual|tailscale|wireguard|wintun|vgate|loopback|zerotier|vmware|hyper-v|vethernet|tap windows|tap-/i.test(body.interfaceName))
    throw failure('invalid_listener_address');
  const owners=Object.entries(interfaces).filter(([,addresses])=>addresses?.some(a=>
    !a.internal&&(a.family==='IPv4'||a.family===4)&&a.address===body.host));
  if(owners.length!==1||owners[0][0]!==body.interfaceName)throw failure('interface_address_unavailable');
  if(!config.interfaceId&&config.host!==body.host)throw failure('authorize_current_interface_first',403);
  return {host:body.host,interfaceId:body.interfaceId,interfaceName:body.interfaceName};
}

// Serialized by the CLI with renewal and shutdown. No change to pairing,
// transport permissions or receiver identity is made by a network update.
export async function updateListeners({config,body,interfaces,server,verify,commit}) {
  const next=networkRequest(config,body,interfaces(),server.peerId);
  if(next.host===null){
    await server.pauseNetwork();
    commit(null);
    return {paused:true};
  }
  const changed=server.host!==next.host||config.interfaceId!==next.interfaceId||config.interfaceName!==next.interfaceName;
  if(changed||!server.listening){
    // Retire old sockets before waiting for validation or a replacement port.
    await server.pauseNetwork();
    try{
      if(body.followLan===true){
        try{await verify(next,body.usbOnly===true);}catch{throw failure('interface_address_unavailable');}
        networkRequest(config,body,interfaces(),server.peerId);
      }
      let result;
      for(const port of compatiblePorts(server.port)){
        try{result=await server.rebind(next.host,port);break;}
        catch(error){if(!['EADDRINUSE','EACCES'].includes(error.code))throw error;}
      }
      if(!result)throw failure('interconnect_port_busy',409);
      // The NIC may disappear or lose address ownership while listen() is pending.
      networkRequest(config,body,interfaces(),server.peerId);
      const updated={...config,...next,port:result.port,downloadPort:server.downloadPort};
      commit(updated);
      Object.assign(config,updated);
      server.networkCommitted();
    }catch(error){
      await server.pauseNetwork();
      commit(null);
      throw error;
    }
  }
  return {paused:false,host:server.host,port:server.port,peerId:server.peerId,interfaceId:config.interfaceId};
}
export function compatiblePorts(preferred) {return [...new Set([preferred,...PHONE_PORTS])].filter(p=>PHONE_PORTS.includes(p));}
export async function stopListener(server){
  if(!server)return;server.closeAllConnections();await new Promise(resolve=>server.close(resolve));
}
function listen(server,port,host){
  return new Promise((resolve,reject)=>{
    const fail=e=>{server.off('listening',ready);reject(e);};
    const ready=()=>{server.off('error',fail);resolve();};
    server.once('error',fail);server.once('listening',ready);
    try{server.listen(port,host);}catch(e){server.off('listening',ready);server.off('error',fail);reject(e);}
  });
}
// Read back both sockets before advertising an address. Port 0 requests an
// ephemeral port (test transport or a collision on the download socket).
export function boundEndpoint(secure,download,host,port,downloadPort){
  const tls=secure.listening&&secure.address(),http=download?.listening&&download.address();
  const matches=(value,expected)=>value&&value.address===host&&value.port>0&&(expected===0||value.port===expected);
  if(!matches(tls,port)||download&&!matches(http,downloadPort))return null;
  return {host:tls.address,port:tls.port,downloadPort:http?.port??downloadPort};
}
// Called by the real receiver rebind path. Commit metadata only after both
// listeners are live; failure leaves neither a stray listener nor a new identity.
export async function moveListeners({secure,download,host,port,downloadPort,context,previousContext}){
  await stopListener(secure);await stopListener(download);secure.setSecureContext(context);
  try{
    await listen(secure,port,host);
    if(download){
      try{await listen(download,downloadPort,host);}
      catch(e){if(!['EADDRINUSE','EACCES'].includes(e.code))throw e;downloadPort=0;await listen(download,downloadPort,host);}
    }
    const bound=boundEndpoint(secure,download,host,port,downloadPort);
    if(!bound)throw failure('listener_address_mismatch');
    return bound;
  }catch(error){
    await stopListener(secure);await stopListener(download);secure.setSecureContext(previousContext);throw error;
  }
}
