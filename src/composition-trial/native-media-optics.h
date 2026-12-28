#pragma once
#include "native-media-artwork.h"
struct NativeMusicOptics {float blur,veil,saturation;};
inline constexpr std::array<NativeMusicOptics,3> NativeMusicPresets{{{1.5f,.38f,1.16f},{0,.22f,1.20f},{4,.46f,1.12f}}};
inline unsigned NativeMusicPreset(Tile const &tile){auto key=Str(tile.card.GetNamedObject(L"settings",JsonObject{}),L"coverAppearance");return key==L"ultra"?1:key==L"mist"?2:0;}
inline bool NativeMusicDark(App const &app){return app.mediaArtwork&&app.mediaArtworkLuma>=0?app.mediaArtworkLuma<142:Preview70Theme::systemDark;}
inline void NativeMusicInk(App const &app,NativePaint &p){p.theme.dark=NativeMusicDark(app);p.theme.card=true;p.theme.cardInk=NativeCardSurface::Ink(L"system.media",p.theme.dark);}
struct NativeMusicInkScope {NativePaint &paint;Preview70Theme original;NativeMusicInkScope(App const &app,NativePaint &p):paint(p),original(p.theme){NativeMusicInk(app,p);}~NativeMusicInkScope(){paint.theme=original;}};
inline com_ptr<ID2D1Bitmap1> NativeMusicFiltered(ID2D1DeviceContext *c,ID2D1Bitmap1 *source,NativeMusicOptics optics){
    if(!source)return {};
    com_ptr<ID2D1Effect> saturation,blur,contrast;
    check_hresult(c->CreateEffect(CLSID_D2D1Saturation,saturation.put()));saturation->SetInput(0,source);check_hresult(saturation->SetValue(D2D1_SATURATION_PROP_SATURATION,optics.saturation));
    ID2D1Effect *last=saturation.get();
    if(optics.blur>0){check_hresult(c->CreateEffect(CLSID_D2D1GaussianBlur,blur.put()));blur->SetInputEffect(0,last);check_hresult(blur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION,optics.blur));check_hresult(blur->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE,D2D1_BORDER_MODE_HARD));last=blur.get();}
    check_hresult(c->CreateEffect(CLSID_D2D1ColorMatrix,contrast.put()));contrast->SetInputEffect(0,last);
    D2D1_MATRIX_5X4_F matrix{1.03f,0,0,0,0,1.03f,0,0,0,0,1.03f,0,0,0,0,1,-.015f,-.015f,-.015f,0};
    check_hresult(contrast->SetValue(D2D1_COLORMATRIX_PROP_COLOR_MATRIX,matrix));check_hresult(contrast->SetValue(D2D1_COLORMATRIX_PROP_CLAMP_OUTPUT,TRUE));
    auto size=source->GetPixelSize();auto properties=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
    com_ptr<ID2D1Bitmap1> result;check_hresult(c->CreateBitmap(size,nullptr,0,properties,result.put()));c->SetTarget(result.get());c->SetDpi(96,96);c->BeginDraw();c->Clear(D2D1::ColorF(0,0));c->DrawImage(contrast.get());check_hresult(c->EndDraw());c->SetTarget(nullptr);return result;
}
inline void ResetNativeMusicOptics(App &app){
    app.mediaOptics={};app.mediaOpticsBytes=0;app.mediaOpticsPrepared=0;
}
inline void PrepareNativeMusicVariant(App &app,unsigned index){
    unsigned bit=1u<<index;
    // A failed effect falls back to the base, without retrying every paint.
    if(app.mediaOpticsPrepared&bit)return;
    app.mediaOpticsPrepared|=bit;
    com_ptr<ID2D1DeviceContext> context;
    if(FAILED(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,context.put())))return;
    try{
        app.mediaOptics[index]=NativeMusicFiltered(context.get(),app.mediaArtwork.get(),NativeMusicPresets[index]);
        if(app.mediaOptics[index])app.mediaOpticsBytes+=app.mediaArtworkBytes;
    }catch(hresult_error const &){app.mediaOptics[index]=nullptr;}
}
inline void PrepareNativeMusicOptics(App &app){
    if(!app.mediaArtwork||NativeLowPower(app.model))return;
    // Prepare all configured monitors before drawing. Size and DPI never enter this key.
    for(auto const &board:app.model.boards)for(auto const &tile:board.tiles)
        if(tile.card&&Str(tile.card,L"type")==L"system.media")PrepareNativeMusicVariant(app,NativeMusicPreset(tile));
}
inline void PaintNativeCoverBitmap(NativePaint &p,ID2D1Bitmap1 *bitmap,float w,float h,NativeMusicOptics optics,bool dark);
inline void PaintNativeMusicCover(Window &window,NativePaint &p,Tile const &tile,float w,float h){
    auto &app=window.app;if(!app.mediaArtwork)return;
    unsigned index=NativeMusicPreset(tile);auto optics=NativeMusicPresets[index];
    bool low=NativeLowPower(app.model);
    if(!low)PrepareNativeMusicVariant(app,index); // Picker or newly selected preset.
    auto bitmap=!low&&app.mediaOptics[index]?app.mediaOptics[index]:app.mediaArtwork;
    PaintNativeCoverBitmap(p,bitmap.get(),w,h,optics,NativeMusicDark(app));
}
inline void PaintNativeCoverBitmap(NativePaint &p,ID2D1Bitmap1 *bitmap,float w,float h,NativeMusicOptics optics,bool dark){
    auto size=bitmap->GetSize();float zoom=std::max(w/size.width,h/size.height)*(1+optics.blur*.012f),bw=size.width*zoom,bh=size.height*zoom;
    p.c->DrawBitmap(bitmap,{(w-bw)/2,(h-bh)/2,(w+bw)/2,(h+bh)/2},1,D2D1_INTERPOLATION_MODE_LINEAR);
    auto color=D2D1::ColorF(dark?0x0c101a:0xffffff);float v=optics.veil;
    auto gradient=[&](std::vector<D2D1_GRADIENT_STOP> const &stops,D2D1_POINT_2F from,D2D1_POINT_2F to){com_ptr<ID2D1GradientStopCollection> colors;check_hresult(p.c->CreateGradientStopCollection(stops.data(),static_cast<UINT>(stops.size()),colors.put()));com_ptr<ID2D1LinearGradientBrush> brush;check_hresult(p.c->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(from,to),colors.get(),brush.put()));p.c->FillRectangle(NativeContour::Padded({0,0,w,h}),brush.get());};
    auto alpha=[&](float a){auto ink=color;ink.a=a;return ink;};
    gradient({{0,alpha(std::min(.88f,v*1.36f))},{.48f,alpha(std::min(.76f,v*.74f))},{1,alpha(std::min(.62f,v*.37f))}},{0,0},{w,h*.32f});
    gradient({{0,alpha(0)},{.48f,alpha(0)},{1,alpha(std::min(.68f,v*.62f))}},{0,0},{0,h});
}
// Only shared by the two synchronous paints of one transition. Each slot
// always has the same face, size, alignment, DPI and wrapping. The clock can
// advance between paints and change both the time and the source lane width.
struct NativeMusicLine {
    com_ptr<IDWriteTextLayout> layout;
    std::wstring text;
    float width=0,height=0;
};
struct NativeMusicTransitionText {
    NativeMusicLine source,time,title,artist;
    float advance=0;
};
inline void NativeMusicText(NativePaint &p,App const &app,Tile const &tile,std::wstring const &text,D2D1_RECT_F bounds,float font,int weight=400,int lines=1,DWRITE_TEXT_ALIGNMENT align=DWRITE_TEXT_ALIGNMENT_LEADING,bool muted=false,NativeMusicLine *reuse=nullptr){
    float width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;
    bool hit=reuse&&reuse->layout&&reuse->text==text&&reuse->width==width&&reuse->height==height;
    auto layout=hit?reuse->layout:p.CardTextLayout(text,bounds,font,weight,align,0,lines>1,lines,lines>1);
    if(!layout)return;
    if(reuse&&!hit)*reuse={layout,text,width,height};
    auto origin=lines>1?D2D1::Point2F(bounds.left,bounds.top):p.CardTextOrigin(layout.get(),bounds);auto ink=muted?p.theme.MaterialMuted():p.theme.Ink();if(muted&&app.mediaArtwork)ink.a=.84f;
    if(app.mediaArtwork){auto halo=D2D1::ColorF(p.theme.dark?0x000000:0xffffff,NativeMusicPreset(tile)==1?.55f:.28f);for(auto offset:{D2D1::Point2F(-.65f,.35f),D2D1::Point2F(.65f,.7f)})p.c->DrawTextLayout({origin.x+offset.x,origin.y+offset.y},layout.get(),p.Color(halo),D2D1_DRAW_TEXT_OPTIONS_CLIP);}
    p.c->DrawTextLayout(origin,layout.get(),p.Color(ink),D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
