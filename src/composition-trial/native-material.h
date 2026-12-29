#pragma once
#include <d2d1effects.h>
#include <dwmapi.h>
#pragma comment(lib,"dxguid.lib")
#include <windows.graphics.effects.interop.h>
#include <winrt/Windows.Graphics.Effects.h>
namespace NativeEffectAbi=ABI::Windows::Graphics::Effects;
struct Preview70Effect : implements<Preview70Effect,Windows::Graphics::Effects::IGraphicsEffect,
    Windows::Graphics::Effects::IGraphicsEffectSource,NativeEffectAbi::IGraphicsEffectD2D1Interop>
{
    GUID effect;
    std::vector<Windows::Foundation::IInspectable> properties;
    Windows::Graphics::Effects::IGraphicsEffectSource source{nullptr},other{nullptr};
    hstring name;
    Preview70Effect(GUID id,std::vector<Windows::Foundation::IInspectable> values,
                    Windows::Graphics::Effects::IGraphicsEffectSource input,
                    Windows::Graphics::Effects::IGraphicsEffectSource second=nullptr)
        :effect(id),properties(std::move(values)),source(input),other(second){}
    hstring Name()const{return name;}void Name(hstring const &value){name=value;}
    HRESULT __stdcall GetEffectId(GUID *id)noexcept override{if(!id)return E_POINTER;*id=effect;return S_OK;}
    HRESULT __stdcall GetNamedPropertyMapping(LPCWSTR,UINT*,NativeEffectAbi::GRAPHICS_EFFECT_PROPERTY_MAPPING*)noexcept override{return E_INVALIDARG;}
    HRESULT __stdcall GetPropertyCount(UINT *count)noexcept override{if(!count)return E_POINTER;*count=static_cast<UINT>(properties.size());return S_OK;}
    HRESULT __stdcall GetProperty(UINT i,ABI::Windows::Foundation::IPropertyValue **value)noexcept override
    {if(!value)return E_POINTER;*value=nullptr;if(i>=properties.size())return E_INVALIDARG;properties[i].as<ABI::Windows::Foundation::IPropertyValue>().copy_to(value);return S_OK;}
    HRESULT __stdcall GetSourceCount(UINT *count)noexcept override{if(!count)return E_POINTER;*count=other?2:1;return S_OK;}
    HRESULT __stdcall GetSource(UINT i,NativeEffectAbi::IGraphicsEffectSource **value)noexcept override
    {if(!value)return E_POINTER;*value=nullptr;if(i>1||(i&&!other))return E_INVALIDARG;(i?other:source).as<NativeEffectAbi::IGraphicsEffectSource>().copy_to(value);return S_OK;}
};
namespace NativeGlassMaterial {
struct Recipe {
    unsigned tint;
    float opacity,blur,saturation,brightness,grain;
};

inline constexpr Recipe For(NativeMaterial tier,bool dark,NativeTranslucency level=NativeTranslucency::Medium)
{
    if(level==NativeTranslucency::Low)return {dark?0x1e1e22u:0xfafafcu,1.f,0.f,1.f,1.f,0.f};
    if(level==NativeTranslucency::High){
        Recipe high{dark?0x32343cu:0xf8faffu,dark?.32f:.42f,4.f,
            1.f,1.f,dark?.020f:.014f};
        switch(tier){
        case NativeMaterial::Dock: high.opacity=dark?.27f:.075f;break;
        case NativeMaterial::Panel: high.opacity=dark?.30f:.35f;break;
        case NativeMaterial::Card: high.opacity=dark?.32f:.30f;break;
        case NativeMaterial::Bar: high.opacity=dark?.32f:.38f;break;
        default: break;
        }
        return high;
    }
    if(tier==NativeMaterial::Card)
        return {dark?0x202020u:0xffffffu,dark?.50f:.60f,26.f,1.f,1.f,0.f};

    Recipe value{dark?0x2c2c30u:0xf6f6fau,dark?.56f:.68f,dark?22.f:24.f,
        1.f,1.f,dark?.032f:.022f};
    switch(tier){
    case NativeMaterial::Bar: value.opacity=dark?.56f:.62f;break;
    case NativeMaterial::Panel: value.opacity=dark?.52f:.56f;value.blur=26;break;
    case NativeMaterial::Dock: value.opacity=dark?.48f:.12f;value.blur=18;break;
    default: break;
    }
    return value;
}

// Same color pass for the actual effect and isolated regression renderer.
// Keep the source neutral before tinting. Only high needs extra text headroom.
inline std::array<float,20> ColorMatrix(Recipe const &recipe,NativeMaterial tier,bool dark,NativeTranslucency level){
    bool protectText=level==NativeTranslucency::High&&tier!=NativeMaterial::Dock;
    float gain=protectText?(dark?.40f:.74f):1.f,bias=protectText&&!dark?.20f:0.f;
    float luminance=(gain-recipe.saturation)*recipe.brightness;
    float r=.213f*luminance,green=.715f*luminance,b=.072f*luminance;
    float vibrant=recipe.saturation*recipe.brightness;
    return {r+vibrant,r,r,0,green,green+vibrant,green,0,b,b,b+vibrant,0,0,0,0,1,bias,bias,bias,0};
}

inline float Blur(Graphics const &g,NativeMaterial tier,bool dark,float overrideRadius=0)
{
    if(g.translucency==NativeTranslucency::Medium&&overrideRadius>0)return overrideRadius;
    return For(tier,dark,g.translucency).blur;
}

inline size_t BackdropBytes(float pixelWidth,float pixelHeight,float scale,float blur)
{
    const float halo=6*blur*scale;
    return static_cast<size_t>(std::ceil(pixelWidth+halo))*static_cast<size_t>(std::ceil(pixelHeight+halo))*4;
}

template<typename Estimate>
float FitBlur(float preferred,float floor,size_t budget,Estimate estimate)
{
    if(preferred<=0)return 0;
    const float minimum=std::min(preferred,floor);
    for(float blur=preferred;blur>=minimum;blur-=2)
        if(estimate(blur)<=budget)return blur;
    return 0;
}

inline void PaintGrain(Graphics &g,ID2D1DeviceContext *context,D2D1_ROUNDED_RECT bounds,float strength,bool parentClipped=false)
{
    if(strength<=0)return;
    if(!g.glassGrain){
        // One repeated 16 KiB texture shared by every glass surface in this device.
        constexpr UINT edge=64;
        std::array<uint32_t,edge*edge> pixels{};
        uint32_t state=0x6dc5a641u;
        for(auto &pixel:pixels){
            state=state*1664525u+1013904223u;
            // Approximate the subdued soft-light grain on the pre-tinted surface.
            uint32_t alpha=state>>26;
            pixel=(alpha<<24)|((state&0x800000u)?alpha*0x010101u:0);
        }
        auto properties=D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
        if(FAILED(context->CreateBitmap({edge,edge},pixels.data(),edge*4,&properties,g.glassGrain.put())))return;
    }
    auto wrap=D2D1::BitmapBrushProperties1(D2D1_EXTEND_MODE_WRAP,D2D1_EXTEND_MODE_WRAP,D2D1_INTERPOLATION_MODE_LINEAR);
    auto opacity=D2D1::BrushProperties(strength);
    com_ptr<ID2D1BitmapBrush1> brush;
    if(SUCCEEDED(context->CreateBitmapBrush(g.glassGrain.get(),&wrap,&opacity,brush.put()))){
        if(parentClipped)context->FillRectangle({bounds.rect.left-2,bounds.rect.top-2,bounds.rect.right+2,bounds.rect.bottom+2},brush.get());
        else NativeCornerGeometry::FillRounded(context,bounds,brush.get());
    }
}
}

