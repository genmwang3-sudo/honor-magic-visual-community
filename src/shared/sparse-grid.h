#pragma once
#include <algorithm>
#include <array>
#include <queue>
#include <cstdint>
#include <limits>
#include <optional>
#include <set>
#include <tuple>
#include <vector>

// Search forbidden anchor rectangles without materializing empty grid area.
// Pair expansion and temporary coverage buffers have fixed memory budgets.
namespace MagicSparseGrid {
using Edge=std::int64_t;
struct Rect {Edge x,y,w,h;};
struct Point {int x,y;};
struct Block {Edge left,top,right,bottom;auto operator<=>(Block const &)const=default;};
struct Event {Edge y,left,right;int delta;};
class Intervals {
    std::vector<Edge> cuts;
    std::vector<int> cover;
    std::vector<unsigned char> free;
    void Add(size_t n,size_t l,size_t r,size_t from,size_t to,int delta){
        if(from<=l&&r<=to)cover[n]+=delta;
        else{auto m=l+(r-l)/2;if(from<=m)Add(n*2,l,m,from,to,delta);if(to>m)Add(n*2+1,m+1,r,from,to,delta);}
        free[n]=cover[n]==0&&(l==r||free[n*2]||free[n*2+1]);
    }
    std::optional<Edge> Search(size_t n,size_t l,size_t r,Edge value,bool reverse)const{
        if(!free[n]||(reverse?cuts[l]>value:cuts[r+1]-1<value))return {};
        if(l==r)return reverse?std::min(value,cuts[r+1]-1):std::max(value,cuts[l]);
        auto m=l+(r-l)/2;
        auto first=reverse?Search(n*2+1,m+1,r,value,true):Search(n*2,l,m,value,false);
        return first?first:reverse?Search(n*2,l,m,value,true):Search(n*2+1,m+1,r,value,false);
    }
public:
    explicit Intervals(std::vector<Edge> values):cuts(std::move(values)),cover(cuts.size()*4,0),free(cuts.size()*4,1){}
    void Add(Edge left,Edge right,int delta){Add(1,0,cuts.size()-2,
        static_cast<size_t>(std::lower_bound(cuts.begin(),cuts.end(),left)-cuts.begin()),
        static_cast<size_t>(std::lower_bound(cuts.begin(),cuts.end(),right+1)-cuts.begin()-1),delta);}
    bool Any()const{return free[1]!=0;}
    std::optional<Edge> First(Edge from)const{return Search(1,0,cuts.size()-2,from,false);}
    std::optional<Edge> Last(Edge to)const{return Search(1,0,cuts.size()-2,to,true);}
};
inline std::vector<Rect> Compact(std::vector<Rect> members){
    std::sort(members.begin(),members.end(),[](auto a,auto b){return std::tie(a.y,a.h,a.x)<std::tie(b.y,b.h,b.x);});
    std::vector<Rect> horizontal,result;
    for(auto r:members){if(!horizontal.empty()&&horizontal.back().y==r.y&&horizontal.back().h==r.h&&horizontal.back().x+horizontal.back().w==r.x)horizontal.back().w+=r.w;else horizontal.push_back(r);}
    std::sort(horizontal.begin(),horizontal.end(),[](auto a,auto b){return std::tie(a.x,a.w,a.y)<std::tie(b.x,b.w,b.y);});
    for(auto r:horizontal){if(!result.empty()&&result.back().x==r.x&&result.back().w==r.w&&result.back().y+result.back().h==r.y)result.back().h+=r.h;else result.push_back(r);}
    return result;
}
struct Distance {
    std::uint64_t low=0;unsigned high=0;
    auto operator<=>(Distance const &)const=default;
};
inline Distance Squared(Edge dx,Edge dy){
    auto x=static_cast<std::uint64_t>(dx<0?-dx:dx),y=static_cast<std::uint64_t>(dy<0?-dy:dy);
    auto a=x*x,b=y*y,sum=a+b;return {sum,sum<a?1u:0u};
}
inline bool Less(Distance a,Distance b){return a.high<b.high||(a.high==b.high&&a.low<b.low);}
inline bool Equal(Distance a,Distance b){return a.high==b.high&&a.low==b.low;}
// A small sweep remains faster for ordinary drags. The threshold bounds pair
// expansion, not grid dimensions or the number of persisted objects.
inline constexpr size_t MaximumExpandedPairs=8192;
struct SearchStats {
    size_t memberRects=0,occupiedRects=0,expandedPairs=0,peakPendingRegions=0,peakRayIntervals=0;
    std::uint64_t visitedRegions=0,collisionQueries=0,obstacleTests=0,rasterRegions=0,rasterPairVisits=0,rasterCells=0;
    bool streamed=false;
};
class Search {
    std::vector<Rect> members,occupied;
    std::vector<Edge> prefixRight;
    SearchStats *stats;
    bool indexY=false;
public:
    Block bounds;
    Search(std::vector<Rect> moving,std::vector<Rect> obstacles,Block limits,SearchStats *diagnostics)
        :members(Compact(std::move(moving))),occupied(Compact(std::move(obstacles))),stats(diagnostics),bounds(limits){
        std::sort(members.begin(),members.end(),[](auto a,auto b){
            auto distance=[](auto r){return std::max(std::abs(r.x),std::abs(r.y));};
            auto da=distance(a),db=distance(b);return da!=db?da<db:std::tie(a.y,a.x)<std::tie(b.y,b.x);
        });
        if(!occupied.empty()){
            auto [minX,maxX]=std::minmax_element(occupied.begin(),occupied.end(),[](auto a,auto b){return a.x<b.x;});
            auto [minY,maxY]=std::minmax_element(occupied.begin(),occupied.end(),[](auto a,auto b){return a.y<b.y;});
            indexY=maxY->y-minY->y>maxX->x-minX->x;
        }
        std::sort(occupied.begin(),occupied.end(),[&](auto a,auto b){return indexY?a.y<b.y:a.x<b.x;});
        Edge right=std::numeric_limits<Edge>::min();
        for(auto o:occupied){right=std::max(right,indexY?o.y+o.h:o.x+o.w);prefixRight.push_back(right);}
        if(stats){stats->memberRects=members.size();stats->occupiedRects=occupied.size();}
    }
    bool Small(size_t budget)const{return occupied.empty()||members.size()<=budget/occupied.size();}
    std::optional<Block> Collision(Edge x,Edge y)const{
        if(stats)++stats->collisionQueries;
        for(auto m:members){
            Edge px=x+m.x,py=y+m.y;
            auto first=static_cast<size_t>(std::upper_bound(prefixRight.begin(),prefixRight.end(),indexY?py:px)-prefixRight.begin());
            for(size_t i=first;i<occupied.size()&&(indexY?occupied[i].y<py+m.h:occupied[i].x<px+m.w);++i){
                auto o=occupied[i];if(stats)++stats->obstacleTests;
                if(px>=o.x+o.w||px+m.w<=o.x||py>=o.y+o.h||py+m.h<=o.y)continue;
                return Block{std::max(bounds.left,o.x-m.x-m.w+1),std::max(bounds.top,o.y-m.y-m.h+1),
                    std::min(bounds.right,o.x+o.w-m.x-1),std::min(bounds.bottom,o.y+o.h-m.y-1)};
            }
        }
        return {};
    }
    bool Fits(Edge x,Edge y)const{return x>=bounds.left&&x<=bounds.right&&y>=bounds.top&&y<=bounds.bottom&&!Collision(x,y);}
    std::optional<Point> Stream(int x,int y,bool nearest)const{
        if(stats)stats->streamed=true;
        std::optional<Point> result;
        auto lower=[&](Block r){return Point{static_cast<int>(nearest?std::clamp(static_cast<Edge>(x),r.left,r.right):r.left),
            static_cast<int>(nearest?std::clamp(static_cast<Edge>(y),r.top,r.bottom):r.top)};};
        auto before=[&](Point a,Point b){
            if(nearest){auto da=Squared(static_cast<Edge>(a.x)-x,static_cast<Edge>(a.y)-y),db=Squared(static_cast<Edge>(b.x)-x,static_cast<Edge>(b.y)-y);
                if(!Equal(da,db))return Less(da,db);}
            return std::tie(a.y,a.x)<std::tie(b.y,b.x);
        };
        // One-dimensional union merge is a k-way stream of sorted forbidden
        // intervals, with at most one pending interval per compact member. Each
        // member/obstacle pair is visited at most once per ray: O(MN log M)
        // worst-case work and O(M+N) memory, independent of empty grid area.
        if(bounds.left==bounds.right||bounds.top==bounds.bottom){
            bool horizontal=bounds.top==bounds.bottom;
            Edge lo=horizontal?bounds.left:bounds.top,hi=horizontal?bounds.right:bounds.bottom;
            Edge origin=nearest?std::clamp(static_cast<Edge>(horizontal?x:y),lo,hi):lo;
            struct Item {Edge left,right;size_t member;};
            auto axis=[&](Rect r,int direction){Edge start=horizontal?r.x:r.y,length=horizontal?r.w:r.h;return direction>0?start:-start-length+1;};
            auto length=[&](Rect r){return horizontal?r.w:r.h;};
            auto ray=[&](int direction)->std::optional<Point>{
                Edge at=origin*direction,limit=direction>0?hi:-lo;
                std::vector<size_t> order(occupied.size()),cursor(members.size());
                for(size_t i=0;i<order.size();++i)order[i]=i;
                std::sort(order.begin(),order.end(),[&](auto a,auto b){return axis(occupied[a],direction)<axis(occupied[b],direction);});
                std::vector<Edge> ends;Edge end=std::numeric_limits<Edge>::min();
                for(auto i:order){end=std::max(end,axis(occupied[i],direction)+length(occupied[i]));ends.push_back(end);}
                auto next=[&](size_t member)->std::optional<Item>{
                    auto m=members[member];Edge start=axis(m,direction),fixed=(horizontal?bounds.top+m.y:bounds.left+m.x),fixedLength=horizontal?m.h:m.w;
                    for(auto &i=cursor[member];i<order.size();){
                        auto o=occupied[order[i++]];if(stats)++stats->obstacleTests;
                        Edge ofixed=horizontal?o.y:o.x,olen=horizontal?o.h:o.w;
                        Edge right=axis(o,direction)+length(o)-start-1;
                        if(fixed<ofixed+olen&&fixed+fixedLength>ofixed&&right>=origin*direction)
                            return Item{axis(o,direction)-start-length(m)+1,right,member};
                    }
                    return {};
                };
                auto compare=[](Item a,Item b){return a.left>b.left;};
                std::priority_queue<Item,std::vector<Item>,decltype(compare)> heap(compare);
                for(size_t m=0;m<members.size();++m){
                    cursor[m]=static_cast<size_t>(std::upper_bound(ends.begin(),ends.end(),origin*direction+axis(members[m],direction))-ends.begin());
                    if(auto item=next(m))heap.push(*item);
                }
                while(at<=limit){
                    if(stats)stats->peakRayIntervals=std::max(stats->peakRayIntervals,heap.size());
                    if(heap.empty()||heap.top().left>at){Edge value=at*direction;return Point{static_cast<int>(horizontal?value:bounds.left),static_cast<int>(horizontal?bounds.top:value)};}
                    auto item=heap.top();heap.pop();if(stats)++stats->visitedRegions;
                    at=std::max(at,item.right+1);
                    if(at>limit)return {};
                    if(auto itemNext=next(item.member))heap.push(*itemNext);
                }
                return {};
            };
            if(nearest)result=ray(-1);
            if(auto p=ray(1);p&&(!result||before(*p,*result)))result=p;
            return result;
        }
        // At most 64 binary splits across two Int32 axes can be pending.
        // Closest-point lower bounds prune whole regions once a nearer legal
        // anchor is known. Rectangles are tested on demand, never materialized.
        std::array<Block,128> pending{};std::array<std::uint64_t,64> raster{};size_t size=1;pending[0]=bounds;
        while(size){
            if(stats)stats->peakPendingRegions=std::max(stats->peakPendingRegions,size);
            auto region=pending[--size];auto p=lower(region);
            if(result&&!before(p,*result))continue;
            if(stats)++stats->visitedRegions;
            auto collision=Collision(p.x,p.y);
            if(!collision){result=p;continue;}
            auto b=*collision;
            if(b.left<=region.left&&b.right>=region.right&&b.top<=region.top&&b.bottom>=region.bottom)continue;
            // A fixed 512-byte exact mask handles dense fragmented regions.
            // Stop as soon as all cells are covered, before visiting every pair.
            if(region.right-region.left<64&&region.bottom-region.top<64){
                auto width=static_cast<unsigned>(region.right-region.left+1),height=static_cast<unsigned>(region.bottom-region.top+1);
                std::uint64_t full=width==64?~std::uint64_t{0}:(std::uint64_t{1}<<width)-1;
                raster.fill(0);unsigned fullRows=0;
                if(stats){++stats->rasterRegions;stats->rasterCells+=width*height;}
                for(auto m:members){
                    Edge px=region.left+m.x,py=region.top+m.y,pr=region.right+m.x+m.w,pb=region.bottom+m.y+m.h;
                    auto first=static_cast<size_t>(std::upper_bound(prefixRight.begin(),prefixRight.end(),indexY?py:px)-prefixRight.begin());
                    for(size_t i=first;i<occupied.size()&&(indexY?occupied[i].y<pb:occupied[i].x<pr);++i){
                        auto o=occupied[i];if(stats)++stats->obstacleTests;
                        Edge x1=std::max(region.left,o.x-m.x-m.w+1),x2=std::min(region.right,o.x+o.w-m.x-1),
                            y1=std::max(region.top,o.y-m.y-m.h+1),y2=std::min(region.bottom,o.y+o.h-m.y-1);
                        if(x1>x2||y1>y2)continue;if(stats)++stats->rasterPairVisits;
                        unsigned length=static_cast<unsigned>(x2-x1+1);
                        std::uint64_t mask=(length==64?~std::uint64_t{0}:(std::uint64_t{1}<<length)-1)<<static_cast<unsigned>(x1-region.left);
                        for(Edge row=y1-region.top;row<=y2-region.top;++row){
                            auto &bits=raster[static_cast<size_t>(row)];if(bits==full)continue;bits|=mask;
                            if(bits==full&&++fullRows==height)break;
                        }
                        if(fullRows==height)break;
                    }
                    if(fullRows==height)break;
                }
                if(fullRows<height)for(unsigned row=0;row<height;++row){
                    std::optional<Edge> rowX;
                    for(unsigned column=0;column<width;++column)if(!(raster[row]&(std::uint64_t{1}<<column))){
                        Edge px=region.left+column;
                        if(!rowX||(nearest&&std::abs(px-x)<std::abs(*rowX-x)))rowX=px;
                    }
                    if(rowX){Point candidate{static_cast<int>(*rowX),static_cast<int>(region.top+row)};if(!result||before(candidate,*result))result=candidate;}
                }
                continue;
            }
            bool vertical=b.left<=region.left&&b.right>=region.right;
            bool horizontal=b.top<=region.top&&b.bottom>=region.bottom;
            bool splitX=region.left<region.right&&!vertical&&(horizontal||region.right-region.left>=region.bottom-region.top);
            auto a=region,c=region;
            if(splitX){Edge mid=region.left+(region.right-region.left)/2;a.right=mid;c.left=mid+1;}
            else{Edge mid=region.top+(region.bottom-region.top)/2;a.bottom=mid;c.top=mid+1;}
            if(before(lower(c),lower(a)))std::swap(a,c);
            pending[size++]=c;pending[size++]=a;
        }
        return result;
    }
    std::optional<Point> Sweep(int x,int y,bool nearest)const{
        std::set<Block> blocks;
        for(auto o:occupied)for(auto m:members){
            if(stats)++stats->expandedPairs;
            Block b{std::max(bounds.left,o.x-m.x-m.w+1),std::max(bounds.top,o.y-m.y-m.h+1),std::min(bounds.right,o.x+o.w-m.x-1),std::min(bounds.bottom,o.y+o.h-m.y-1)};
            if(b.left<=b.right&&b.top<=b.bottom)blocks.insert(b);
        }
        std::vector<Edge> cuts{bounds.left,bounds.right+1};std::vector<Event> events{{bounds.top,bounds.left,bounds.right,0},{bounds.bottom+1,bounds.left,bounds.right,0}};
        for(auto b:blocks){cuts.push_back(b.left);cuts.push_back(b.right+1);events.push_back({b.top,b.left,b.right,1});events.push_back({b.bottom+1,b.left,b.right,-1});}
        std::sort(cuts.begin(),cuts.end());cuts.erase(std::unique(cuts.begin(),cuts.end()),cuts.end());
        std::sort(events.begin(),events.end(),[](auto a,auto b){return a.y<b.y;});Intervals intervals(std::move(cuts));
        std::optional<Point> result;Distance best{std::numeric_limits<std::uint64_t>::max(),2};
        for(size_t at=0;at<events.size();){
            Edge bandTop=events[at].y;
            do{auto e=events[at++];if(e.delta)intervals.Add(e.left,e.right,e.delta);}while(at<events.size()&&events[at].y==bandTop);
            if(at==events.size()||bandTop>bounds.bottom||!intervals.Any())continue;
            if(!nearest){auto px=intervals.First(bounds.left);return Point{static_cast<int>(*px),static_cast<int>(bandTop)};}
            Edge py=std::clamp(static_cast<Edge>(y),bandTop,std::min(bounds.bottom,events[at].y-1));
            for(auto px:{intervals.Last(x),intervals.First(x)})if(px){
                auto next=Squared(*px-x,py-y);
                if(Less(next,best)||(Equal(next,best)&&(!result||py<result->y||(py==result->y&&*px<result->x)))){best=next;result=Point{static_cast<int>(*px),static_cast<int>(py)};}
            }
        }
        return result;
    }
};
inline std::optional<Point> Find(int columns,int rows,std::vector<Rect> members,std::vector<Rect> const &occupied,int x=0,int y=0,bool nearest=false,
    SearchStats *stats=nullptr,size_t pairBudget=MaximumExpandedPairs){
    if(stats)*stats={};
    if(columns<1||rows<1||members.empty())return {};
    Edge left=INT32_MIN,top=INT32_MIN,right=INT32_MAX,bottom=INT32_MAX;
    for(auto r:members){if(r.w<1||r.h<1)return {};left=std::max(left,-r.x);top=std::max(top,-r.y);right=std::min(right,static_cast<Edge>(columns)-r.x-r.w);bottom=std::min(bottom,static_cast<Edge>(rows)-r.y-r.h);}
    if(left>right||top>bottom)return {};
    Search search(std::move(members),occupied,{left,top,right,bottom},stats);
    if(nearest){
        if(search.Fits(x,y))return Point{x,y};
        for(auto offset:std::array<Point,8>{{{0,-1},{-1,0},{1,0},{0,1},{-1,-1},{1,-1},{-1,1},{1,1}}}){
            Edge px=static_cast<Edge>(x)+offset.x,py=static_cast<Edge>(y)+offset.y;
            if(search.Fits(px,py))return Point{static_cast<int>(px),static_cast<int>(py)};
        }
    }else if(search.Fits(left,top))return Point{static_cast<int>(left),static_cast<int>(top)};
    return search.Small(std::min(pairBudget,MaximumExpandedPairs))?search.Sweep(x,y,nearest):search.Stream(x,y,nearest);
}
}
