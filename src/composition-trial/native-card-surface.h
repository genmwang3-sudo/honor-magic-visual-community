#pragma once
#include "native-surface-shadow.h"
namespace NativeCardSurface {
inline unsigned Ink(std::wstring const &type,bool dark){if(type==L"system.media"||type==L"system.honor-service")return dark?0xdce9f8:0x0e1f33;if(type==L"system.handoff")return dark?0xf8fafc:0x131313;if(type==L"system.todo")return dark?0xf7f5f2:0x26201b;if(type==L"system.week")return dark?0xf1f3f7:0x1b1b1b;return dark?0xffffff:0x1c1d21;}
inline D2D1_COLOR_F Background(bool dark){return D2D1::ColorF(dark?0x262830:0xfafbfe);}
inline float Radius(NativePaint const &p,float width){return p.cardRadius>=0?p.cardRadius:NativeCardGeometry::ContentRadius(width);}
inline bool Glass(Window const &window,Tile const &tile,NativeCardRenderPurpose purpose){
    return purpose==NativeCardRenderPurpose::Desktop&&NativeLiquidGlass::Active(window.app.graphics)&&
           window.cardBackdrops.contains(tile.key);
}
inline void Fill(NativePaint &p,D2D1_RECT_F rect,bool glass=false){
    p.theme.liquidCard=glass&&p.theme.liquid;
    auto base=glass?p.theme.Material(NativeMaterial::Card,true):Background(p.theme.dark);
    p.c->FillRectangle(NativeContour::Padded(rect),p.Color(base));
}
inline void Border(NativePaint &p,D2D1_RECT_F rect,float radius){
    NativeContour::InsetBand(p.c,rect,radius,radius/12,
        p.Color(NativeContour::Band(NativeContour::Kind::Surface,p.theme.dark)));
}
inline void Paint(NativePaint &p,float width,float height,bool lowPower,bool glass=false){
    float radius=Radius(p,width);
    NativeSurfaceShadow::Card(p,width,height,radius,lowPower);
    D2D1_RECT_F rect{0,0,width,height};
    NativeContour::RoundedLayer edge(p.graphics,p.c,rect,radius);
    Fill(p,rect,glass);
    Border(p,rect,radius);
}
}
