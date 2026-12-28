#pragma once
// One small immutable hollow mask, shared by D2D's nine-slice paint and the
// compositor's resize frame. No full-panel blur texture or shadow under glass.
namespace NativePanelShadow {
inline constexpr size_t CacheLimit=2*1024*1024;
inline constexpr size_t CacheEntries=16;
enum class Style {Panel,Folder,Lifted};
inline constexpr float Spread(Style style){
    switch(style){
        case Style::Lifted:return 24.f;
        case Style::Folder:return 20.f;
        default:return 9.f;
    }
}
inline float Falloff(float distance,bool dark,Style style){
    float spread=Spread(style);
    if(distance<0||distance>=spread)return 0;
    float sigma=spread*.36f,tail=std::exp(-.5f*spread*spread/(sigma*sigma));
    float opacity=style==Style::Lifted?.24f:dark?.18f:style==Style::Folder?.10f:.08f;
    return opacity*(std::exp(-.5f*distance*distance/(sigma*sigma))-tail)/(1-tail);
}
inline float Distance(float x,float y,float half,float pad,float radius){
    float center=half+.5f,extent=center-pad;
    float dx=std::abs(x-center)-(extent-radius),dy=std::abs(y-center)-(extent-radius);
    return std::hypot(std::max(0.f,dx),std::max(0.f,dy))+std::min(0.f,std::max(dx,dy))-radius;
}
struct Atlas {
    float radius=0,scale=1;int pad=0,half=0,side=0;
    double smoothing=0;
    Style style=Style::Panel;
    Atlas(float corner,float density,Style shadow=Style::Panel,double smooth=NativeCornerPolicy::Smoothing()):smoothing(NativeContinuousCorners::Smoothing(smooth)),style(shadow){
        radius=std::round(std::clamp(corner,0.f,64.f)*64)/64;
        scale=std::round(std::clamp(density,.5f,8.f)*64)/64;
        // Only the soft shadow atlas is density-limited; the content/edge mask
        // remains native-resolution. Insets compensate when composition scales it.
        scale=std::min(scale,float(252/(radius*(1+smoothing)+Spread(style))));
        pad=static_cast<int>(std::ceil(Spread(style)*scale))+1;half=static_cast<int>(std::ceil(pad+radius*(1+smoothing)*scale));side=2*half+1;
    }
    size_t Bytes()const{return static_cast<size_t>(side)*side*4;}
    auto Key(bool dark)const{return std::tuple{static_cast<int>(radius*64),static_cast<int>(std::lround(scale*65536)),dark,static_cast<int>(style),smoothing};}
    std::vector<uint8_t> Pixels(bool dark)const{
        std::vector<uint8_t> pixels(Bytes());
        auto corner=NativeContinuousCorners::Corner(radius*scale,smoothing);
        auto distance=[&](float px,float py){
            double center=half+.5,extent=center-pad,u=extent-std::abs(px-center),v=extent-std::abs(py-center);
            if(NativeContinuousCorners::Contains(corner,2*extent,2*extent,u,v))return 0.f;
            return float(corner.ExteriorDistance(u,v));
        };
        // The atlas and the four AA sample positions are exactly symmetric.
        // Solve one quadrant and mirror bytes; do not solve the same curve four
        // times at high DPI. This runs only on a bounded cache miss.
        for(int y=0;y<=half;++y)for(int x=0;x<=half;++x){float alpha=0;
            for(float dy:{.25f,.75f})for(float dx:{.25f,.75f}){
                // Falloff(0) is nonzero, but the entire actual shape is hollow.
                float delta=distance(x+dx,y+dy);if(delta>0)alpha+=Falloff(delta/scale,dark,style);
            }
            alpha/=4;
            uint32_t color=uint32_t(static_cast<uint8_t>(std::round(alpha*255)))<<24;
            if(style==Style::Folder&&!dark){
                color|=uint32_t(static_cast<uint8_t>(std::round(98*alpha)))|
                    uint32_t(static_cast<uint8_t>(std::round(56*alpha)))<<8|
                    uint32_t(static_cast<uint8_t>(std::round(26*alpha)))<<16;
            }
            for(int py:{y,side-1-y})for(int px:{x,side-1-x})memcpy(pixels.data()+(static_cast<size_t>(py)*side+px)*4,&color,4);
        }return pixels;
    }
};
inline ID2D1Bitmap1 *Mask(Graphics &g,ID2D1DeviceContext *c,Atlas const &atlas,bool dark){
    size_t bytes=atlas.Bytes();if(bytes>CacheLimit||atlas.side>512)return nullptr;
    auto key=atlas.Key(dark);if(auto i=g.panelShadowMasks.find(key);i!=g.panelShadowMasks.end()){i->second.age=++g.panelShadowMaskAge;return i->second.bitmap.get();}
    while(!g.panelShadowMasks.empty()&&(g.panelShadowMasks.size()>=CacheEntries||g.panelShadowMaskBytes+bytes>CacheLimit)){
        auto oldest=std::min_element(g.panelShadowMasks.begin(),g.panelShadowMasks.end(),[](auto const&a,auto const&b){return a.second.age<b.second.age;});g.panelShadowMaskBytes-=oldest->second.bytes;g.panelShadowMasks.erase(oldest);
    }
    auto pixels=atlas.Pixels(dark);Graphics::PanelShadowMask item;item.bytes=bytes;item.age=++g.panelShadowMaskAge;
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
    check_hresult(c->CreateBitmap(D2D1::SizeU(atlas.side,atlas.side),pixels.data(),atlas.side*4,&props,item.bitmap.put()));
    auto result=item.bitmap.get();g.panelShadowMaskBytes+=bytes;g.panelShadowMasks.emplace(key,std::move(item));return result;
}
inline float Density(ID2D1DeviceContext *c){float dpi=96,unused=96;c->GetDpi(&dpi,&unused);D2D1_MATRIX_3X2_F m;c->GetTransform(&m);return dpi/96*std::max(std::hypot(m._11,m._12),std::hypot(m._21,m._22));}
inline void Paint(Graphics &g,ID2D1DeviceContext *c,D2D1_RECT_F r,float radius,bool dark,Style style=Style::Panel){
    if(r.right<=r.left||r.bottom<=r.top)return;
    auto contour=NativeContinuousCorners::Measure(r.right-r.left,r.bottom-r.top,radius,NativeCornerPolicy::Smoothing());
    Atlas atlas{float(contour.radius),Density(c),style,contour.smoothing};auto bitmap=Mask(g,c,atlas,dark);if(!bitmap)return;
    float pad=atlas.pad/atlas.scale,corner=(atlas.half-atlas.pad)/atlas.scale;
    float sx[]{0.f,static_cast<float>(atlas.half),static_cast<float>(atlas.half+1),static_cast<float>(atlas.side)},
          dx[]{r.left-pad,r.left+corner,r.right-corner,r.right+pad},dy[]{r.top-pad,r.top+corner,r.bottom-corner,r.bottom+pad};
    for(int y=0;y<3;++y)for(int x=0;x<3;++x){if(x==1&&y==1)continue;auto source=D2D1::RectF(sx[x],sx[y],sx[x+1],sx[y+1]),dest=D2D1::RectF(dx[x],dy[y],dx[x+1],dy[y+1]);if(dest.right>dest.left&&dest.bottom>dest.top)c->DrawBitmap(bitmap,dest,1,D2D1_INTERPOLATION_MODE_LINEAR,source);}
}
}
struct NativePanelShadowVisual {
    SpriteVisual visual{nullptr};CompositionDrawingSurface surface{nullptr};size_t bytes=0;
    float gutter=0;
    float2 Bounds(float2 body)const{return {body.x+gutter,body.y+gutter};}
    void Release(){if(visual){visual.StopAnimation(L"Size");if(visual.Parent())visual.Parent().Children().Remove(visual);visual.Brush(nullptr);}visual=nullptr;surface=nullptr;bytes=0;gutter=0;}
    bool Create(Graphics &g,ContainerVisual const &parent,float2 body,float radius,float scale,bool dark,size_t budget,
        NativePanelShadow::Style style=NativePanelShadow::Style::Panel){
        Release();auto contour=NativeContinuousCorners::Measure(body.x/scale,body.y/scale,radius,NativeCornerPolicy::Smoothing());
        NativePanelShadow::Atlas atlas{radius,scale,style,contour.smoothing};if(atlas.Bytes()>budget||atlas.side>512)return false;
        surface=g.composition.CreateDrawingSurface({static_cast<float>(atlas.side),static_cast<float>(atlas.side)},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
        auto interop=surface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> dc;POINT offset{};check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),dc.put_void(),&offset));bool ended=false;
        try{dc->SetDpi(96,96);dc->SetTransform(D2D1::Matrix3x2F::Translation(static_cast<float>(offset.x),static_cast<float>(offset.y)));dc->Clear(D2D1::ColorF(0,0));
            auto bitmap=NativePanelShadow::Mask(g,dc.get(),atlas,dark);if(!bitmap){interop->EndDraw();Release();return false;}
            dc->DrawBitmap(bitmap,D2D1::RectF(0,0,static_cast<float>(atlas.side),static_cast<float>(atlas.side)));auto hr=interop->EndDraw();ended=true;check_hresult(hr);
        }catch(...){if(!ended)interop->EndDraw();Release();throw;}
        auto c=g.compositor;
        auto source=c.CreateSurfaceBrush(surface);source.Stretch(CompositionStretch::Fill);
        auto grid=c.CreateNineGridBrush();grid.Source(source);
        grid.SetInsets(static_cast<float>(atlas.half));grid.SetInsetScales(scale/atlas.scale);grid.IsCenterHollow(true);
        float pad=static_cast<float>(atlas.pad)*scale/atlas.scale;gutter=2*pad;
        visual=c.CreateSpriteVisual();visual.Brush(grid);visual.Offset({-pad,-pad,0});
        // Give the shadow valid bounds before publication. The morph drives
        // its size with the same keyframes as the material and outline.
        visual.Size(Bounds(body));
        parent.Children().InsertAtBottom(visual);bytes=atlas.Bytes();return true;
    }
};
