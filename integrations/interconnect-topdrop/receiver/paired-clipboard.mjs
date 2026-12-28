import {createHash,randomUUID} from 'node:crypto';

const LIMIT=4096, TTL=60000;
const uuid=v=>typeof v==='string'&&/^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$/i.test(v);
const reject=(code,status=409)=>{throw Object.assign(new Error(code),{code,status});};
export function plainText(text){
  return typeof text==='string'&&text.length>0&&text.length<=LIMIT&&text.isWellFormed()&&
    Buffer.byteLength(text,'utf8')<=LIMIT&&!/[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]/u.test(text);
}

// Only hints travel on shared status streams. One bounded, single-use payload lives in RAM.
export class PairedClipboard {
  constructor(context,notify,{now=Date.now,timer=setTimeout,clear=clearTimeout}={}){
    this.context=context;this.notify=notify;this.now=now;this.timer=timer;this.clear=clear;
    this.order={pc:0,phone:0};this.attached=false;this.key=null;this.epoch=null;this.pending=null;this.seen=new Map();this.last=null;
  }
  clearItem(){if(this.alarm!=null)this.clear(this.alarm);this.alarm=null;this.pending=null;}
  sync(){
    const c=this.context();
    const key=this.attached&&c.online&&c.capable&&c.pcOn&&c.phoneOn&&c.device&&c.link?[c.device,c.link,c.consent??""].join("/"):null;
    if(key===this.key)return false;
    this.clearItem();this.last=null;this.seen.clear();this.order={pc:0,phone:0};this.key=key;this.epoch=key?randomUUID():null;
    return true;
  }
  attach(on){this.attached=on;if(this.sync())this.notify();}
  changed(){this.sync();this.notify();}
  view(side){
    const c=this.context();
    const current=this.attached&&c.online&&c.capable&&c.pcOn&&c.phoneOn&&!!c.device&&!!c.link&&[c.device,c.link,c.consent??""].join("/")===this.key;
    const p=this.pending;
    return {supported:true,deviceId:c.device??null,capable:!!c.capable,pcOn:!!c.pcOn,phoneOn:!!c.phoneOn,
      linkId:c.link??null,epoch:current?this.epoch:null,
      pending:current&&p&&p.to===side&&p.expires>this.now()?p.id:null};
  }
  action(side,operation,b){
    this.sync();const state=this.view(side);
    if(!b||!state.epoch||b.epoch!==state.epoch||
       (side==='phone'?b.linkId!==state.linkId:b.deviceId!==state.deviceId))reject('clipboard_session_changed');
    if(!uuid(b.id))reject('invalid_clipboard_event',400);
    const now=this.now();
    if(operation==='take'){
      const p=this.pending;
      if(!p||p.id!==b.id||p.to!==side||p.expires<=now)reject('clipboard_expired',410);
      this.clearItem();this.notify();return {id:p.id,epoch:this.epoch,text:p.text};
    }
    if(operation!=='publish')reject('route_not_supported',404);
    if(!plainText(b.text))reject('invalid_clipboard_text',400);
    for(const [id,until] of this.seen)if(until<=now)this.seen.delete(id);
    if(this.seen.has(b.id))return {accepted:false,duplicate:true};
    if(!Number.isSafeInteger(b.seq)||b.seq<1)reject('invalid_clipboard_sequence',400);
    if(b.seq<=this.order[side])reject('clipboard_stale_event');
    if(this.seen.size>=128)reject('clipboard_rate_limited',429);
    const digest=createHash('sha256').update(b.text).digest('hex');
    this.order[side]=b.seq;this.seen.set(b.id,now+TTL);
    if(this.last?.digest===digest&&this.last.until>now)return {accepted:false,duplicate:true};
    this.last={digest,until:now+TTL};this.clearItem();
    const item=this.pending={id:b.id,to:side==='phone'?'pc':'phone',text:b.text,expires:now+TTL};
    this.alarm=this.timer(()=>{if(this.pending===item){this.clearItem();this.notify();}},TTL);this.alarm?.unref?.();
    this.notify();return {accepted:true};
  }
  close(){this.attached=false;this.sync();this.clearItem();this.seen.clear();this.last=null;}
}
