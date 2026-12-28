#pragma once
#include <d2d1svg.h>
#include "native-toolbar-icons.h"
#include "native-brand-assets.h"
#include "native-honor-icons.h"
#include "native-shell-strings.h"
#include "native-lucide.h"
#include "native-dock-markers.h"

// Values come from the bundled fancy-toolbar global.css/theme and dnd-kit.
// The Dock moves cached item surfaces without repainting their contents.
struct NativeToolbarVisual {
    ContainerVisual group{nullptr},hoverLayer{nullptr},pressLayer{nullptr};
    float modelOpacity=1,pressOffset=0;
    bool pressAnimated=false;
    NativeInteractionMotion::DockHoverTrack<float2> hoverOffset; // physical pixels
    NativeInteractionMotion::DockHoverTrack<float> hoverGain;
    float3 hoverCenter{};
    float waveGain=0,waveGainVelocity=0,waveLift=0,waveLiftVelocity=0;
    float reorderShift=0,reorderShiftVelocity=0;
    SpriteVisual visual{nullptr};
    CompositionDrawingSurface surface{nullptr};
    NativeDockMarkers::Mark runningDot;
    NativeDockMarkers::Progress dockProgress;
    ShapeVisual attention{nullptr};CompositionRoundedRectangleGeometry attentionGeometry{nullptr};CompositionColorBrush attentionBrush{nullptr};bool attentionMotion=false;
    std::wstring attentionState;
    ContainerVisual mediaClip{nullptr};SpriteVisual mediaTitle{nullptr};CompositionDrawingSurface mediaSurface{nullptr};
    std::wstring mediaKey;size_t mediaBytes=0;
    ShapeVisual mediaBody{nullptr};CompositionRoundedRectangleGeometry mediaGeometry{nullptr};CompositionColorBrush mediaBrush{nullptr};
    float2 mediaSize{};ULONGLONG mediaResizeAt=0;
    std::wstring rasterKey,extensionMotionKey;
    D2D1_RECT_F rect{};
    size_t bytes=0;
    ULONGLONG retireAt=0;
};
struct NativeToolbarSvg {
    std::map<std::wstring,com_ptr<ID2D1SvgDocument>> documents;
    static bool Brand(std::wstring const &key){return key==L"BsWindows"||key==L"Honor:start-menu"||key==L"MagicDock_start_menu"||key==L"MagicDock_start_menu_dark";}
    static bool DeviceBrand(std::wstring const &key){for(auto const &asset:NativeBrandAssets)if(key==asset.name)return true;return false;}
    bool Draw(ID2D1DeviceContext *context,std::wstring const &requested,D2D1_RECT_F rect,D2D1_COLOR_F ink) {
        auto key=NativeLucide::Key(requested);bool lucide=NativeLucideAssets::Svg.contains(key)&&!Brand(requested);
        bool deviceBrand=!lucide&&DeviceBrand(requested);
        if(!lucide&&!Brand(requested)&&!deviceBrand)return false;
        auto name=lucide?L"lucide:"+key:deviceBrand?requested:HonorReferenceGlyph(requested);
        com_ptr<ID2D1DeviceContext> c;c.copy_from(context);
        auto svgContext=c.try_as<ID2D1DeviceContext5>();if(!svgContext)return false;
        auto found=documents.find(name);
        if(found==documents.end()) {
            char const *source=nullptr;
            if(lucide)source=NativeLucideAssets::Svg.at(key).data();
            else{for(auto const &asset:HonorSvgAssets)if(name==asset.name){source=asset.svg;break;}
                if(!source)for(auto const &asset:ToolbarSvgAssets)if(name==asset.name){source=asset.svg;break;}}
            if(!source)for(auto const &asset:NativeBrandAssets)if(name==asset.name){source=asset.svg;break;}
            if(!source)return false;
            com_ptr<IStream> stream;stream.attach(SHCreateMemStream(reinterpret_cast<BYTE const*>(source),static_cast<UINT>(strlen(source))));
            com_ptr<ID2D1SvgDocument> doc;
            if(FAILED(svgContext->CreateSvgDocument(stream.get(),{24,24},doc.put())))return false;
            if(documents.size()>=64)documents.clear();found=documents.emplace(name,std::move(doc)).first;
        }
        com_ptr<ID2D1SvgElement> root;found->second->GetRoot(root.put());
        if(root){root->SetAttributeValue(L"color",D2D1_SVG_ATTRIBUTE_POD_TYPE_COLOR,&ink,sizeof(ink));if(lucide)root->SetAttributeValue(L"stroke-width",D2D1_SVG_LENGTH{1.75f,D2D1_SVG_LENGTH_UNITS_NUMBER});}
        D2D1_MATRIX_3X2_F transform;context->GetTransform(&transform);
        float w=rect.right-rect.left,h=rect.bottom-rect.top,size=std::min(w,h);
        context->SetTransform(lucide?D2D1::Matrix3x2F::Scale(size/24,size/24)*D2D1::Matrix3x2F::Translation(rect.left+(w-size)/2,rect.top+(h-size)/2)*transform:D2D1::Matrix3x2F::Scale(w/24,h/24)*D2D1::Matrix3x2F::Translation(rect.left,rect.top)*transform);
        svgContext->DrawSvgDocument(found->second.get());context->SetTransform(transform);return true;
    }
};
#include "native-clock-format.h"
inline auto &NativeShellLocaleCache(){static std::map<std::wstring,JsonObject> cache;return cache;}
inline std::wstring NativeShellText(std::wstring language,std::wstring const &key) {
    auto &cache=NativeShellLocaleCache();
    std::transform(language.begin(),language.end(),language.begin(),::towlower);
    auto select=[&](std::wstring const &lang)->std::wstring{
        auto found=cache.find(lang);if(found!=cache.end())return Str(found->second,key.c_str());
        auto asset=std::find_if(std::begin(NativeShellLocaleAssets),std::end(NativeShellLocaleAssets),[&](auto const &v){return lang==v.language;});if(asset==std::end(NativeShellLocaleAssets))return L"";
        if(cache.size()>=2)cache.clear();auto parsed=JsonObject::Parse(to_hstring(asset->json));cache.emplace(lang,parsed);return Str(parsed,key.c_str());
    };
    auto value=select(language);if(value.empty()){auto dash=language.find(L'-');if(dash!=language.npos)value=select(language.substr(0,dash));}if(value.empty())value=select(L"en");return value.empty()?key:value;

}