inline CompositionBrush Preview70Glass(Graphics &g,float scale=1,NativeMaterial tier=NativeMaterial::Card,float blurRadius=0,bool dark=false)
{
    using Windows::Foundation::PropertyValue;
    auto recipe=NativeGlassMaterial::For(tier,dark,g.translucency);
    int radius=static_cast<int>(std::round(NativeGlassMaterial::Blur(g,tier,dark,blurRadius)));
    if(!radius)return nullptr;
    auto key=std::tuple{static_cast<int>(std::lround(scale*96)),tier,g.translucency,dark,radius};
    auto found=g.glassFactories.find(key);
    if(found==g.glassFactories.end()){
        if(g.glassFactories.size()>=16)g.glassFactories.clear();
        auto input=CompositionEffectSourceParameter(L"wallpaper");
        auto blur=make<Preview70Effect>(CLSID_D2D1GaussianBlur,std::vector<Windows::Foundation::IInspectable>{
            PropertyValue::CreateSingle(radius*scale),PropertyValue::CreateUInt32(D2D1_GAUSSIANBLUR_OPTIMIZATION_BALANCED),PropertyValue::CreateUInt32(D2D1_BORDER_MODE_HARD)},input);
        // Medium has an identity color pass. Avoid filtering it a second time.
        Windows::Graphics::Effects::IGraphicsEffect color=blur.as<Windows::Graphics::Effects::IGraphicsEffect>();
        if(g.translucency==NativeTranslucency::High){
            auto matrix=NativeGlassMaterial::ColorMatrix(recipe,tier,dark,g.translucency);
            color=make<Preview70Effect>(CLSID_D2D1ColorMatrix,std::vector<Windows::Foundation::IInspectable>{
                PropertyValue::CreateSingleArray(matrix),
                PropertyValue::CreateUInt32(D2D1_COLORMATRIX_ALPHA_MODE_PREMULTIPLIED),
                PropertyValue::CreateBoolean(true)},blur.as<Windows::Graphics::Effects::IGraphicsEffectSource>());
        }
        found=g.glassFactories.emplace(key,g.compositor.CreateEffectFactory(color)).first;
    }
    auto brush=found->second.CreateBrush();brush.SetSourceParameter(L"wallpaper",g.compositor.CreateHostBackdropBrush());return brush;
}

