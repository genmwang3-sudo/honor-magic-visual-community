#pragma once
#include <algorithm>
#include <cmath>
#include <d2d1.h>
// Geometry-only, allocation-free card layout. Frames are local content bounds,
// not HWND or grid bounds; render and input consume the same bands and cells.
namespace NativeCardLayout {
inline constexpr float Gutter=14,Gap=8,SmallGap=4,Row=28;
struct Minimum{float width,height;};
struct Bands{D2D1_RECT_F frame{},header{},body{},footer{};};
inline float Width(D2D1_RECT_F r){return std::max(0.f,r.right-r.left);}
inline float Height(D2D1_RECT_F r){return std::max(0.f,r.bottom-r.top);}
inline bool Present(D2D1_RECT_F r){return Width(r)>0&&Height(r)>0;}
inline D2D1_RECT_F Clamp(D2D1_RECT_F r,D2D1_RECT_F owner){
    r.left=std::clamp(r.left,owner.left,owner.right);r.right=std::clamp(r.right,r.left,owner.right);
    r.top=std::clamp(r.top,owner.top,owner.bottom);r.bottom=std::clamp(r.bottom,r.top,owner.bottom);return r;
}
inline D2D1_RECT_F Inset(D2D1_RECT_F r,float x,float y){
    x=std::clamp(x,0.f,Width(r)/2);y=std::clamp(y,0.f,Height(r)/2);
    return {r.left+x,r.top+y,r.right-x,r.bottom-y};
}
inline Bands Divide(float width,float height,float headerHeight,float footerHeight,float gutter=Gutter,float vertical=8,float gap=SmallGap){
    Bands result;result.frame=Inset({0,0,std::max(0.f,width),std::max(0.f,height)},gutter,vertical);
    auto f=result.frame;float hh=std::clamp(headerHeight,0.f,Height(f));
    result.header={f.left,f.top,f.right,f.top+hh};
    float footerTop=std::max(result.header.bottom,f.bottom-std::max(0.f,footerHeight));
    result.footer={f.left,footerTop,f.right,f.bottom};
    float start=std::min(footerTop,result.header.bottom+std::max(0.f,gap));
    result.body={f.left,start,f.right,std::max(start,footerTop-std::max(0.f,gap))};return result;
}
inline int Columns(D2D1_RECT_F body,float minimumWidth,int maximum=2,float gap=Gap){
    return std::clamp(static_cast<int>(std::floor((Width(body)+gap)/(std::max(1.f,minimumWidth)+gap))),1,std::max(1,maximum));
}
inline int VisibleRows(D2D1_RECT_F body,float step){return std::max(0,static_cast<int>(std::floor((Height(body)+.001f)/std::max(1.f,step))));}
inline D2D1_RECT_F Cell(D2D1_RECT_F body,int index,int columns,float step,float gap=Gap){
    columns=std::max(1,columns);float width=std::max(0.f,(Width(body)-(columns-1)*gap)/columns);
    float x=body.left+(index%columns)*(width+gap),y=body.top+(index/columns)*step;
    return Clamp({x,y,x+width,y+step},body);
}
inline bool Meets(Minimum minimum,float w,float h){return w>=minimum.width&&h>=minimum.height;}
}
