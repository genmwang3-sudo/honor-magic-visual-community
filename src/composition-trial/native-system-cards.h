#pragma once
#include "native-encodeck-layout.h"
#include "native-todo-card.h"
#include "native-activity-cards.h"

inline std::wstring ActivityAction(Model const &model,Tile const &tile,D2D1_RECT_F bounds,float x,float y){
    if(!tile.card)return {};
    auto type=Str(tile.card,L"type");
    if(!NativeActivity::Handles(type))return {};
    auto size=NativeCardGeometry::RenderContent(tile,bounds);
    auto point=NativeCardGeometry::Point(tile,bounds,x,y);
    NativeActivity::Layout layout(size.x,size.y,type,model.activity.Get(type,tile.card));
    return layout.Hit(type,point.x,point.y);
}
inline unsigned ActivityResizeAxes(Model const &model,Tile const &tile,D2D1_RECT_F r,float x,float y){
    unsigned axes=NativeActivityData::ResizeAxes(x-r.left,y-r.top,r.right-r.left,r.bottom-r.top);
    if(!axes||Str(tile.card,L"type")==NativeActivity::Countdown)return axes;
    return ActivityAction(model,tile,r,x,y).empty()?axes:0;
}
#include "native-week-card.h"
#include "native-honor-service-card.h"
#include "native-media-card.h"
#include "native-countdown-artwork.h"
#include "native-handoff-card.h"
#include "native-bilibili-card.h"
#include "native-weibo-card.h"
#include "native-start-search-paint.h"
// New preset views share the desktop surface and a single decoded clipboard texture.
inline void RestoreClipboardTexture(App &app)
{
    app.clipboardBitmap=nullptr;
    auto &bytes=app.clipboardImageBytes;
    if(bytes.empty()||!app.graphics.wic)return;
    // WIC borrows the compressed file only while the decoder and converter are alive.
    com_ptr<IWICStream> stream;check_hresult(app.graphics.wic->CreateStream(stream.put()));
    check_hresult(stream->InitializeFromMemory(bytes.data(),static_cast<DWORD>(bytes.size())));
    com_ptr<IWICBitmapDecoder> decoder;com_ptr<IWICBitmapFrameDecode> frame;
    check_hresult(app.graphics.wic->CreateDecoderFromStream(stream.get(),nullptr,WICDecodeMetadataCacheOnLoad,decoder.put()));check_hresult(decoder->GetFrame(0,frame.put()));
    UINT w=0,h=0;check_hresult(frame->GetSize(&w,&h));if(!w||!h||w>752||h>368)return;
    com_ptr<IWICFormatConverter> converter;check_hresult(app.graphics.wic->CreateFormatConverter(converter.put()));check_hresult(converter->Initialize(frame.get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
    com_ptr<ID2D1DeviceContext> context;check_hresult(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,context.put()));check_hresult(context->CreateBitmapFromWicBitmap(converter.get(),nullptr,app.clipboardBitmap.put()));
}
inline void LoadClipboardTexture(App &app,JsonObject const &data)
{
    app.clipboardBitmap=nullptr;
    std::vector<BYTE>{}.swap(app.clipboardImageBytes);
    if(!Bool(data,L"available"))return;
    auto field=data.TryLookup(L"png");
    if(!field||field.ValueType()!=JsonValueType::String)return;
    auto png=field.GetString();
    DWORD length=0;
    if(png.empty()||!CryptStringToBinaryW(png.c_str(),png.size(),CRYPT_STRING_BASE64,nullptr,&length,nullptr,nullptr)||!length||length>512*1024)return;
    std::vector<BYTE> bytes(length);
    if(!CryptStringToBinaryW(png.c_str(),png.size(),CRYPT_STRING_BASE64,bytes.data(),&length,nullptr,nullptr))return;
    // Keep the file for startup/device recovery, never a second UTF-16 Base64 copy.
    bytes.resize(length);
    app.clipboardImageBytes=std::move(bytes);
    RestoreClipboardTexture(app);
}
#include "native-weather-card.h"
inline bool PaintPresetCard(Window &window,ID2D1DeviceContext *c,Tile const &tile,D2D1_RECT_F rect,NativeCardRenderPurpose purpose=NativeCardRenderPurpose::Desktop)
{
    auto type=Str(tile.card,L"type");if(type!=L"system.weather"&&type!=L"system.clipboard-image"&&type!=L"system.encodeck"&&type!=L"system.handoff"&&type!=L"system.media"&&type!=L"system.honor-service"&&type!=L"system.todo"&&type!=L"system.week"&&type!=L"system.weibo"&&type!=L"system.bilibili"&&type!=NativeStartSearchCard::Type&&!NativeActivity::Handles(type))return false;
    auto size=NativeCardGeometry::RenderContent(tile,rect);float w=size.x,h=size.y;
    float scale=(rect.right-rect.left)/w;
    D2D1_MATRIX_3X2_F old;c->GetTransform(&old);c->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale)*D2D1::Matrix3x2F::Translation(rect.left,rect.top)*old);
    const float radius=NativeCardGeometry::Radius(rect.right-rect.left,static_cast<float>(Num(tile.card,L"columns",2)))/scale;
    NativePaint p(c,window.app.graphics,Preview70Theme::systemDark);p.theme.card=true;p.theme.cardInk=NativeCardSurface::Ink(type,p.theme.dark);
    p.cardRadius=radius;
    p.textFloor=purpose!=NativeCardRenderPurpose::Preview?NativeCardType::ReadabilityFloor(window.RootUnit()):0.f;
    auto ink=p.theme.Ink(),muted=p.theme.MaterialMuted();
    NativeSurfaceShadow::Card(p,w,h,radius,NativeLowPower(window.app.model));
    D2D1_RECT_F plate{0,0,w,h};
    NativeContour::RoundedLayer edge(p.graphics,c,plate,radius);
    NativeCardSurface::Fill(p,plate,NativeCardSurface::Glass(window,tile,purpose));
    auto text=[&](std::wstring const &s,D2D1_RECT_F r,float size=12.5f,bool dim=false,bool center=false){p.Text(s,r,size,dim?muted:ink,400,center?DWRITE_TEXT_ALIGNMENT_CENTER:DWRITE_TEXT_ALIGNMENT_LEADING,0,true);};
    if(purpose==NativeCardRenderPurpose::Desktop&&window.cardContentMotion.root&&window.cardContentMotion.key==tile.key){}
    else if(NativeActivity::Handles(type)){
        bool preview=purpose==NativeCardRenderPurpose::Preview;
        auto &icons=window.app.usageIcons;
        if(!preview&&type==NativeActivity::Usage&&!icons)icons=std::make_shared<Preview70Icons>();
        bool covered=!preview&&type==NativeActivity::Countdown&&PaintCountdownArtwork(window,p,tile,w,h);
        NativeActivity::Paint(p,type,preview?JsonObject{nullptr}:window.app.model.activity.Get(type,tile.card),w,h,preview,icons.get(),covered);
    }
    else if(type==L"system.weibo"){NativeWeiboCard::Paint(window,p,tile,w,h);}
    else if(type==L"system.bilibili"){
        if(purpose!=NativeCardRenderPurpose::Desktop||!window.cardContentMotion.root||window.cardContentMotion.key!=tile.key)
            PaintNativeBilibili(window,p,tile,w,h);
    }
    else if(type==NativeStartSearchCard::Type){PaintNativeStartSearch(window,p,tile,w,h,purpose);}
    else if(type==L"system.handoff"){PaintNativeHandoff(window,p,tile,w,h);}
    else if(type==L"system.media"){PaintNativeMedia(window,p,tile,w,h,purpose!=NativeCardRenderPurpose::Detached);}
    else if(type==L"system.honor-service"){PaintNativeHonorService(window,p,tile,w,h);}
    else if(type==L"system.todo"){PaintNativeTodo(p,NativeTodoData(window,tile),w,h,window.todoScrolls[tile.key],Num(tile.card,L"columns")==1);}
    else if(type==L"system.week"){PaintNativeWeek(window,p,tile,w,h);}
    else if(type==L"system.clipboard-image"){
        if(auto bitmap=window.app.clipboardBitmap){
            c->FillRectangle(NativeContour::Padded(plate),p.Color(D2D1::ColorF(0x202020)));
            auto size=bitmap->GetSize();float zoom=std::max(w/size.width,h/size.height),bw=size.width*zoom,bh=size.height*zoom;
            c->DrawBitmap(bitmap.get(),{(w-bw)/2,(h-bh)/2,(w+bw)/2,(h+bh)/2},1,D2D1_INTERPOLATION_MODE_LINEAR);
        }else{
            auto title=L"还没有图片",hint=L"截一张图，它会自己贴上来";
            auto plan=NativeResponsive::Empty(w,h,NativeCardRunWidth(p,title,22,12),NativeCardRunWidth(p,hint,22,10.5f));
            if(w>64&&h>64)p.EmptyFrame({8,8,w-8,h-8},muted);
            if(NativeCardLayout::Present(plan.icon))p.Icon(L"image",plan.icon,muted);
            if(NativeCardLayout::Present(plan.title))NativeCardText(p,title,plan.title,12,400,DWRITE_TEXT_ALIGNMENT_CENTER,&ink);
            if(NativeCardLayout::Present(plan.hint))NativeCardText(p,hint,plan.hint,10.5f,400,DWRITE_TEXT_ALIGNMENT_CENTER,&muted);
        }
    }else if(type==L"system.encodeck"){PaintNativeEnco(window,p,tile,w,h,purpose==NativeCardRenderPurpose::Desktop);
    }else PaintNativeWeather(window,p,tile,w,h);
    NativeCardSurface::Border(p,plate,radius);
    edge.Close();
    c->SetTransform(old);return true;
}
