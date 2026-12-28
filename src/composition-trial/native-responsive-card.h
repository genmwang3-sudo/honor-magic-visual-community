#pragma once
#include "native-card-layout.h"

namespace NativeResponsive {
using namespace NativeCardLayout;
// Content units, after the common RenderContent/Point transform. Interaction
// bounds never depend on a font or the current number of tasks.
struct ListPlan{D2D1_RECT_F title,action,body;bool overview=false;};
inline ListPlan List(float w,float h){
    auto bands=Divide(w,h,36,0,w<128?7.f:Gutter,10);
    if(h<96&&w>=168&&h>=40){
        float t=(h-32)/2;
        return {{10,t,52,t+32},{54,t,86,t+32},{90,t,w-10,t+32}};
    }
    auto head=bands.header;
    auto action=Clamp({head.right-32,head.top+2,head.right,head.bottom-2},head);
    auto title=Clamp({head.left,head.top,action.left-3,head.bottom},head);
    return {title,action,Height(bands.body)>=32?bands.body:D2D1_RECT_F{}};
}
inline ListPlan Todo(float w,float h,bool singleColumn){
    auto plan=List(w,h);
    if(!singleColumn&&Width(plan.body)>=128)return plan;
    if(h>=108){
        float x=w/2;
        return {{6,10,w-6,38},{x-16,h-42,x+16,h-10},{6,40,w-6,h-44},true};
    }
    float t=std::max(0.f,(h-32)/2);
    return {{6,t,44,t+32},{w-40,t,w-8,t+32},{46,t,w-42,t+32},true};
}
struct Heading{D2D1_RECT_F count,title;};
inline Heading FitHeading(D2D1_RECT_F lane,float label,float number){
    if(Width(lane)<label+number+6)return {{},lane};
    return {{lane.left,lane.top,lane.left+number,lane.bottom},
            {lane.left+number+6,lane.top,lane.right,lane.bottom}};
}
struct Placeholder{D2D1_RECT_F icon,title,hint;};
inline Placeholder Empty(float w,float h,float label,float detail){
    bool title=w>=label+20&&h>=78;
    bool hint=title&&w>=detail+32&&h>=124;
    float side=std::max(0.f,std::min({28.f,w-12,h-12}));
    float y=(h-side-(title?26:0)-(hint?22:0))/2;
    return {{(w-side)/2,y,(w+side)/2,y+side},
        title?D2D1_RECT_F{10,y+side+4,w-10,y+side+26}:D2D1_RECT_F{},
        hint?D2D1_RECT_F{16,y+side+26,w-16,y+side+48}:D2D1_RECT_F{}};
}
}
