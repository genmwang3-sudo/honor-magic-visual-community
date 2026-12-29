"use strict";

/** Renders independently decoded AVC video frames from the local receiver. */
class CastVideo {
  constructor(canvas,src,codec,onFrame,onError) {
    this.canvas=canvas;
    this.src=src;
    this.codec=codec;
    this.onFrame=onFrame;
    this.onError=onError;
    this.abort=new AbortController();
    this.decoder=null;
    this.tags=new Map();
    this.shape="";
    this.decoded=0;
    this.context=canvas.getContext("2d",{alpha:false,desynchronized:true});
  }

  async run() {
    try {
      if (!window.VideoDecoder || !this.context) {
        this.onError("此浏览器无法解码 H.264",false);
        return;
      }
      const config={codec:this.codec,optimizeForLatency:true,hardwareAcceleration:"prefer-hardware"};
      let choice=await VideoDecoder.isConfigSupported(config);
      if(!choice.supported)choice=await VideoDecoder.isConfigSupported({...config,hardwareAcceleration:"no-preference"});
      if (!choice.supported) {
        this.onError("此浏览器不支持当前 H.264 画面",false);
        return;
      }
      if (this.abort.signal.aborted) return;
      const response=await fetch(this.src,{cache:"no-store",signal:this.abort.signal});
      if (!response.ok || !response.body) throw Error("正在重新连接投屏");
      const reader=response.body.getReader();
      let remainder=new Uint8Array();
      try {
        for (;;) {
          const result=await reader.read();
          if (result.done || this.abort.signal.aborted) break;
          let data=result.value;
          if (remainder.length) {
            data=new Uint8Array(remainder.length+result.value.length);
            data.set(remainder);
            data.set(result.value,remainder.length);
          }
          let offset=0;
          while (data.length-offset>=24) {
            const header=new DataView(data.buffer,data.byteOffset+offset,24);
            const length=header.getUint32(0);
            if (length===0 || length>1024*1024) throw Error("收到无效的投屏画面");
            if (data.length-offset<24+length) break;
            this.decode(header,data.subarray(offset+24,offset+24+length),choice.config);
            offset+=24+length;
          }
          remainder=data.slice(offset);
        }
      } finally { reader.releaseLock(); }
      if (!this.abort.signal.aborted) this.onError("等待手机投屏",true);
    } catch (error) {
      if (!this.abort.signal.aborted) this.onError(error.message || "正在重新连接投屏",true);
    }
  }

  decode(header,data,config) {
    const width=header.getUint16(8),height=header.getUint16(10);
    const key=header.getUint32(12)===1;
    const time=Number(header.getBigUint64(16)),viewport=header.getUint32(4);
    const shape=width+"x"+height;
    if (this.decoder && (this.decoder.decodeQueueSize>12 || this.shape!==shape)) this.closeDecoder();
    if (!this.decoder) {
      if (!key) return;
      this.shape=shape;
      this.decoder=new VideoDecoder({
        output:frame=>this.show(frame),
        error:()=>this.closeDecoder()
      });
      this.decoder.configure(config);
    }
    this.tags.set(time,{width,height,viewport});
    while (this.tags.size>30) this.tags.delete(this.tags.keys().next().value);
    this.decoder.decode(new EncodedVideoChunk({type:key?"key":"delta",timestamp:time,data}));
  }

  show(frame) {
    try {
      const tag=this.tags.get(frame.timestamp);
      this.tags.delete(frame.timestamp);
      if (!tag || this.abort.signal.aborted) return;
      if (this.canvas.width!==tag.width || this.canvas.height!==tag.height) {
        this.canvas.width=tag.width;
        this.canvas.height=tag.height;
      }
      this.context.drawImage(frame,0,0,this.canvas.width,this.canvas.height);
      this.decoded++;
      this.onFrame(tag);
    } finally { frame.close(); }
  }

  closeDecoder() {
    if (this.decoder?.state!=="closed") this.decoder?.close();
    this.decoder=null;
    this.tags.clear();
  }

  close() {
    this.abort.abort();
    this.closeDecoder();
  }
}
