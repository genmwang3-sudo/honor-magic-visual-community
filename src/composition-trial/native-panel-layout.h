#pragma once
#include "native-panel-icons.h"
#include "native-panel-type.h"
// Reference pixels are mapped to half a DIP. This is layout only: all material
// fills, permission tokens and device operations remain owned by the host.
namespace NativePanelLayout {
inline constexpr float ActionGap=6,NetworkFooter=60,BluetoothFooter=96;
inline constexpr float ReferenceRadius=14.f;
// Outer nesting and inner text padding are separate layout responsibilities.
// Existing wider panel gutters stay intact; compact edit/icon controls keep 8/4.
inline constexpr float NestedGutter=12,TextPadding=12,TextVertical=4,CompactPadding=8,NestedGap=8;
inline D2D1_RECT_F Content(D2D1_RECT_F r,float horizontal=TextPadding,float vertical=TextVertical){
    horizontal=std::clamp(horizontal,0.f,std::max(0.f,(r.right-r.left)/2));
    vertical=std::clamp(vertical,0.f,std::max(0.f,(r.bottom-r.top)/2));
    return {r.left+horizontal,r.top+vertical,r.right-horizontal,r.bottom-vertical};
}
// A leading icon is a sibling of the content panel, never part of its fill or
// hit area. Reserve the shared gutter before applying the panel's text padding.
inline D2D1_RECT_F AfterLeading(D2D1_RECT_F frame,D2D1_RECT_F leading){
    if(leading.right>leading.left)frame.left=std::min(frame.right,std::max(frame.left,leading.right+NestedGap));
    return frame;
}
// A row reserves semantic slots before measuring text. Slot presence follows
// metadata, not asynchronous bitmap readiness. Empty slots reclaim their space.
inline D2D1_RECT_F RowContent(D2D1_RECT_F frame,D2D1_RECT_F leading={},D2D1_RECT_F trailing={},float trailingGap=NestedGap){
    auto content=AfterLeading(Content(frame),leading);
    if(trailing.right>trailing.left)content.right=std::min(content.right,trailing.left-std::max(0.f,trailingGap));
    content.right=std::max(content.left,content.right);return content;
}
// A row owns its surface/hit frame. Prose and the trailing switch share one
// inner lane; the optional second line reclaims the width below the switch.
struct ToggleRowSlots{D2D1_RECT_F content{},label{},detail{},toggle{};};
inline ToggleRowSlots ToggleRow(D2D1_RECT_F frame,bool detail=false,float padding=TextPadding,float vertical=TextVertical,float switchWidth=40,float switchHeight=20){
    ToggleRowSlots r;r.content=Content(frame,padding,vertical);auto c=r.content;
    float h=std::max(0.f,c.bottom-c.top),line=detail?std::min(26.f,h/2):h;
    float tw=std::min(std::max(0.f,switchWidth),std::max(0.f,c.right-c.left)),th=std::min(std::max(0.f,switchHeight),line);
    r.toggle={c.right-tw,c.top+(line-th)/2,c.right,c.top+(line+th)/2};
    r.label={c.left,c.top,std::max(c.left,r.toggle.left-NestedGap),c.top+line};
    r.detail={c.left,c.top+line,c.right,c.bottom};return r;
}
// Compact header placement is distinct from a full settings row. Its existing
// capsule remains 38x22; the frame now owns the label and its padding as well.
inline D2D1_RECT_F HeaderToggle(float width){
    // Match the calendar sheet's minimum control inset, including the hit frame.
    constexpr float minInset=14,frameWidth=80;
    return {std::max(18.f,width-minInset-frameWidth),21,width-minInset,59};
}
inline ToggleRowSlots HeaderToggleContent(float width){return ToggleRow(HeaderToggle(width),false,CompactPadding,TextVertical,38,22);}
inline D2D1_RECT_F HeaderValue(float width){return {18,12,std::max(18.f,HeaderToggle(width).left-NestedGap),72};}
inline constexpr float NotificationIconSize=40;
// Anchor both margins to the painted material, not its transparent HWND gutter.
// Music and Control Center share the same square header action and hit bounds.
inline D2D1_RECT_F HeaderAction(D2D1_RECT_F material){
    constexpr float inset=8,size=36;
    return {material.right-inset-size,material.top+inset,material.right-inset,material.top+inset+size};
}
inline constexpr float KeyboardTop=58,KeyboardFooter=58,KeyboardBand=54;
inline constexpr int KeyboardPage=6;
inline float KeyboardHeight(unsigned count){return KeyboardTop+KeyboardFooter+std::min<unsigned>(count,KeyboardPage)*KeyboardBand;}
inline int KeyboardVisibleRows(float height){return std::clamp(static_cast<int>((height-KeyboardTop-KeyboardFooter)/KeyboardBand),1,KeyboardPage);}
inline bool Reference(std::wstring const &kind){return kind==L"@magic/calendar-popup"||kind==L"@magic/user-menu"||kind==L"@magic/keyboard-selector"||kind==L"@magic/bluetooth-popup"||kind==L"@magic/network-popup"||kind==L"@magic/media-popup"||kind==L"@magic/quick-settings"||kind==L"@magic/notifications"||kind==L"@magic/system-tray"||kind==L"@magic/ai-web";}
inline constexpr float TrayImage=24,TrayPinSize=11,TrayListBand=36,TrayGridBand=54,TrayTop=56,TrayBottom=18;
inline int TrayColumns(float width,bool list){return list?1:std::clamp(static_cast<int>(std::floor((width-44)/54.f)),1,5);}
inline D2D1_RECT_F TrayIcon(D2D1_RECT_F r,bool list){float size=TrayImage,x=list?r.left+4:(r.left+r.right-size)/2,y=list?(r.top+r.bottom-size)/2:r.top+4;return {x,y,x+size,y+size};}
inline D2D1_RECT_F TrayLabel(D2D1_RECT_F r){return {r.left+36,r.top,r.right-22,r.bottom};}
inline D2D1_RECT_F TrayPin(D2D1_RECT_F r,bool list){float y=list?(r.top+r.bottom-TrayPinSize)/2:r.bottom-TrayPinSize-2;return {r.right-TrayPinSize-2,y,r.right-2,y+TrayPinSize};}
inline float TrayHeight(int count,float width,bool list){int columns=TrayColumns(width,list);return TrayTop+TrayBottom+std::ceil(count/static_cast<float>(columns))*(list?TrayListBand:TrayGridBand)-4;}
inline float TrayWidth(bool list){return list?244.f:318.f;}
}
