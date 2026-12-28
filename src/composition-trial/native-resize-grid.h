#pragma once

namespace NativeFolderResize {
inline bool SameSize(Place a,Place b){return a.w==b.w&&a.h==b.h;}
inline std::vector<Place> Sizes(Board const &board,std::wstring const &key,Place fixed,bool drawer,int limit=128){
    std::vector<Place> sizes;
    if(fixed.x<0||fixed.y<0||fixed.x>=board.gridColumns||fixed.y>=board.gridRows)return sizes;
    // 128 is the desktop grid contract, not an independent folder cap. An
    // anchored rectangle can only grow until the nearest obstacle in its rows.
    int width=std::min(limit,board.gridColumns-fixed.x),height=std::min(limit,board.gridRows-fixed.y);
    for(int rows=1;rows<=height;++rows){
        for(auto const &[other,r]:board.positions){
            if(other==key||r.x+r.w<=fixed.x||r.y+r.h<=fixed.y||r.y>=fixed.y+rows)continue;
            width=std::min(width,std::max(0,r.x-fixed.x));
        }
        if(width==0)break;
        for(int columns=1;columns<=width;++columns){
            if(columns*rows==1||(drawer&&columns%2))continue;
            sizes.push_back({fixed.x,fixed.y,columns,rows});
        }
    }
    return sizes;
}
inline Place Closest(std::vector<Place> const &sizes,Place original,Place current,float dx,float dy,float sx,float sy){
    auto distance=[&](Place p){float x=(p.w-original.w)*sx-dx,y=(p.h-original.h)*sy-dy;return x*x+y*y;};
    Place best=current;
    float score=distance(current);
    for(auto candidate:sizes)if(float next=distance(candidate);next<score){
        best=candidate;score=next;
    }
    float hysteresis=.08f*std::min(sx,sy);
    return std::sqrt(score)+hysteresis<std::sqrt(distance(current))?best:current;
}
inline void Restrict(std::vector<Place> &sizes,std::vector<Place> const &allowed){
    std::erase_if(sizes,[&](Place p){
        return std::none_of(allowed.begin(),allowed.end(),[&](Place q){return SameSize(p,q);});
    });
}
}
