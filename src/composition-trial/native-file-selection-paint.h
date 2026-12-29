#pragma once
#include "native-contour.h"

namespace NativeFileSelection {
inline constexpr float Radius=9.5f;
inline constexpr int FadeMs=320;
inline D2D1_COLOR_F Film(bool selected){return D2D1::ColorF(0xf9fdff,selected?.28f:.12f);}
inline void PaintOutline(ID2D1DeviceContext *c,D2D1_RECT_F r,float radius){
    NativeContour::Draw(c,r,radius,NativeContour::Kind::DesktopFile);
}
inline void Paint(ID2D1DeviceContext *canvas,D2D1_RECT_F bounds,float radius,bool selected,bool hovered,bool focused)
{
    bool outlined=selected||focused;
    if(!outlined&&!hovered)return;
    com_ptr<ID2D1SolidColorBrush> brush;
    check_hresult(canvas->CreateSolidColorBrush(Film(outlined),brush.put()));
    NativeCornerGeometry::FillRounded(canvas,D2D1::RoundedRect(bounds,radius,radius),brush.get());
    if(outlined)PaintOutline(canvas,bounds,radius);
}
}
