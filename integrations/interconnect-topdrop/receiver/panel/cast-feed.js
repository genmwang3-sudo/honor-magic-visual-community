"use strict";

class CastFeed {
  constructor(image, placeholder, label, followViewport = false) {
    this.image = image;
    this.placeholder = placeholder;
    this.label = label;
    this.followViewport = followViewport;
    this.source = null;
    this.video = null;
    this.presented = null;
    this.canvas = document.createElement("canvas");
    this.canvas.className="cast-surface";
    this.canvas.hidden=true;
    this.canvas.setAttribute("role","img");
    this.canvas.setAttribute("aria-label","手机投屏画面");
    image.before(this.canvas);
    this.image.addEventListener("error",() => {
      if (!this.video && this.source) this.reset("正在恢复投屏");
    });
  }

  update(cast) {
    if (!cast.active || !cast.revision) {
      this.reset(cast.active ? "等待画面" : "在手机上开始投屏");
      return;
    }
    if (cast.codec) {
      const source="/api/cast/video?generation="+cast.generation;
      if (this.source===source && this.video?.codec===cast.codec) return;
      this.reset("正在接收视频");
      this.source=source;
      this.video=new CastVideo(this.canvas,source,cast.codec,tag=>{
        this.presented=tag;
        this.canvas.hidden=false;
        this.placeholder.hidden=true;
      },(message,retry)=>{
        if(retry){this.reset(message);return;}
        this.canvas.hidden=true;
        this.placeholder.hidden=false;
        this.label.textContent=message;
      });
      void this.video.run();
      return;
    }
    const source = "/api/cast/stream?generation=" + cast.generation + (this.followViewport ? "&viewport=" + cast.viewport : "");
    if (source === this.source) return;
    this.reset("正在接收画面");
    this.source = source;
    this.image.src = source;
    this.image.hidden = false;
    const ready=()=>{
      if(this.source===source&&this.image.naturalWidth>0)this.placeholder.hidden=true;
    };
    this.image.addEventListener("load",ready,{once:true});
  }

  surface() { return this.video ? this.canvas : this.image; }

  readyFor(cast) {
    if (this.video) return !this.canvas.hidden && this.presented?.viewport===cast.viewport
      && this.presented.width===cast.width && this.presented.height===cast.height;
    return !!this.source && !this.image.hidden && this.image.naturalWidth===cast.width && this.image.naturalHeight===cast.height
      && this.image.currentSrc===new URL(this.source,location.href).href;
  }

  reset(message = "在手机上开始投屏") {
    this.source = null;
    this.presented = null;
    this.video?.close();
    this.video=null;
    this.canvas.hidden=true;
    this.image.removeAttribute("src");
    this.image.hidden = true;
    this.placeholder.hidden = false;
    this.label.textContent = message;
  }
}
