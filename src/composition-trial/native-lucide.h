#pragma once
#include "native-lucide-assets.h"
namespace NativeLucide {
inline std::wstring Key(std::wstring key){
    if(auto alias=NativeLucideAssets::Aliases.find(key);alias!=NativeLucideAssets::Aliases.end())return alias->second;
    if(key.rfind(L"@default/",0)==0)key=key.substr(9);
    if(key==L"volume-x")return key;
    if(key.find(L"notification")!=key.npos)return L"bell";
    if(key.find(L"bluetooth")!=key.npos)return key.find(L"off")!=key.npos?L"bluetooth-off":L"bluetooth";
    if(key.find(L"wifi")!=key.npos||key.find(L"network")!=key.npos)return key.find(L"off")!=key.npos?L"wifi-off":L"wifi";
    if(key.find(L"battery")!=key.npos)return L"battery";
    if(key.find(L"volume")!=key.npos)return key.find(L"mute")!=key.npos?L"volume-x":L"volume-2";
    return key;
}
inline bool Draw(Graphics &g,ID2D1DeviceContext *context,std::wstring const &key,D2D1_RECT_F r,D2D1_COLOR_F ink,float stroke=1.75f){
    auto name=Key(key);auto asset=NativeLucideAssets::Svg.find(name);if(asset==NativeLucideAssets::Svg.end())return false;
    com_ptr<ID2D1DeviceContext5> c;if(FAILED(context->QueryInterface(c.put())))return false;
    auto found=g.lucide.find(name);
    if(found==g.lucide.end()){
        if(g.lucide.size()>=160)g.lucide.clear();
        auto svg=asset->second;com_ptr<IStream> stream;stream.attach(SHCreateMemStream(reinterpret_cast<BYTE const*>(svg.data()),static_cast<UINT>(svg.size())));
        com_ptr<ID2D1SvgDocument> document;if(!stream||FAILED(c->CreateSvgDocument(stream.get(),{24,24},document.put())))return false;
        found=g.lucide.emplace(name,Graphics::LucideIcon{std::move(document)}).first;
    }
    // Mutating an SVG marks it dirty even when drawing identical neighbours.
    auto &icon=found->second;
    if(!icon.styled||icon.stroke!=stroke||icon.ink.r!=ink.r||icon.ink.g!=ink.g||
       icon.ink.b!=ink.b||icon.ink.a!=ink.a){
        com_ptr<ID2D1SvgElement> root;icon.document->GetRoot(root.put());if(!root)return false;
        auto colorHr=root->SetAttributeValue(L"color",ink);
        auto strokeHr=root->SetAttributeValue(L"stroke-width",D2D1_SVG_LENGTH{stroke,D2D1_SVG_LENGTH_UNITS_NUMBER});
        icon.styled=SUCCEEDED(colorHr)&&SUCCEEDED(strokeHr);
        icon.ink=ink;icon.stroke=stroke;
    }
    D2D1_MATRIX_3X2_F old;c->GetTransform(&old);float size=std::min(r.right-r.left,r.bottom-r.top),x=(r.left+r.right-size)/2,y=(r.top+r.bottom-size)/2;
    c->SetTransform(D2D1::Matrix3x2F::Scale(size/24,size/24)*D2D1::Matrix3x2F::Translation(x,y)*old);c->DrawSvgDocument(icon.document.get());c->SetTransform(old);return true;
}
}