#include "native-liquid-glass.h"

// Event/draw driven only. No wallpaper capture, new device or frame timer.
inline bool NativeGlassAvailable()
{
    HIGHCONTRASTW high{sizeof(high)};SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(high),&high,0);
    DWORD transparency=1,bytes=sizeof(transparency);
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"EnableTransparency",RRF_RT_REG_DWORD,nullptr,&transparency,&bytes);
    return transparency&&!(high.dwFlags&HCF_HIGHCONTRASTON)&&!GetSystemMetrics(SM_REMOTESESSION);
}
inline void ReleaseNativeGlass(ContainerVisual const &parent,SpriteVisual &visual)
{
    if(visual){parent.Children().Remove(visual);visual.Brush(nullptr);visual=nullptr;}
}
struct NativeGlassState{size_t bytes=0;HRESULT error=S_OK;std::wstring reason;};
inline std::map<HWND,NativeGlassState> &NativeGlassStates(){static std::map<HWND,NativeGlassState> states;return states;}
inline void PrepareNativeGlassWindow(HWND hwnd){
    // Popup kinds with native EDIT children retain redirection. Make their
    // host transparent before sampling; Composition-only tray hosts discard
    // redirection at creation and use the same backdrop opt-in.
    MARGINS frame{-1,-1,-1,-1};check_hresult(DwmExtendFrameIntoClientArea(hwnd,&frame));
    // DWMWA_USE_HOSTBACKDROPBRUSH (17) is Windows 11+ only; tolerate E_INVALIDARG on Windows 10.
    BOOL allow=TRUE;(void)DwmSetWindowAttribute(hwnd,17,&allow,sizeof(allow));
}
// The content surface and blur halo share the existing 8 MiB bound. Long
// functional panels use a shorter viewport with scrolling rather than losing
// their designed material or increasing the allocation limit.
inline float NativeGlassHeightLimit(float width,float scale,NativeMaterial tier,bool dark=false,
                                   NativeTranslucency level=NativeTranslucency::Medium)
{
    if(width<=0||scale<=0)return 0;
    float halo=6*NativeGlassMaterial::For(tier,dark,level).blur*scale;
    return std::max(0.f,std::floor((8*1024*1024.f/4)/(std::ceil(width*scale)+halo)-halo-4)/scale);
}
inline bool SyncNativeGlass(Graphics &g,HWND hwnd,ContainerVisual const &parent,SpriteVisual &visual,
                            D2D1_RECT_F rect,float scale,float radius,NativeMaterial tier,bool enabled,
                            Visual const &below=nullptr,float blurRadius=0,bool dark=false)
{
    auto &state=NativeGlassStates()[hwnd];state.error=S_OK;
    float w=(rect.right-rect.left)*scale,h=(rect.bottom-rect.top)*scale;
    float blur=NativeLiquidGlass::Preferred(g,tier,dark,blurRadius);
    if(enabled&&NativeLiquidGlass::Active(g)&&w>0&&h>0&&scale>0){
        blur=NativeGlassMaterial::FitBlur(blur,1.f,8*1024*1024,
            [&](float b){return NativeLiquidGlass::Estimate(g,w,h,scale,b);});
    }
    bool available=enabled&&blur>0&&NativeGlassAvailable();
    size_t bytes=available&&w>0&&h>0&&scale>0?NativeLiquidGlass::Estimate(g,w,h,scale,blur):0;
    if(!available||!parent||!hwnd||!bytes||bytes>8*1024*1024){
        state.reason=!enabled?L"power-or-hidden":blur==0?L"solid-material":!available?L"system-transparency-or-session":L"surface-budget";state.bytes=0;
        if(parent)ReleaseNativeGlass(parent,visual);return false;
    }
    try{
        auto key=std::to_wstring(static_cast<int>(scale*96))+L":"+std::to_wstring(static_cast<int>(tier));
        if(!visual){
            PrepareNativeGlassWindow(hwnd);
            visual=g.compositor.CreateSpriteVisual();
            visual.BorderMode(CompositionBorderMode::Soft);
            if(below)parent.Children().InsertBelow(visual,below);else parent.Children().InsertAtBottom(visual);
        }
        // A brush bound while its HWND is hidden may not yet have a DWM host.
        // Rebind once after show; normal paint/input keeps the same brush.
        key+=L":"+std::to_wstring(radius)+L":"+std::to_wstring(blur)+L":"+std::to_wstring(dark)+
            L":"+std::to_wstring(static_cast<int>(g.translucency))+L":"+std::to_wstring(IsWindowVisible(hwnd)!=FALSE)+L":"+std::to_wstring(NativeCornerPolicy::Generation());
        if(g.liquid.enabled)key+=L":lens:"+std::to_wstring(g.liquidGeneration)+L":"+std::to_wstring(w)+L":"+std::to_wstring(h);
        bool changed=visual.Comment()!=key||visual.Size().x!=w||visual.Size().y!=h;
        if(visual.Comment()!=key){
            blur=NativeLiquidGlass::Bind(g,visual,w,h,scale,radius,tier,blur,dark,8*1024*1024);
            bytes=NativeLiquidGlass::Estimate(g,w,h,scale,blur);
            visual.Comment(key);
        }
        if(changed){
            visual.Size({w,h});
            NativeCornerGeometry::Shape geometry{g.compositor};geometry.Set({w,h},radius*scale);
            visual.Clip(g.compositor.CreateGeometricClip(geometry));
        }
        visual.Offset({rect.left*scale,rect.top*scale,0});state.reason=NativeLiquidGlass::Active(g)?L"liquid-glass":g.liquidFailed?L"liquid-fallback":L"host-backdrop";
        state.error=g.liquidError;state.bytes=bytes;return true;
    }catch(winrt::hresult_error const &e){state.error=e.code();state.reason=L"composition-error";state.bytes=0;ReleaseNativeGlass(parent,visual);return false;}
    catch(...){state.error=E_FAIL;state.reason=L"unknown-error";state.bytes=0;ReleaseNativeGlass(parent,visual);return false;} // Readable solid tint is painted by the caller.
}


