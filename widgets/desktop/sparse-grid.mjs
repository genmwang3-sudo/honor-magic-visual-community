// A bounded forbidden-anchor sweep for ordinary drags, with an exact
// O(members + occupied) memory fallback for fragmented large groups.
export const maximumExpandedPairs=8192;
function compact(rectangles){
 const horizontal=[],result=[];
 for(const r of [...rectangles].sort((a,b)=>a.y-b.y||a.h-b.h||a.x-b.x)){
  const last=horizontal.at(-1);
  if(last&&last.y===r.y&&last.h===r.h&&last.x+last.w===r.x)last.w+=r.w;
  else horizontal.push({...r});
 }
 for(const r of horizontal.sort((a,b)=>a.x-b.x||a.w-b.w||a.y-b.y)){
  const last=result.at(-1);
  if(last&&last.x===r.x&&last.w===r.w&&last.y+last.h===r.y)last.h+=r.h;
  else result.push({...r});
 }
 return result;
}
function after(values,value){let low=0,high=values.length;while(low<high){const mid=Math.floor((low+high)/2);if(values[mid]<=value)low=mid+1;else high=mid;}return low;}
export function nearestSparseAnchor(anchor,members,board,exclude=[],diagnostics=null,pairBudget=maximumExpandedPairs){
 if(!members?.length||members.some(m=>![m.dx,m.dy,m.w,m.h].every(Number.isSafeInteger)||m.w<1||m.h<1)||
    ![anchor.x,anchor.y,board.columns,board.rows].every(Number.isSafeInteger)||board.columns<1||board.rows<1)return null;
 const ignored=new Set(exclude),moving=compact(members.map(m=>({x:m.dx,y:m.dy,w:m.w,h:m.h}))),
  occupied=compact(Object.entries(board.placements).filter(([key])=>!ignored.has(key)).map(([,r])=>r));
 let left=-2147483648,top=-2147483648,right=2147483647,bottom=2147483647;
 for(const m of moving){left=Math.max(left,-m.x);top=Math.max(top,-m.y);right=Math.min(right,board.columns-m.x-m.w);bottom=Math.min(bottom,board.rows-m.y-m.h);}
 if(left>right||top>bottom)return null;
 moving.sort((a,b)=>Math.max(Math.abs(a.x),Math.abs(a.y))-Math.max(Math.abs(b.x),Math.abs(b.y))||a.y-b.y||a.x-b.x);
 if(left===0)left=0;if(top===0)top=0;if(right===0)right=0;if(bottom===0)bottom=0;
 if(diagnostics)Object.assign(diagnostics,{memberRects:moving.length,occupiedRects:occupied.length,expandedPairs:0,peakPendingRegions:0,peakRayIntervals:0,visitedRegions:0,collisionQueries:0,obstacleTests:0,rasterRegions:0,rasterPairVisits:0,rasterCells:0,streamed:false});
 let minX=Infinity,minY=Infinity,maxX=-Infinity,maxY=-Infinity;
 for(const o of occupied){minX=Math.min(minX,o.x);maxX=Math.max(maxX,o.x);minY=Math.min(minY,o.y);maxY=Math.max(maxY,o.y);}
 const indexY=maxY-minY>maxX-minX;
 occupied.sort((a,b)=>indexY?a.y-b.y:a.x-b.x);const prefixEnd=[];let edge=-Infinity;
 for(const o of occupied){edge=Math.max(edge,indexY?o.y+o.h:o.x+o.w);prefixEnd.push(edge);}
 function collision(x,y){
  if(diagnostics)diagnostics.collisionQueries++;
  for(const m of moving){
   const px=x+m.x,py=y+m.y;
   for(let i=after(prefixEnd,indexY?py:px);i<occupied.length&&(indexY?occupied[i].y<py+m.h:occupied[i].x<px+m.w);i++){
    const o=occupied[i];if(diagnostics)diagnostics.obstacleTests++;
    if(px>=o.x+o.w||px+m.w<=o.x||py>=o.y+o.h||py+m.h<=o.y)continue;
    return {left:Math.max(left,o.x-m.x-m.w+1),right:Math.min(right,o.x+o.w-m.x-1),top:Math.max(top,o.y-m.y-m.h+1),bottom:Math.min(bottom,o.y+o.h-m.y-1)};
   }
  }
  return null;
 }
 const fits=(x,y)=>x>=left&&x<=right&&y>=top&&y<=bottom&&!collision(x,y);
 if(fits(anchor.x,anchor.y))return {x:anchor.x,y:anchor.y};
 for(const [dx,dy] of [[0,-1],[-1,0],[1,0],[0,1],[-1,-1],[1,-1],[-1,1],[1,1]])
  if(fits(anchor.x+dx,anchor.y+dy))return {x:anchor.x+dx,y:anchor.y+dy};
 function before(a,b){
  const ax=BigInt(a.x)-BigInt(anchor.x),ay=BigInt(a.y)-BigInt(anchor.y),bx=BigInt(b.x)-BigInt(anchor.x),by=BigInt(b.y)-BigInt(anchor.y),da=ax*ax+ay*ay,db=bx*bx+by*by;
  return da<db||da===db&&(a.y<b.y||a.y===b.y&&a.x<b.x);
 }
 function stream(){
  if(diagnostics)diagnostics.streamed=true;
  let best=null;
  // A sorted interval stream visits each member/obstacle pair at most once
  // per direction, with only one pending interval per compact member.
  if(left===right||top===bottom){
   const horizontal=top===bottom,lo=horizontal?left:top,hi=horizontal?right:bottom,origin=Math.max(lo,Math.min(hi,horizontal?anchor.x:anchor.y));
   const length=r=>horizontal?r.w:r.h;
   function ray(direction){
    const axis=r=>direction>0?(horizontal?r.x:r.y):-(horizontal?r.x:r.y)-length(r)+1;
    const order=Array.from({length:occupied.length},(_,i)=>i).sort((a,b)=>axis(occupied[a])-axis(occupied[b]));
    const ends=[];let end=-Infinity;for(const i of order){end=Math.max(end,axis(occupied[i])+length(occupied[i]));ends.push(end);}
    const cursor=new Int32Array(moving.length),heap=[];
    function next(member,item){
     const m=moving[member],start=axis(m),fixed=horizontal?top+m.y:left+m.x,fixedLength=horizontal?m.h:m.w;
     while(cursor[member]<order.length){
      const o=occupied[order[cursor[member]++]];if(diagnostics)diagnostics.obstacleTests++;
      const other=horizontal?o.y:o.x,otherLength=horizontal?o.h:o.w,right=axis(o)+length(o)-start-1;
      if(fixed<other+otherLength&&fixed+fixedLength>other&&right>=origin*direction){Object.assign(item,{left:axis(o)-start-length(m)+1,right,member});return item;}
     }
     return null;
    }
    function push(item){let at=heap.length;heap.push(item);while(at>0){const parent=Math.floor((at-1)/2);if(heap[parent].left<=item.left)break;heap[at]=heap[parent];at=parent;}heap[at]=item;}
    function pop(){const first=heap[0],last=heap.pop();if(heap.length){let at=0;while(at*2+1<heap.length){let child=at*2+1;if(child+1<heap.length&&heap[child+1].left<heap[child].left)child++;if(last.left<=heap[child].left)break;heap[at]=heap[child];at=child;}heap[at]=last;}return first;}
    for(let m=0;m<moving.length;m++){cursor[m]=after(ends,origin*direction+axis(moving[m]));const item=next(m,{});if(item)push(item);}
    let at=origin*direction,limit=direction>0?hi:-lo;
    while(at<=limit){
     if(diagnostics)diagnostics.peakRayIntervals=Math.max(diagnostics.peakRayIntervals,heap.length);
     if(!heap.length||heap[0].left>at){const value=at*direction||0;return horizontal?{x:value,y:top}:{x:left,y:value};}
     const item=pop();if(diagnostics)diagnostics.visitedRegions++;at=Math.max(at,item.right+1);if(at>limit)return null;
     const another=next(item.member,item);if(another)push(another);
    }
    return null;
   }
   best=ray(-1);const other=ray(1);return other&&(!best||before(other,best))?other:best;
  }
  // Int32 domains need at most 64 binary splits on one pending path.
  const pending=new Float64Array(128*4),raster=new Uint32Array(64*2);let count=0;
  function push(l,t,r,b){const at=count++*4;pending[at]=l;pending[at+1]=t;pending[at+2]=r;pending[at+3]=b;}
  const lower=(l,t,r,b)=>({x:Math.max(l,Math.min(r,anchor.x)),y:Math.max(t,Math.min(b,anchor.y))});
  push(left,top,right,bottom);
  while(count){
   if(diagnostics)diagnostics.peakPendingRegions=Math.max(diagnostics.peakPendingRegions,count);
   const at=--count*4,l=pending[at],t=pending[at+1],r=pending[at+2],b=pending[at+3],p=lower(l,t,r,b);
   if(best&&!before(p,best))continue;if(diagnostics)diagnostics.visitedRegions++;
   const blocked=collision(p.x,p.y);if(!blocked){best=p;continue;}
   if(blocked.left<=l&&blocked.right>=r&&blocked.top<=t&&blocked.bottom>=b)continue;
   // A 512-byte local mask resolves fragmented dense regions. Coverage
   // stops as soon as the whole region is blocked, without enumerating every
   // member/obstacle pair or performing one collision query per anchor.
   if(r-l<64&&b-t<64){
    const width=r-l+1,height=b-t+1,fullLow=width>=32?0xffffffff:(2**width-1)>>>0,fullHigh=width<=32?0:(2**(width-32)-1)>>>0;
    raster.fill(0);let fullRows=0;
    if(diagnostics){diagnostics.rasterRegions++;diagnostics.rasterCells+=width*height;}
    coverage:for(const m of moving){
     const px=l+m.x,py=t+m.y,pr=r+m.x+m.w,pb=b+m.y+m.h;
     for(let i=after(prefixEnd,indexY?py:px);i<occupied.length&&(indexY?occupied[i].y<pb:occupied[i].x<pr);i++){
      const o=occupied[i];if(diagnostics)diagnostics.obstacleTests++;
      const x1=Math.max(l,o.x-m.x-m.w+1),x2=Math.min(r,o.x+o.w-m.x-1),y1=Math.max(t,o.y-m.y-m.h+1),y2=Math.min(b,o.y+o.h-m.y-1);
      if(x1>x2||y1>y2)continue;if(diagnostics)diagnostics.rasterPairVisits++;
      const xl=x1-l,xr=x2-l,maskLow=xl>=32?0:((0xffffffff<<xl)&(0xffffffff>>>(31-Math.min(31,xr))))>>>0,
       maskHigh=xr<32?0:((0xffffffff<<Math.max(0,xl-32))&(0xffffffff>>>(63-xr)))>>>0;
      for(let cy=y1-t;cy<=y2-t;cy++){
       const at=cy*2,low=raster[at],high=raster[at+1];if(low===fullLow&&high===fullHigh)continue;
       raster[at]=(low|maskLow)>>>0;raster[at+1]=(high|maskHigh)>>>0;
       if(raster[at]===fullLow&&raster[at+1]===fullHigh&&++fullRows===height)break coverage;
      }
     }
    }
    if(fullRows<height)for(let cy=0;cy<height;cy++){
     let rowX=null;
     for(let cx=0;cx<width;cx++)if(!(raster[cy*2+Math.floor(cx/32)]&(1<<(cx%32)))&&(rowX===null||Math.abs(l+cx-anchor.x)<Math.abs(rowX-anchor.x)))rowX=l+cx;
     if(rowX!==null){const candidate={x:rowX,y:t+cy};if(!best||before(candidate,best))best=candidate;}
    }
    continue;
   }
   const vertical=blocked.left<=l&&blocked.right>=r,horizontal=blocked.top<=t&&blocked.bottom>=b;
   const splitX=l<r&&!vertical&&(horizontal||r-l>=b-t);
   if(splitX){const mid=l+Math.floor((r-l)/2);if(before(lower(mid+1,t,r,b),lower(l,t,mid,b))){push(l,t,mid,b);push(mid+1,t,r,b);}else{push(mid+1,t,r,b);push(l,t,mid,b);}}
   else{const mid=t+Math.floor((b-t)/2);if(before(lower(l,mid+1,r,b),lower(l,t,r,mid))){push(l,t,r,mid);push(l,mid+1,r,b);}else{push(l,mid+1,r,b);push(l,t,r,mid);}}
  }
  return best;
 }
 // Check before constructing any forbidden rectangles or event arrays. Tests
 // may lower the budget to exercise streaming; it can never exceed this bound.
 const budget=Number.isSafeInteger(pairBudget)?Math.max(0,Math.min(maximumExpandedPairs,pairBudget)):maximumExpandedPairs;
 if(occupied.length&&moving.length>Math.floor(budget/occupied.length))return stream();
 const unique=new Map();
 for(const o of occupied)for(const m of moving){
  if(diagnostics)diagnostics.expandedPairs++;
  const b={left:Math.max(left,o.x-m.x-m.w+1),right:Math.min(right,o.x+o.w-m.x-1),top:Math.max(top,o.y-m.y-m.h+1),bottom:Math.min(bottom,o.y+o.h-m.y-1)};
  if(b.left<=b.right&&b.top<=b.bottom)unique.set([b.left,b.top,b.right,b.bottom].join(','),b);
 }
 const cuts=[...new Set([left,right+1,...[...unique.values()].flatMap(b=>[b.left,b.right+1])])].sort((a,b)=>a-b),indices=new Map(cuts.map((x,i)=>[x,i]));
 const events=[{y:top,delta:0},{y:bottom+1,delta:0},...[...unique.values()].flatMap(b=>[
  {y:b.top,left:indices.get(b.left),right:indices.get(b.right+1)-1,delta:1},{y:b.bottom+1,left:indices.get(b.left),right:indices.get(b.right+1)-1,delta:-1}])].sort((a,b)=>a.y-b.y);
 const cover=new Int32Array(cuts.length*4),free=new Uint8Array(cuts.length*4).fill(1);
 function add(node,l,r,from,to,delta){
  if(from<=l&&r<=to)cover[node]+=delta;
  else{const mid=Math.floor((l+r)/2);if(from<=mid)add(node*2,l,mid,from,to,delta);if(to>mid)add(node*2+1,mid+1,r,from,to,delta);}
  free[node]=cover[node]===0&&(l===r||free[node*2]||free[node*2+1])?1:0;
 }
 function search(node,l,r,value,reverse){
  if(!free[node]||(reverse?cuts[l]>value:cuts[r+1]-1<value))return null;
  if(l===r)return reverse?Math.min(value,cuts[r+1]-1):Math.max(value,cuts[l]);
  const mid=Math.floor((l+r)/2);return reverse?search(node*2+1,mid+1,r,value,true)??search(node*2,l,mid,value,true):search(node*2,l,mid,value,false)??search(node*2+1,mid+1,r,value,false);
 }
 let best=null;
 for(let at=0;at<events.length;){
  const first=events[at].y;
  do{const e=events[at++];if(e.delta)add(1,0,cuts.length-2,e.left,e.right,e.delta);}while(at<events.length&&events[at].y===first);
  if(at===events.length||first>bottom||!free[1])continue;
  const y=Math.max(first,Math.min(anchor.y,bottom,events[at].y-1));
  for(const x of [search(1,0,cuts.length-2,anchor.x,true),search(1,0,cuts.length-2,anchor.x,false)])if(x!==null){const next={x,y};if(!best||before(next,best))best=next;}
 }
 return best;
}
