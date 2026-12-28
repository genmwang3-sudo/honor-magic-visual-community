#pragma once
#include "native-panel-layout.h"
namespace NativeNotificationLayout {
inline constexpr float Header=58,Footer=62,Empty=96,Gap=8;
inline float Drawer(bool open,bool schedule){return open?152.f+(schedule?96.f:0.f):0.f;}
inline bool DrawerRow(std::wstring const&id){return id==L"notification-settings"||id.starts_with(L"quiet-")&&id!=L"quiet-settings";}
inline bool TimeField(std::wstring const&id){return id.starts_with(L"quiet-")&&(id.ends_with(L":hour")||id.ends_with(L":minute"));}
struct FooterSlots{D2D1_RECT_F manual,windows,arrow;};
inline FooterSlots FooterBounds(float left,float right,float top,float text){
    right=std::max(left,right);float width=right-left,arrow=std::min(38.f,width),gap=std::min(8.f,std::max(0.f,(width-arrow)/2));
    float manual=std::min({width*.34f,text+34,std::max(0.f,width-arrow-2*gap)}),a=std::min(right,left+manual+gap),b=std::max(a,right-arrow-gap);
    return {{left,top,left+manual,top+38},{a,top,b,top+38},{right-arrow,top,right,top+38}};
}
inline D2D1_RECT_F ClockField(float x,float right,float y,int slot){
    static constexpr float edge[][2]={{0,22},{25,55},{58,80},{91,113},{116,146},{149,171}};
    float scale=std::clamp((right-x)/171.f,0.f,1.f);return {x+edge[slot][0]*scale,y+4,x+edge[slot][1]*scale,y+28};
}
struct Slots {D2D1_RECT_F icon{},time{},action{},title{},body{};float contentTop=32;bool stacked=false;};
inline Slots Notice(D2D1_RECT_F frame,bool icon,bool time,bool action,D2D1_RECT_F preview={}){
    Slots s;auto inner=NativePanelLayout::Content(frame);float right=inner.right;
    if(icon)s.icon={inner.left,frame.top+8,inner.left+18,frame.top+26};
    float end=right;
    if(action){s.action={std::max(inner.left,end-24),frame.top+4,end,frame.top+28};end=std::max(inner.left,s.action.left-4);}
    if(time){s.time={std::max(inner.left,end-44),frame.top+6,end,frame.top+28};end=std::max(inner.left,s.time.left-Gap);}
    auto trailing=(time||action)?D2D1::RectF(end+Gap,frame.top,right,frame.top+28):D2D1_RECT_F{};
    s.title=NativePanelLayout::RowContent({frame.left,frame.top+2,frame.right,frame.top+30},s.icon,trailing);
    // Keep a readable app identity on narrow cards; move only time/actions down.
    if((time||action)&&s.title.right-s.title.left<NativePanelType::Body*6){
        s.stacked=true;s.contentTop=56;s.title=NativePanelLayout::RowContent({frame.left,frame.top+2,frame.right,frame.top+30},s.icon);
        if(time){s.time.top+=26;s.time.bottom+=26;}if(action){s.action.top+=26;s.action.bottom+=26;}
    }
    auto thumb=preview.right>preview.left?preview:D2D1_RECT_F{};
    // The leading app icon occupies the header only; text reclaims its column.
    s.body=NativePanelLayout::RowContent({frame.left,frame.top+s.contentTop,frame.right,frame.bottom},{},thumb);
    return s;
}
struct Hold {
    std::wstring id;ULONGLONG next=0;bool owned=false;
    void Begin(std::wstring key,ULONGLONG now){id=std::move(key);next=now+420;owned=true;}
    bool Due(ULONGLONG now){if(id.empty()||now<next)return false;next=now+60;return true;}
    void Stop(bool release=false){id.clear();next=0;if(release)owned=false;}
};
}