// A panel is one continuous backdrop sampling region. Independent effect brushes
// per tile clamp/sample independently and expose rectangular seams. Keep the
// existing aggregate sheet budget, with one output instead of a tiled graph.
struct NativeGlassSheet {
    ContainerVisual root{nullptr};SpriteVisual sheet{nullptr};size_t bytes=0;
    void Release(ContainerVisual const &parent){if(root&&root.Parent()==parent)parent.Children().Remove(root);root=nullptr;sheet=nullptr;bytes=0;}
    bool Sync(Graphics &g,HWND hwnd,ContainerVisual const &parent,D2D1_RECT_F rect,float scale,float radius,NativeMaterial tier,bool enabled,Visual const &below,size_t budget,bool dark=false){
        if(!enabled||g.translucency==NativeTranslucency::Low||!NativeGlassAvailable()||!parent||!hwnd){Release(parent);return false;}
        float w=(rect.right-rect.left)*scale,h=(rect.bottom-rect.top)*scale;
        if(w<=0||h<=0||scale<=0){Release(parent);return false;}
        auto estimate=[&](float blur){return NativeLiquidGlass::Estimate(g,w,h,scale,blur);};
        float blur=NativeGlassMaterial::FitBlur(NativeLiquidGlass::Preferred(g,tier,dark),NativeLiquidGlass::Active(g)?1.f:12.f,
            std::min<size_t>(budget,32*1024*1024),estimate);
        if(!blur){Release(parent);return false;}
        try{
            if(!root){PrepareNativeGlassWindow(hwnd);root=g.compositor.CreateContainerVisual();root.BorderMode(CompositionBorderMode::Soft);parent.Children().InsertBelow(root,below);sheet=g.compositor.CreateSpriteVisual();root.Children().InsertAtBottom(sheet);}
            root.Offset({rect.left*scale,rect.top*scale,0});root.Size({w,h});
            auto key=std::to_wstring(scale)+L":"+std::to_wstring(static_cast<int>(tier))+L":"+std::to_wstring(blur)+L":"+std::to_wstring(radius)+L":"+std::to_wstring(w)+L":"+std::to_wstring(h)+L":"+std::to_wstring(dark)+
                L":"+std::to_wstring(static_cast<int>(g.translucency))+L":"+std::to_wstring(IsWindowVisible(hwnd)!=FALSE)+L":"+std::to_wstring(NativeCornerPolicy::Generation());
            if(g.liquid.enabled)key+=L":lens:"+std::to_wstring(g.liquidGeneration);
            if(sheet.Comment()!=key){
                blur=NativeLiquidGlass::Bind(g,sheet,w,h,scale,radius,tier,blur,dark,std::min<size_t>(budget,32*1024*1024));
                sheet.Size({w,h});NativeCornerGeometry::Shape shape{g.compositor};shape.Set({w,h},radius*scale);
                root.Clip(g.compositor.CreateGeometricClip(shape));sheet.Comment(key);
            }
            bytes=estimate(blur);return true;
        }catch(...){Release(parent);return false;}
    }
};
