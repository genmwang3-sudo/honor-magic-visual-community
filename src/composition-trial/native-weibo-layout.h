#pragma once
#include "native-card-layout.h"

namespace NativeWeiboCard {
using Rect=D2D1_RECT_F;
struct Plan{
    Rect heading{},refresh{},more{},body{};
    int capacity=0,columns=1;
    bool overview=false;
    float step=31,height=31;
    Rect Row(int i)const{
        int rows=std::max(1,capacity/columns);
        float y=body.top+(i%rows)*step;
        if(columns==2){
            float mid=(body.left+body.right)/2;
            return i<rows?Rect{body.left,y,mid-8,y+height}:Rect{mid+8,y,body.right,y+height};
        }
        return {body.left,y,body.right,y+height};
    }
    int Target(float x,float y,int entries)const{
        auto contains=[&](Rect r){return x>=r.left&&x<r.right&&y>=r.top&&y<r.bottom;};
        if(contains(refresh))return -2;
        if(contains(more))return -3;
        if(!contains(body))return -1;
        int i=static_cast<int>((y-body.top)/step);
        if(i>=capacity/columns)return -1;
        if(columns==2&&x>=(body.left+body.right)/2)i+=capacity/2;
        return i<std::min(capacity,entries)&&contains(Row(i))?i:-1;
    }
};
inline Plan Layout(float w,float h,bool singleColumn=false){
    Plan p;
    if(w<100||h<26)return p;
    bool compact=h<135;
    float margin=w<190?10.f:20.f;
    float top=compact?std::min(6.f,(h-26)/2):14.f;
    float bottom=std::min(h,top+(compact?26.f:30.f));
    p.refresh={w-margin-26,top,w-margin,bottom};
    p.more=compact?Rect{p.refresh.left-58,top,p.refresh.left-4,bottom}:Rect{margin,h-36,w-margin,h};
    p.heading={margin,top,(compact?p.more.left:p.refresh.left)-4,bottom};
    if(p.heading.right<=margin)return {};
    float y=bottom+(compact?2:7);
    p.body={margin,y,w-margin,std::max(y,h-(compact?5.f:36.f))};
    if(singleColumn||w<190){p.overview=true;return p;}
    float room=NativeCardLayout::Height(p.body);
    if(room<19)return p;
    p.capacity=std::max(1,static_cast<int>(std::floor((room-(compact?0:17))/31)));
    p.height=std::min(31.f,room);
    if(p.capacity>1)p.step=std::max(31.f,(room-32)/(p.capacity-1));
    // Keep enough space per topic for rank, text and heat. Read down each lane.
    if(NativeCardLayout::Width(p.body)>=540){p.columns=2;p.capacity*=2;}
    return p;
}
struct Lanes{Rect rank{},word{},heat{},badge{};};
inline Lanes Split(Rect row,float number,float heat,bool badge){
    Lanes r;
    auto left=row.left,right=row.right;
    // Give the topic priority. Keep rank if the title still has useful space.
    if(right-left>=number+55){
        r.rank={left,row.top,left+number,row.bottom};left+=number+6;
    }
    if(badge&&right-left>=110&&row.bottom-row.top>=22){
        float y=(row.top+row.bottom)/2;
        r.badge={right-20,y-10,right,y+10};right-=26;
    }
    if(right-left>=heat+110){
        r.heat={right-heat,row.top,right,row.bottom};right-=8+heat;
    }
    r.word={left,row.top,right,row.bottom};
    return r;
}
}
