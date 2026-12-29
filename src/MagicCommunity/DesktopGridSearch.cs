namespace MagicCommunity;

// Grid dimensions never allocate cells. Ordinary drags use a bounded interval
// sweep; fragmented large groups stream collision rectangles on demand.
internal static class DesktopGridSearch
{
    internal const int MaximumExpandedPairs=8192;
    internal sealed class SearchStats
    {
        public int MemberRects{get;set;}
        public int OccupiedRects{get;set;}
        public int ExpandedPairs{get;set;}
        public int PeakPendingRegions{get;set;}
        public int PeakRayIntervals{get;set;}
        public long VisitedRegions{get;set;}
        public long CollisionQueries{get;set;}
        public long ObstacleTests{get;set;}
        public long RasterRegions{get;set;}
        public long RasterPairVisits{get;set;}
        public long RasterCells{get;set;}
        public bool Streamed{get;set;}
    }
    private readonly record struct Block(long Left,long Top,long Right,long Bottom);
    private readonly record struct Event(long Y,long Left,long Right,int Delta);
    private sealed class Intervals
    {
        private readonly long[] cuts;
        private readonly int[] cover;
        private readonly bool[] free;
        internal bool Any => free[1];
        internal Intervals(long[] cuts){this.cuts=cuts;cover=new int[cuts.Length*4];free=new bool[cuts.Length*4];Array.Fill(free,true);}
        internal void Add(long left,long right,int delta)=>Add(1,0,cuts.Length-2,Array.BinarySearch(cuts,left),Array.BinarySearch(cuts,right+1)-1,delta);
        private void Add(int node,int left,int right,int from,int to,int delta){
            if(from<=left&&right<=to)cover[node]+=delta;
            else{int mid=left+(right-left)/2;if(from<=mid)Add(node*2,left,mid,from,to,delta);if(to>mid)Add(node*2+1,mid+1,right,from,to,delta);}
            free[node]=cover[node]==0&&(left==right||free[node*2]||free[node*2+1]);
        }
        internal long? First(long from)=>Search(1,0,cuts.Length-2,from,false);
        internal long? Last(long to)=>Search(1,0,cuts.Length-2,to,true);
        private long? Search(int node,int left,int right,long value,bool reverse){
            if(!free[node]||(reverse?cuts[left]>value:cuts[right+1]-1<value))return null;
            if(left==right)return reverse?Math.Min(value,cuts[right+1]-1):Math.Max(value,cuts[left]);
            int mid=left+(right-left)/2;
            return reverse?Search(node*2+1,mid+1,right,value,true)??Search(node*2,left,mid,value,true):
                Search(node*2,left,mid,value,false)??Search(node*2+1,mid+1,right,value,false);
        }
    }
    private static List<GridRect> Compact(IReadOnlyList<GridRect> members){
        var horizontal=new List<GridRect>();
        foreach(var group in members.GroupBy(r=>(r.Y,r.H))){
            GridRect? current=null;
            foreach(var r in group.OrderBy(r=>r.X)){
                if(current is {} c&&(long)c.X+c.W==r.X&&(long)c.W+r.W<=int.MaxValue)current=c with{W=checked(c.W+r.W)};
                else{if(current is not null)horizontal.Add(current);current=r;}
            }
            if(current is not null)horizontal.Add(current);
        }
        var result=new List<GridRect>();
        foreach(var group in horizontal.GroupBy(r=>(r.X,r.W))){
            GridRect? current=null;
            foreach(var r in group.OrderBy(r=>r.Y)){
                if(current is {} c&&(long)c.Y+c.H==r.Y&&(long)c.H+r.H<=int.MaxValue)current=c with{H=checked(c.H+r.H)};
                else{if(current is not null)result.Add(current);current=r;}
            }
            if(current is not null)result.Add(current);
        }
        return result;
    }
    private sealed record Band(long Top,long Bottom,Intervals X);
    private sealed class Search
    {
        private readonly List<GridRect> members;
        private readonly GridRect[] occupied;
        private readonly long[] prefixEnd;
        private readonly bool indexY;
        private readonly SearchStats? stats;
        internal Block Bounds{get;}
        internal Search(IReadOnlyList<GridRect> moving,IEnumerable<GridRect> obstacles,Block bounds,SearchStats? diagnostics){
            Bounds=bounds;stats=diagnostics;members=Compact(moving);occupied=Compact(obstacles.ToArray()).ToArray();
            members.Sort((a,b)=>{
                long da=Math.Max(Math.Abs((long)a.X),Math.Abs((long)a.Y)),db=Math.Max(Math.Abs((long)b.X),Math.Abs((long)b.Y));
                return da!=db?da.CompareTo(db):a.Y!=b.Y?a.Y.CompareTo(b.Y):a.X.CompareTo(b.X);
            });
            if(occupied.Length>0)indexY=(long)occupied.Max(o=>o.Y)-occupied.Min(o=>o.Y)>(long)occupied.Max(o=>o.X)-occupied.Min(o=>o.X);
            Array.Sort(occupied,(a,b)=>indexY?a.Y.CompareTo(b.Y):a.X.CompareTo(b.X));prefixEnd=new long[occupied.Length];
            long edge=long.MinValue;for(int i=0;i<occupied.Length;i++){var o=occupied[i];edge=Math.Max(edge,indexY?(long)o.Y+o.H:(long)o.X+o.W);prefixEnd[i]=edge;}
            if(stats is not null){stats.MemberRects=members.Count;stats.OccupiedRects=occupied.Length;}
        }
        internal bool Small(int budget)=>occupied.Length==0||members.Count<=Math.Clamp(budget,0,MaximumExpandedPairs)/occupied.Length;
        private static int After(long[] values,long value){int low=0,high=values.Length;while(low<high){int mid=low+(high-low)/2;if(values[mid]<=value)low=mid+1;else high=mid;}return low;}
        private Block? Collision(long x,long y){
            if(stats is not null)stats.CollisionQueries++;
            foreach(var m in members){
                long px=x+m.X,py=y+m.Y;
                for(int i=After(prefixEnd,indexY?py:px);i<occupied.Length&&(indexY?occupied[i].Y<py+m.H:occupied[i].X<px+m.W);i++){
                    var o=occupied[i];if(stats is not null)stats.ObstacleTests++;
                    if(px>=(long)o.X+o.W||px+m.W<=o.X||py>=(long)o.Y+o.H||py+m.H<=o.Y)continue;
                    return new(Math.Max(Bounds.Left,(long)o.X-m.X-m.W+1),Math.Max(Bounds.Top,(long)o.Y-m.Y-m.H+1),
                        Math.Min(Bounds.Right,(long)o.X+o.W-m.X-1),Math.Min(Bounds.Bottom,(long)o.Y+o.H-m.Y-1));
                }
            }
            return null;
        }
        internal bool Fits(long x,long y)=>x>=Bounds.Left&&x<=Bounds.Right&&y>=Bounds.Top&&y<=Bounds.Bottom&&Collision(x,y) is null;
        private readonly record struct RayItem(long Left,long Right,int Member);
        private (int X,int Y)? Ray(Block bounds,long origin,bool horizontal,int direction){
            long lo=horizontal?bounds.Left:bounds.Top,hi=horizontal?bounds.Right:bounds.Bottom,at=origin*direction,limit=direction>0?hi:-lo;
            long Length(GridRect r)=>horizontal?r.W:r.H;
            long Axis(GridRect r){long start=horizontal?r.X:r.Y;return direction>0?start:-start-Length(r)+1;}
            var order=Enumerable.Range(0,occupied.Length).OrderBy(i=>Axis(occupied[i])).ToArray();var ends=new long[order.Length];
            long end=long.MinValue;for(int i=0;i<order.Length;i++){var o=occupied[order[i]];end=Math.Max(end,Axis(o)+Length(o));ends[i]=end;}
            var cursor=new int[members.Count];
            RayItem? Next(int member){
                var m=members[member];long start=Axis(m),fixedPosition=horizontal?bounds.Top+m.Y:bounds.Left+m.X,fixedLength=horizontal?m.H:m.W;
                while(cursor[member]<order.Length){
                    var o=occupied[order[cursor[member]++]];if(stats is not null)stats.ObstacleTests++;
                    long other=horizontal?o.Y:o.X,otherLength=horizontal?o.H:o.W,right=Axis(o)+Length(o)-start-1;
                    if(fixedPosition<other+otherLength&&fixedPosition+fixedLength>other&&right>=origin*direction)
                        return new(Axis(o)-start-Length(m)+1,right,member);
                }
                return null;
            }
            var heap=new PriorityQueue<RayItem,long>();
            for(int m=0;m<members.Count;m++){cursor[m]=After(ends,origin*direction+Axis(members[m]));if(Next(m) is {} item)heap.Enqueue(item,item.Left);}
            while(at<=limit){
                if(stats is not null)stats.PeakRayIntervals=Math.Max(stats.PeakRayIntervals,heap.Count);
                if(!heap.TryPeek(out var item,out _)||item.Left>at){long value=at*direction;return horizontal?((int)value,(int)bounds.Top):((int)bounds.Left,(int)value);}
                heap.Dequeue();if(stats is not null)stats.VisitedRegions++;at=Math.Max(at,item.Right+1);if(at>limit)return null;
                if(Next(item.Member) is {} next)heap.Enqueue(next,next.Left);
            }
            return null;
        }
        internal (int X,int Y)? Stream(Block bounds,int x,int y,bool nearest){
            if(stats is not null)stats.Streamed=true;
            (int X,int Y)? result=null;
            (int X,int Y) Lower(Block r)=>((int)(nearest?Math.Clamp((long)x,r.Left,r.Right):r.Left),(int)(nearest?Math.Clamp((long)y,r.Top,r.Bottom):r.Top));
            bool Before((int X,int Y) a,(int X,int Y) b){
                if(nearest){decimal ax=(long)a.X-x,ay=(long)a.Y-y,bx=(long)b.X-x,by=(long)b.Y-y,da=ax*ax+ay*ay,db=bx*bx+by*by;if(da!=db)return da<db;}
                return a.Y<b.Y||a.Y==b.Y&&a.X<b.X;
            }
            // Merge a k-way stream of forbidden intervals, one pending interval
            // per member: O(MN log M) worst-case work, O(M+N) memory. Empty
            // cells and far-away vacancies never increase the iteration count.
            if(bounds.Left==bounds.Right||bounds.Top==bounds.Bottom){
                bool horizontal=bounds.Top==bounds.Bottom;long origin=nearest?Math.Clamp((long)(horizontal?x:y),horizontal?bounds.Left:bounds.Top,horizontal?bounds.Right:bounds.Bottom):horizontal?bounds.Left:bounds.Top;
                if(nearest)result=Ray(bounds,origin,horizontal,-1);
                if(Ray(bounds,origin,horizontal,1) is {} p&&(result is null||Before(p,result.Value)))result=p;
                return result;
            }
            // Two Int32 axes need at most 64 binary splits on the pending path.
            // A region's nearest integer point is its exact distance lower bound.
            Span<Block> pending=stackalloc Block[128];Span<ulong> raster=stackalloc ulong[64];int size=1;pending[0]=bounds;
            while(size>0){
                if(stats is not null)stats.PeakPendingRegions=Math.Max(stats.PeakPendingRegions,size);
                var region=pending[--size];var p=Lower(region);if(result is {} best&&!Before(p,best))continue;
                if(stats is not null)stats.VisitedRegions++;
                if(Collision(p.X,p.Y) is not {} b){result=p;continue;}
                if(b.Left<=region.Left&&b.Right>=region.Right&&b.Top<=region.Top&&b.Bottom>=region.Bottom)continue;
                // A 512-byte exact local mask resolves dense fragmented
                // coverage and stops immediately when the region is full.
                if(region.Right-region.Left<64&&region.Bottom-region.Top<64){
                    int width=(int)(region.Right-region.Left+1),height=(int)(region.Bottom-region.Top+1),fullRows=0;
                    ulong full=width==64?ulong.MaxValue:(1UL<<width)-1;raster.Clear();
                    if(stats is not null){stats.RasterRegions++;stats.RasterCells+=width*height;}
                    foreach(var m in members){
                        long px=region.Left+m.X,py=region.Top+m.Y,pr=region.Right+m.X+m.W,pb=region.Bottom+m.Y+m.H;
                        for(int i=After(prefixEnd,indexY?py:px);i<occupied.Length&&(indexY?occupied[i].Y<pb:occupied[i].X<pr);i++){
                            var o=occupied[i];if(stats is not null)stats.ObstacleTests++;
                            long x1=Math.Max(region.Left,(long)o.X-m.X-m.W+1),x2=Math.Min(region.Right,(long)o.X+o.W-m.X-1),
                                y1=Math.Max(region.Top,(long)o.Y-m.Y-m.H+1),y2=Math.Min(region.Bottom,(long)o.Y+o.H-m.Y-1);
                            if(x1>x2||y1>y2)continue;if(stats is not null)stats.RasterPairVisits++;
                            int length=(int)(x2-x1+1);ulong mask=(length==64?ulong.MaxValue:(1UL<<length)-1)<<(int)(x1-region.Left);
                            for(int row=(int)(y1-region.Top);row<=y2-region.Top;row++){
                                if(raster[row]==full)continue;raster[row]|=mask;if(raster[row]==full&&++fullRows==height)break;
                            }
                            if(fullRows==height)break;
                        }
                        if(fullRows==height)break;
                    }
                    if(fullRows<height)for(int row=0;row<height;row++){
                        long? rowX=null;
                        for(int column=0;column<width;column++)if((raster[row]&(1UL<<column))==0){
                            long px=region.Left+column;if(rowX is null||nearest&&Math.Abs(px-x)<Math.Abs(rowX.Value-x))rowX=px;
                        }
                        if(rowX is {} cx){var candidate=((int)cx,(int)(region.Top+row));if(result is null||Before(candidate,result.Value))result=candidate;}
                    }
                    continue;
                }
                bool vertical=b.Left<=region.Left&&b.Right>=region.Right,horizontal=b.Top<=region.Top&&b.Bottom>=region.Bottom;
                bool splitX=region.Left<region.Right&&!vertical&&(horizontal||region.Right-region.Left>=region.Bottom-region.Top);
                Block a=region,c=region;
                if(splitX){long mid=region.Left+(region.Right-region.Left)/2;a=a with{Right=mid};c=c with{Left=mid+1};}
                else{long mid=region.Top+(region.Bottom-region.Top)/2;a=a with{Bottom=mid};c=c with{Top=mid+1};}
                if(Before(Lower(c),Lower(a)))(a,c)=(c,a);pending[size++]=c;pending[size++]=a;
            }
            return result;
        }
        internal IEnumerable<Band> Sweep(Block bounds){
            var blocks=new HashSet<Block>();
            foreach(var o in occupied)foreach(var m in members){
                if(stats is not null)stats.ExpandedPairs++;
                var b=new Block(Math.Max(bounds.Left,(long)o.X-m.X-m.W+1),Math.Max(bounds.Top,(long)o.Y-m.Y-m.H+1),
                    Math.Min(bounds.Right,(long)o.X+o.W-m.X-1),Math.Min(bounds.Bottom,(long)o.Y+o.H-m.Y-1));
                if(b.Left<=b.Right&&b.Top<=b.Bottom)blocks.Add(b);
            }
            var cuts=blocks.SelectMany(b=>new[]{b.Left,b.Right+1}).Append(bounds.Left).Append(bounds.Right+1).Distinct().Order().ToArray();
            var events=blocks.SelectMany(b=>new[]{new Event(b.Top,b.Left,b.Right,1),new Event(b.Bottom+1,b.Left,b.Right,-1)})
                .Append(new(bounds.Top,bounds.Left,bounds.Right,0)).Append(new(bounds.Bottom+1,bounds.Left,bounds.Right,0)).OrderBy(e=>e.Y).ToArray();
            var intervals=new Intervals(cuts);
            for(int at=0;at<events.Length;){
                long py=events[at].Y;
                do{var e=events[at++];if(e.Delta!=0)intervals.Add(e.Left,e.Right,e.Delta);}while(at<events.Length&&events[at].Y==py);
                if(at<events.Length&&py<=bounds.Bottom&&intervals.Any)yield return new(py,Math.Min(bounds.Bottom,events[at].Y-1),intervals);
            }
        }
        internal (int X,int Y)? First(long? fromY=null,long? toY=null,long? fromX=null,int budget=MaximumExpandedPairs){
            var bounds=Bounds with{Left=Math.Max(Bounds.Left,fromX??Bounds.Left),Top=Math.Max(Bounds.Top,fromY??Bounds.Top),Bottom=Math.Min(Bounds.Bottom,toY??Bounds.Bottom)};
            if(bounds.Left>bounds.Right||bounds.Top>bounds.Bottom)return null;
            if(!Small(budget))return Stream(bounds,0,0,false);
            foreach(var band in Sweep(bounds))if(band.X.First(long.MinValue) is {} x)return((int)x,(int)band.Top);
            return null;
        }
    }
    private static Search? Prepare(int columns,int rows,IReadOnlyList<GridRect> members,IEnumerable<GridRect> occupied,SearchStats? stats){
        if(columns<1||rows<1||members.Count==0||members.Any(r=>r.W<1||r.H<1))return null;
        long left=Math.Max(int.MinValue,members.Max(r=>-(long)r.X)),top=Math.Max(int.MinValue,members.Max(r=>-(long)r.Y)),
            right=Math.Min(int.MaxValue,members.Min(r=>(long)columns-r.X-r.W)),bottom=Math.Min(int.MaxValue,members.Min(r=>(long)rows-r.Y-r.H));
        return left>right||top>bottom?null:new(members,occupied,new(left,top,right,bottom),stats);
    }
    internal static (int X,int Y)? First(int columns,int rows,IReadOnlyList<GridRect> members,IEnumerable<GridRect> occupied,
        long? fromY=null,long? toY=null,long? fromX=null,SearchStats? stats=null,int pairBudget=MaximumExpandedPairs)=>Prepare(columns,rows,members,occupied,stats)?.First(fromY,toY,fromX,pairBudget);
    internal static (int X,int Y)? Nearest(int columns,int rows,IReadOnlyList<GridRect> members,IEnumerable<GridRect> occupied,int x,int y,
        SearchStats? stats=null,int pairBudget=MaximumExpandedPairs){
        var search=Prepare(columns,rows,members,occupied,stats);if(search is null)return null;
        if(search.Fits(x,y))return(x,y);
        foreach(var (dx,dy) in new (int,int)[]{(0,-1),(-1,0),(1,0),(0,1),(-1,-1),(1,-1),(-1,1),(1,1)}){
            long px=(long)x+dx,py=(long)y+dy;if(search.Fits(px,py))return((int)px,(int)py);
        }
        if(!search.Small(pairBudget))return search.Stream(search.Bounds,x,y,true);
        (int X,int Y)? best=null;decimal distance=decimal.MaxValue;
        foreach(var band in search.Sweep(search.Bounds)){
            long py=Math.Clamp((long)y,band.Top,band.Bottom);
            foreach(var px in new[]{band.X.Last(x),band.X.First(x)})if(px is {} cx){
                decimal dx=cx-(long)x,dy=py-(long)y,next=dx*dx+dy*dy;
                if(next<distance||(next==distance&&(best is null||py<best.Value.Y||py==best.Value.Y&&cx<best.Value.X))){distance=next;best=((int)cx,(int)py);}
            }
        }
        return best;
    }
    internal static GridRect? First(DesktopGrid grid,int w,int h,string? ignore=null){
        var result=First(grid.Columns,grid.Rows,[new(0,0,w,h)],grid.Placements.Where(p=>p.Key!=ignore).Select(p=>p.Value));
        return result is {} p?new(p.X,p.Y,w,h):null;
    }
    internal static GridRect? Nearest(DesktopGrid grid,int w,int h,int x,int y,string? ignore=null){
        var result=Nearest(grid.Columns,grid.Rows,[new(0,0,w,h)],grid.Placements.Where(p=>p.Key!=ignore).Select(p=>p.Value),x,y);
        return result is {} p?new(p.X,p.Y,w,h):null;
    }
    internal static GridRect? After(DesktopGrid grid,int w,int h,int x,int y){
        var members=new[]{new GridRect(0,0,w,h)};var occupied=grid.Placements.Values;
        x=Math.Clamp(x,0,grid.Columns-1);y=Math.Clamp(y,0,grid.Rows-1);
        var result=First(grid.Columns,grid.Rows,members,occupied,y,y,x)??First(grid.Columns,grid.Rows,members,occupied,(long)y+1)??First(grid.Columns,grid.Rows,members,occupied);
        return result is {} p?new(p.X,p.Y,w,h):null;
    }
    internal static IEnumerable<GridRect> Cells(DesktopGrid grid,int count){
        var search=Prepare(grid.Columns,grid.Rows,[new(0,0,1,1)],grid.Placements.Values,null);if(search is null)yield break;
        if(search.Small(MaximumExpandedPairs)){
            foreach(var band in search.Sweep(search.Bounds))
                for(long y=band.Top;y<=band.Bottom&&count>0;y++)
                    for(long? x=band.X.First(0);x is {} cx&&count>0;x=band.X.First(cx+1)){
                        yield return new((int)cx,(int)y,1,1);count--;
                    }
        }else{
            long row=search.Bounds.Top,column=search.Bounds.Left;
            while(count>0&&(search.First(row,row,column)??search.First(row+1)) is {} p){
                yield return new(p.X,p.Y,1,1);count--;row=p.Y;column=(long)p.X+1;
            }
        }
    }
}
