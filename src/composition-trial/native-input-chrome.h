#pragma once
#include "native-appearance.h"

namespace NativeInputChrome {
inline D2D1_COLOR_F Fill(bool dark,bool focused)
{
    return D2D1::ColorF(!dark&&focused?0xffffff:0x000000,
        dark?(focused?.42f:.28f):(focused?.34f:.055f));
}

inline void Paint(NativePaint &p,D2D1_RECT_F box,float radius,bool focused)
{
    if(box.right<=box.left||box.bottom<=box.top)return;
    bool dark=p.theme.dark;
    auto fill=Fill(dark,focused);
    const std::array<D2D1_GRADIENT_STOP,4> stops{{
        {0,D2D1::ColorF(fill.r,fill.g,fill.b,focused&&!dark?.20f:fill.a+(dark?.09f:.065f))},
        {.20f,fill},
        {.91f,fill},
        {1,D2D1::ColorF(0xffffff,dark?.045f:.18f)}
    }};
    com_ptr<ID2D1GradientStopCollection> colors;
    com_ptr<ID2D1LinearGradientBrush> shading;
    check_hresult(p.c->CreateGradientStopCollection(stops.data(),static_cast<UINT32>(stops.size()),
        D2D1_GAMMA_2_2,D2D1_EXTEND_MODE_CLAMP,colors.put()));
    check_hresult(p.c->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({box.left,box.top},{box.left,box.bottom}),colors.get(),shading.put()));
    NativeCornerGeometry::FillRounded(p.c,D2D1::RoundedRect(box,radius,radius),shading.get());
    if(focused){
        NativeCornerGeometry::StrokeRounded(p.c,NativeContour::Inset(box,radius,1.5f),p.Color(p.theme.Accent(dark?.22f:.18f)),2);
        NativeCornerGeometry::StrokeRounded(p.c,NativeContour::Inset(box,radius,.55f),p.Color(p.theme.Accent(dark?.72f:.65f)),1.1f);
    }else NativeCornerGeometry::StrokeRounded(p.c,NativeContour::Inset(box,radius,.5f),
        p.Color(D2D1::ColorF(dark?0xffffff:0x000000,.08f)),1);
}

inline COLORREF Matte(bool dark){return dark?RGB(33,35,39):RGB(220,222,226);}

inline void Layer(HWND host,bool dark)
{
    if(!SetLayeredWindowAttributes(host,Matte(dark),255,LWA_COLORKEY)){
        auto style=GetWindowLongPtrW(host,GWL_EXSTYLE);
        SetWindowLongPtrW(host,GWL_EXSTYLE,style&~WS_EX_LAYERED);
    }
}

inline HBRUSH EditBrush(HDC dc,bool dark)
{
    auto matte=Matte(dark);
    SetDCBrushColor(dc,matte);
    SetBkColor(dc,matte);
    SetBkMode(dc,OPAQUE);
    auto ink=Preview70Theme{dark}.Ink();
    SetTextColor(dc,RGB(static_cast<BYTE>(ink.r*255),static_cast<BYTE>(ink.g*255),static_cast<BYTE>(ink.b*255)));
    return static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
}

inline void Erase(HWND window,HDC dc,bool dark)
{
    RECT r{};
    GetClientRect(window,&r);
    FillRect(dc,&r,EditBrush(dc,dark));
}

// An EDIT without nonclient borders starts its line at the top of the client
// rect. Center that line in the taller field using the actual GDI font metrics.
inline int LineHeight(HWND edit)
{
    HDC dc=GetDC(edit);
    if(!dc)return 0;
    auto font=reinterpret_cast<HFONT>(SendMessageW(edit,WM_GETFONT,0,0));
    auto original=font?SelectObject(dc,font):nullptr;
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc,&metrics);
    if(original)SelectObject(dc,original);
    ReleaseDC(edit,dc);
    return metrics.tmHeight;
}

inline void ForwardMouse(HWND edit,UINT message,WPARAM keys,POINT point)
{
    ScreenToClient(edit,&point);
    RECT area{};
    GetClientRect(edit,&area);
    point.y=std::clamp(point.y,0L,std::max(0L,area.bottom-1));
    // Transparent parts of the native edit are hit-tested on the owner. Keep
    // caret, drag-selection and the context menu on the same real EDIT HWND.
    SendMessageW(edit,message,keys,MAKELPARAM(point.x,point.y));
}
}
