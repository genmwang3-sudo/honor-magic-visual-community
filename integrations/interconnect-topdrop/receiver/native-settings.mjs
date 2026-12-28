import fs from 'node:fs';
import path from 'node:path';
import {randomUUID} from 'node:crypto';
const FEATURES={'file-transfer':'files','calendar-sync':'calendar','notifications-sync':'notifications','phone-call':'phone','km-share':'input','screen-cast':'cast'};

export class NativeReceiverSettings {
  constructor({receiver,config,directory,pin,getPin,getQr,refreshPairing,revokePairing,stop}){
    Object.assign(this,{receiver,config,directory,pin,getPin,getQr,refreshPairing,revokePairing,stop});
    this.file=path.join(directory,'native-settings.json');
    this.saved=fs.existsSync(this.file)?JSON.parse(fs.readFileSync(this.file,'utf8')):{id:randomUUID(),name:config.deviceName??'我的电脑',files:true,calendar:true};
    this.saved={notifications:false,phone:false,input:false,cast:false,...this.saved};
    this.revision=1;this.signature='';if(!fs.existsSync(this.file))this.persist();
    for(const key of Object.values(FEATURES))receiver.setNativeFeature(key,this.saved[key]);
  }
  persist(){const temporary=this.file+'.pending';fs.writeFileSync(temporary,JSON.stringify(this.saved),{mode:0o600});fs.renameSync(temporary,this.file);}
  snapshot(withQr=true){
    const listening=this.receiver.listening!==false;
    const state=this.receiver.nativeState?.()??this.receiver.panelState(),device=this.receiver.nativeDevice(),top=this.receiver.topdrop.view();
    const remote=this.receiver.topdrop.remoteFeatures??{},connected=listening&&(device?.connected??top.online);
    const pin=this.getPin?.()??this.pin;
    const signature=JSON.stringify([device,state.pairingExpires,top.online,top.ready,this.saved,remote,this.config.interfaceId,this.config.interfaceName,this.config.host,this.receiver.port,pin,this.receiver.listening]);
    if(this.signature!==signature){this.signature=signature;this.revision++;}
    let qr=null;if(withQr&&state.pairingExpires>Date.now()&&this.receiver.listening!==false){const bytes=this.getQr();if(bytes)qr=bytes.toString('base64');}
    return {revision:this.revision,running:true,listening,followLan:true,ready:listening&&top.ready,paired:state.paired,
      name:this.saved.name,id:this.saved.id,address:listening?`https://${this.config.host}:${this.receiver.port}`:null,peerId:this.receiver.peerId,
      host:listening?this.config.host:null,port:listening?this.receiver.port:null,interfaceId:this.config.interfaceId??null,interfaceName:this.config.interfaceName??null,
      panel:`http://127.0.0.1:${this.config.panelPort}/`,expires:state.pairingExpires,
      code:'指纹 '+pin.slice(0,12).toUpperCase(),qr,
      device:device?{...device,connected,status:this.receiver.listening===false?'已配对 · 等待局域网恢复':this.receiver.connectionEnabled?.()===false?'连接已暂停':top.ready?'已连接 · 可拖拽传输':top.online&&!this.saved.files?'已连接 · 文件传输已关闭':connected?'已连接 · 等待手机顶部接收':'已配对 · 等待手机上线'}:null,
      features:Object.fromEntries(Object.values(FEATURES).map(k=>[k,this.saved[k]])),
      featureReasons:{notifications:this.saved.notifications&&!remote.notificationsEnabled?'等待手机授权通知访问':null,phone:this.saved.phone&&!remote.notificationsEnabled?'等待手机授权通知访问；当前支持来电和短信提醒':this.saved.phone?'来电和短信提醒，不接管通话音频':null,input:this.saved.input&&!remote.controlActive?'等待手机无障碍和屏幕共享授权':null,cast:this.saved.cast&&!remote.castActive?'等待手机确认屏幕共享':null}};
  }
  async execute(body){
    const current=this.snapshot(false);
    if(body.action!=='stop'&&body.revision!==current.revision)throw Object.assign(Error('settings_changed'),{status:409,code:'settings_changed'});
    if(['unpair','disconnect','connect'].includes(body.action)&&current.device?.id!==body.deviceId)throw Object.assign(Error('device_changed'),{status:409,code:'device_changed'});
    if(body.action==='clipboard'){
      if(typeof body.enabled!=='boolean'||!current.device||current.device.id!==body.deviceId)
        throw Object.assign(Error('device_changed'),{status:409,code:'device_changed'});
      this.receiver.setClipboardOptIn(body.deviceId,body.enabled);
    }else if(body.action==='refresh-pairing')this.refreshPairing();
    else if(body.action==='unpair')this.revokePairing();
    else if(body.action==='connect'||body.action==='disconnect')this.receiver.setConnectionEnabled(body.action==='connect');
    else if(body.action==='rename'){
      if(typeof body.value!=='string'||body.value.trim()!==body.value||!body.value.length||body.value.length>64||/[\p{Cc}]/u.test(body.value))throw Object.assign(Error('invalid_name'),{status:400});
      this.saved.name=body.value;this.persist();
    }else if(body.action==='feature'){
      if(!Object.hasOwn(FEATURES,body.value)||typeof body.enabled!=='boolean')throw Object.assign(Error('unsupported_feature'),{status:400});
      const key=FEATURES[body.value];this.saved[key]=body.enabled;
      if(key==='input'&&body.enabled){this.saved.cast=true;this.receiver.setNativeFeature('cast',true);}
      if(key==='cast'&&!body.enabled){this.saved.input=false;this.receiver.setNativeFeature('input',false);this.receiver.topdrop.requestFeature?.('km-share',false);}
      this.receiver.setNativeFeature(key,body.enabled);this.persist();
      if(!['files','calendar'].includes(key))this.receiver.topdrop.requestFeature?.(body.value,body.enabled,this.saved.notifications||this.saved.phone);
    }else if(body.action==='stop'){setTimeout(()=>void this.stop(),150).unref();}
    else throw Object.assign(Error('unsupported_action'),{status:400});
    this.revision++;this.receiver.topdrop.changed();return this.snapshot(true);
  }
}
