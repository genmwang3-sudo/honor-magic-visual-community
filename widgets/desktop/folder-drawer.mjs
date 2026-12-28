// Match desktop files: click selects through normal focus, double click opens.
export function wireDrawerActivation(row,activate){
  row.addEventListener('click',event=>event.stopPropagation());
  row.addEventListener('dblclick',event=>{event.stopPropagation();if(!event.ctrlKey&&!event.shiftKey&&!event.altKey)activate();});
  row.addEventListener('keydown',event=>{if(event.key==='Enter'||event.key===' '){event.preventDefault();event.stopPropagation();if(!event.repeat)activate();}});
}

// Native-equivalent 272 x 270 logical geometry. A view retains only visible
// rows plus one overscan row on either side, even for 2,000 folder members.
const drawerPitch=61,drawerRow=59,drawerInset=14;
export function drawerGeometry(count,width,height,scroll=0){
  count=Math.max(0,count);const unit=Math.max(.01,Math.min(width/272,height/270)),stride=drawerPitch*unit,pad=drawerInset*unit;
  const maximum=Math.max(0,count*stride-(drawerPitch-drawerRow)*unit+2*pad-height),offset=Math.max(0,Math.min(maximum,scroll));
  const first=Math.max(0,Math.floor((offset-pad)/stride)-1),last=Math.min(count,Math.ceil((offset+height-pad)/stride)+1);
  return {unit,stride,pad,maximum,offset,first,last,height:Math.max(height,count*stride-(drawerPitch-drawerRow)*unit+2*pad)};
}
export function createFolderDrawer({host,ids,create,scrollRows=0,save=()=>{}}){
  const document=host.ownerDocument,window=document.defaultView,list=document.createElement('div'),nodes=new Map();
  list.className='drawer-list';host.append(list);host.classList.add('drawer-scroll');host.setAttribute('role','group');host.setAttribute('aria-label','应用列表，可滚动');
  let frame=0,disposed=false,initial=true,geometry=null;
  function render(){
    if(disposed)return;
    const mounted=host.clientWidth>0&&host.clientHeight>0,width=host.clientWidth||272,height=host.clientHeight||270;
    geometry=drawerGeometry(ids.length,width,height,initial?scrollRows*drawerPitch*Math.min(width/272,height/270):host.scrollTop);
    list.style.height=geometry.height+'px';if(mounted){initial=false;host.scrollTop=geometry.offset;}
    host.style.setProperty('--drawer-unit',geometry.unit);host.classList.toggle('is-scrolled',geometry.offset>.5);host.classList.toggle('is-end',geometry.offset>=geometry.maximum-.5);
    for(const [index,row] of nodes)if(index<geometry.first||index>=geometry.last){row.remove();nodes.delete(index);}
    let cursor=list.firstElementChild;
    for(let index=geometry.first;index<geometry.last;index++){
      let row=nodes.get(index);if(!row){row=create(ids[index]);row.dataset.drawerIndex=String(index);nodes.set(index,row);list.append(row);}
      row.style.top=geometry.pad+index*geometry.stride+'px';row.style.height=drawerRow*geometry.unit+'px';
      row.setAttribute('aria-posinset',String(index+1));row.setAttribute('aria-setsize',String(ids.length));
      if(row===cursor)cursor=cursor.nextElementSibling;else list.insertBefore(row,cursor);
    }
    if(!ids.length&&!list.firstChild){const empty=document.createElement('span');empty.className='drawer-empty';empty.textContent='空文件夹';list.append(empty);}
    if(mounted)save(geometry.offset/geometry.stride);
  }
  function schedule(){if(!disposed&&!frame)frame=window.requestAnimationFrame(()=>{frame=0;render();});}
  function scroll(){save(host.scrollTop/(geometry?.stride||drawerPitch));schedule();}
  function key(event){
    const current=event.target.closest('[data-drawer-index]');if(!current||event.ctrlKey||event.altKey||event.isComposing)return;
    const index=Number(current.dataset.drawerIndex),step={ArrowUp:-1,ArrowDown:1,PageUp:-4,PageDown:4};
    let next=event.key==='Home'?0:event.key==='End'?ids.length-1:event.key in step?index+step[event.key]:null;
    if(event.key==='Tab'){const value=index+(event.shiftKey?-1:1);if(value>=0&&value<ids.length)next=value;}
    if(next===null){if(event.key==='Tab')event.stopPropagation();return;}
    event.preventDefault();event.stopPropagation();next=Math.max(0,Math.min(ids.length-1,next));
    const top=geometry.pad+next*geometry.stride,bottom=top+drawerRow*geometry.unit;
    if(next===0)host.scrollTop=0;else if(next===ids.length-1)host.scrollTop=geometry.maximum;
    else if(top<host.scrollTop)host.scrollTop=top;else if(bottom>host.scrollTop+host.clientHeight)host.scrollTop=bottom-host.clientHeight;
    render();nodes.get(next)?.focus({preventScroll:true});
  }
  const observer=new window.ResizeObserver(schedule);observer.observe(host);host.addEventListener('scroll',scroll,{passive:true});host.addEventListener('keydown',key);
  render();
  return {dispose(){if(!initial)save(host.scrollTop/(geometry?.stride||drawerPitch));disposed=true;if(frame)window.cancelAnimationFrame(frame);observer.disconnect();host.removeEventListener('scroll',scroll);host.removeEventListener('keydown',key);nodes.clear();},get count(){return nodes.size;}};
}
