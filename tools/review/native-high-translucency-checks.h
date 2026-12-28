#pragma once
#include <cstring>
#include <iomanip>
#include "native-high-translucency-control.h"
namespace HighGlassCheck {
using Pixel=std::array<double,3>;
struct Image{UINT w=0,h=0;std::vector<BYTE> rgba;Pixel At(UINT x,UINT y)const{size_t i=(size_t(y)*w+x)*4;return {rgba[i]/255.,rgba[i+1]/255.,rgba[i+2]/255.};}};
inline Image Read(Graphics &g,std::wstring const &path){
    com_ptr<IWICBitmapDecoder> decoder;check_hresult(g.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));Image result;check_hresult(frame->GetSize(&result.w,&result.h));if(!result.w||!result.h||uint64_t(result.w)*result.h>4000000)throw std::runtime_error("Own image dimensions invalid");
    com_ptr<IWICFormatConverter> convert;check_hresult(g.wic->CreateFormatConverter(convert.put()));check_hresult(convert->Initialize(frame.get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));result.rgba.resize(size_t(result.w)*result.h*4);check_hresult(convert->CopyPixels(nullptr,result.w*4,static_cast<UINT>(result.rgba.size()),result.rgba.data()));return result;
}
inline com_ptr<ID2D1Bitmap1> Load(Graphics &g,ID2D1DeviceContext *c,std::wstring const &path){
    com_ptr<IWICBitmapDecoder> decoder;check_hresult(g.wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));com_ptr<IWICBitmapFrameDecode> frame;check_hresult(decoder->GetFrame(0,frame.put()));com_ptr<IWICFormatConverter> convert;check_hresult(g.wic->CreateFormatConverter(convert.put()));check_hresult(convert->Initialize(frame.get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);com_ptr<ID2D1Bitmap1> result;check_hresult(c->CreateBitmapFromWicBitmap(convert.get(),&props,result.put()));return result;
}
inline Pixel Apply(std::array<float,20> const&m,Pixel p,bool clamp=true){Pixel out{m[0]*p[0]+m[4]*p[1]+m[8]*p[2]+m[12]+m[16],m[1]*p[0]+m[5]*p[1]+m[9]*p[2]+m[13]+m[17],m[2]*p[0]+m[6]*p[1]+m[10]*p[2]+m[14]+m[18]};if(clamp)for(auto &v:out)v=std::clamp(v,0.,1.);return out;}
inline Pixel Tint(Pixel p,NativeGlassMaterial::Recipe r){return {p[0]*(1-r.opacity)+((r.tint>>16)&255)/255.*r.opacity,p[1]*(1-r.opacity)+((r.tint>>8)&255)/255.*r.opacity,p[2]*(1-r.opacity)+(r.tint&255)/255.*r.opacity};}
inline double Hue(Pixel p){double hi=std::max({p[0],p[1],p[2]}),lo=std::min({p[0],p[1],p[2]}),d=hi-lo;if(d<.000001)return 0;double h=hi==p[0]?std::fmod((p[1]-p[2])/d,6.):hi==p[1]?(p[2]-p[0])/d+2:(p[0]-p[1])/d+4;return std::fmod(60*h+360,360.);}
inline double HueDistance(Pixel p,Pixel q){return std::abs(std::fmod(Hue(p)-Hue(q)+540,360.)-180);}
inline std::wstring Hex(Pixel p){std::wostringstream text;text<<L"#"<<std::uppercase<<std::hex<<std::setfill(L'0');for(auto v:p)text<<std::setw(2)<<static_cast<int>(std::lround(std::clamp(v,0.,1.)*255));return text.str();}
inline bool Same(NativeGlassMaterial::Recipe a,NativeGlassMaterial::Recipe b){return a.tint==b.tint&&a.opacity==b.opacity&&a.blur==b.blur&&a.saturation==b.saturation&&a.brightness==b.brightness&&a.grain==b.grain;}
inline void Paint(Graphics &g,ID2D1DeviceContext *c,std::wstring const&input,NativeGlassMaterial::Recipe recipe,NativeMaterial tier,bool dark,bool text){
    auto source=Load(g,c,input);auto size=source->GetSize();c->DrawBitmap(source.get(),D2D1::RectF(0,0,size.width,size.height));
    com_ptr<ID2D1Effect> blur,color;check_hresult(c->CreateEffect(CLSID_D2D1GaussianBlur,blur.put()));blur->SetInput(0,source.get());check_hresult(blur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION,recipe.blur));check_hresult(blur->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE,D2D1_BORDER_MODE_HARD));
    check_hresult(c->CreateEffect(CLSID_D2D1ColorMatrix,color.put()));color->SetInputEffect(0,blur.get());auto values=NativeGlassMaterial::ColorMatrix(recipe,tier,dark,g.translucency);D2D1_MATRIX_5X4_F matrix{};static_assert(sizeof(matrix)==sizeof(values));std::memcpy(&matrix,values.data(),sizeof matrix);check_hresult(color->SetValue(D2D1_COLORMATRIX_PROP_COLOR_MATRIX,matrix));check_hresult(color->SetValue(D2D1_COLORMATRIX_PROP_ALPHA_MODE,D2D1_COLORMATRIX_ALPHA_MODE_PREMULTIPLIED));check_hresult(color->SetValue(D2D1_COLORMATRIX_PROP_CLAMP_OUTPUT,TRUE));
    com_ptr<ID2D1Image> image;color->GetOutput(image.put());D2D1_IMAGE_BRUSH_PROPERTIES props{{0,0,size.width,size.height},D2D1_EXTEND_MODE_CLAMP,D2D1_EXTEND_MODE_CLAMP,D2D1_INTERPOLATION_MODE_LINEAR};auto basic=D2D1::BrushProperties();com_ptr<ID2D1ImageBrush> brush;check_hresult(c->CreateImageBrush(image.get(),&props,&basic,brush.put()));
    D2D1_RECT_F rect{10,28,size.width-10,size.height-10};float radius=tier==NativeMaterial::Dock?24.f:16.f;NativeCornerGeometry::FillRounded(c,D2D1::RoundedRect(rect,radius,radius),brush.get());
    NativePaint p(c,g,dark);p.Material(rect,tier,true,radius);
    if(text){
        if(tier==NativeMaterial::Dock){p.Icon(L"folder",{34,76,68,110},p.theme.Ink());p.Text(L"底部应用栏 · 保留原有模糊与图标",{82,74,size.width-42,112},16,p.theme.Ink(),600);p.Text(L"背景色取自用户图5，图标为自有测试符号",{34,125,size.width-34,158},13,p.theme.MaterialMuted());
            auto sample=Tint(Apply(values,{148/255.,196/255.,253/255.}),recipe);bool white=NativeContrastPolicy::Light(NativeContrastPolicy::Luminance(BYTE(sample[0]*255),BYTE(sample[1]*255),BYTE(sample[2]*255)));c->FillEllipse({{60,size.height-34},2.5f,2.5f},p.Color(D2D1::ColorF(white?0xffffff:0x000000)));}
        else {p.PanelHeading(L"高通透面板 · 文字对比",{30,44,size.width-30,76});p.Text(L"保留背景细节；正文仍使用已有明暗文字与实色回退。",{30,90,size.width-30,126},14,p.theme.Ink());p.Text(L"测试文本 / Own controlled text surface",{30,141,size.width-30,171},13,p.theme.MaterialMuted());}
    }
}
}
inline int CheckHighTranslucency(std::wstring const &output){
    using namespace HighGlassCheck;App app;app.graphics.Start();app.graphics.translucency=NativeTranslucency::High;int checks=0,images=0;auto expect=[&](bool pass,char const*why){if(!pass){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    auto source=Read(app.graphics,output+L"/source.png");expect(source.w==1042&&source.h==230,"Use the registered original wallpaper evidence");auto reference=source.At(842,103);expect(Hex(reference)==L"#94C4FD","Registered wallpaper probe changed");
    JsonArray matrices,samples;std::array<Pixel,14> colors{{{0,0,0},{1,1,1},{.25,.25,.25},{.5,.5,.5},{.75,.75,.75},{1,0,0},{0,1,0},{0,0,1},{1,1,0},{0,1,1},{1,0,1},{.94,.2,.2},{.2,.6,.94},reference}};
    for(auto tier:{NativeMaterial::Bar,NativeMaterial::Dock,NativeMaterial::Panel,NativeMaterial::Menu,NativeMaterial::Card})for(bool dark:{false,true})for(auto level:{NativeTranslucency::Low,NativeTranslucency::Medium,NativeTranslucency::High}){
        auto old=LegacyHighGlass::For(tier,dark,level),now=NativeGlassMaterial::For(tier,dark,level);auto before=NativeGlassMaterial::ColorMatrix(old,tier,dark,level),after=NativeGlassMaterial::ColorMatrix(now,tier,dark,level);
        if(level==NativeTranslucency::Low){expect(Same(old,now)&&before==after,"Solid fallback changed");}
        else if(level==NativeTranslucency::Medium){
            expect(old.tint==now.tint&&old.opacity==now.opacity&&old.blur==now.blur&&old.grain==now.grain,"Medium opacity/blur/grain changed");
            expect(now.saturation==1&&now.brightness==1,"Medium must not amplify color");
        }
        else {expect(old.tint==now.tint&&old.opacity==now.opacity&&old.blur==now.blur&&old.grain==now.grain&&now.blur==4,"High blur/tint/grain changed");expect(now.saturation==1&&now.brightness==1,"High color gain is not neutral");}
        for(float n:after)expect(std::isfinite(n),"Nonfinite production matrix");expect(after[3]==0&&after[7]==0&&after[11]==0&&after[15]==1&&after[19]==0,"Matrix changed alpha");
        for(auto rgb:colors){auto linear=Apply(after,rgb,false);if(level==NativeTranslucency::Medium||(level==NativeTranslucency::High&&tier==NativeMaterial::Dock)){for(int ch=0;ch<3;++ch)expect(std::abs(linear[ch]-rgb[ch])<.000001,"Neutral color pass changed a source channel");}else if(level==NativeTranslucency::Low)expect(Apply(before,rgb)==Apply(after,rgb),"Lower-tier fixed color changed");}
        JsonObject row;Put(row,L"tier",double(static_cast<int>(tier)));row.Insert(L"dark",JsonValue::CreateBooleanValue(dark));Put(row,L"level",double(static_cast<int>(level)));JsonArray a,b;for(float n:before)a.Append(JsonValue::CreateNumberValue(n));for(float n:after)b.Append(JsonValue::CreateNumberValue(n));row.Insert(L"old",a);row.Insert(L"new",b);matrices.Append(row);
    }
    for(bool dark:{false,true}){
        auto old=LegacyHighGlass::For(NativeMaterial::Dock,dark,NativeTranslucency::High),now=NativeGlassMaterial::For(NativeMaterial::Dock,dark,NativeTranslucency::High);auto before=NativeGlassMaterial::ColorMatrix(old,NativeMaterial::Dock,dark,NativeTranslucency::High),after=NativeGlassMaterial::ColorMatrix(now,NativeMaterial::Dock,dark,NativeTranslucency::High);auto rawOld=Apply(before,reference,false),rawNew=Apply(after,reference,false);auto oldPixel=Tint(Apply(before,reference),old),newPixel=Tint(Apply(after,reference),now);
        expect(rawOld[2]>1&&rawNew[2]<1,"Blue clipping control did not fail old and pass new");expect(HueDistance(newPixel,reference)<2&&HueDistance(oldPixel,reference)>15,"Registered blue hue did not recover");
        JsonObject sample;sample.Insert(L"dark",JsonValue::CreateBooleanValue(dark));Put(sample,L"source",Hex(reference));Put(sample,L"old",Hex(oldPixel));Put(sample,L"new",Hex(newPixel));Put(sample,L"oldBlueBeforeClamp",rawOld[2]);Put(sample,L"newBlueBeforeClamp",rawNew[2]);Put(sample,L"oldHueDelta",HueDistance(oldPixel,reference));Put(sample,L"newHueDelta",HueDistance(newPixel,reference));samples.Append(sample);
        auto luma=NativeContrastPolicy::Luminance(BYTE(std::lround(newPixel[0]*255)),BYTE(std::lround(newPixel[1]*255)),BYTE(std::lround(newPixel[2]*255)));double ratio=NativeContrastPolicy::Light(luma)?1.05/(luma+.05):(luma+.05)/.05;expect(ratio>=4.5,"Dock hint dot lost local foreground contrast");
        auto panel=NativeGlassMaterial::For(NativeMaterial::Panel,dark,NativeTranslucency::High);auto body=Tint(Apply(NativeGlassMaterial::ColorMatrix(panel,NativeMaterial::Panel,dark,NativeTranslucency::High),reference),panel);double bg=NativeContrastPolicy::Luminance(BYTE(body[0]*255),BYTE(body[1]*255),BYTE(body[2]*255));double ink=dark?std::pow(.92,3):std::pow(.18,3);expect((std::max(bg,ink)+.05)/(std::min(bg,ink)+.05)>=4.5,"Registered panel body text lost contrast");
        for(auto tier:{NativeMaterial::Dock,NativeMaterial::Panel})for(bool legacy:{true,false})for(bool text:{false,true}){
            auto recipe=legacy?LegacyHighGlass::For(tier,dark,NativeTranslucency::High):NativeGlassMaterial::For(tier,dark,NativeTranslucency::High);Preview70Theme::systemDark=dark;
            auto name=std::wstring(tier==NativeMaterial::Dock?L"dock-":L"text-panel-")+(dark?L"dark-":L"light-")+(legacy?L"before":L"after")+(text?L"-with-text":L"")+L".png";
            AppearancePng(app.graphics,output+L"/"+name,float(source.w),float(source.h),96,[&](auto c){Paint(app.graphics,c,output+L"/source.png",recipe,tier,dark,text);});++images;
        }
    }
    JsonArray rendered;
    for(bool dark:{false,true}){
        auto prefix=std::wstring(L"/dock-")+(dark?L"dark-":L"light-");auto oldImage=Read(app.graphics,output+prefix+L"before.png"),newImage=Read(app.graphics,output+prefix+L"after.png");
        auto before=oldImage.At(842,103),after=newImage.At(842,103);expect(HueDistance(after,reference)<HueDistance(before,reference),"Actual D2D output did not reduce registered hue error");
        if(!dark)expect(before[2]>=254.5/255&&after[2]<254.5/255,"Actual light Dock retained a blue channel plateau at the registered point");
        JsonObject row;row.Insert(L"dark",JsonValue::CreateBooleanValue(dark));Put(row,L"source",Hex(reference));Put(row,L"old",Hex(before));Put(row,L"new",Hex(after));Put(row,L"oldHueDelta",HueDistance(before,reference));Put(row,L"newHueDelta",HueDistance(after,reference));rendered.Append(row);
    }
    for(auto tier:{NativeMaterial::Dock,NativeMaterial::Panel})for(bool dark:{false,true}){
        auto brush=Preview70Glass(app.graphics,1,tier,0,dark);expect(brush!=nullptr,"Actual WUC graph rejected the production matrix");
    }auto count=app.graphics.glassFactories.size();for(int i=0;i<64;++i){auto brush=Preview70Glass(app.graphics,1,NativeMaterial::Dock,0,i%2);expect(brush!=nullptr,"Repeated glass graph failed");}expect(app.graphics.glassFactories.size()==count,"Repeated draw allocated effect factories");
    for(bool dark:{false,true}){
        app.graphics.translucency=NativeTranslucency::Low;expect(!Preview70Glass(app.graphics,1,NativeMaterial::Dock,0,dark),"Low tier created a glass effect");auto fallback=NativeGlassMaterial::For(NativeMaterial::Dock,dark,NativeTranslucency::Low);expect(fallback.opacity==1&&fallback.blur==0&&Same(fallback,LegacyHighGlass::For(NativeMaterial::Dock,dark,NativeTranslucency::Low)),"Solid fallback changed");
        AppearancePng(app.graphics,output+L"/solid-fallback-"+(dark?L"dark":L"light")+L".png",float(source.w),float(source.h),96,[&](auto c){NativePaint p(c,app.graphics,dark);p.Fill({0,0,float(source.w),float(source.h)},D2D1::ColorF(fallback.tint),0);p.PanelHeading(L"原实色回退保持不变",{30,40,float(source.w)-30,74});});++images;
    }
    app.graphics.translucency=NativeTranslucency::High;SpriteVisual visual{nullptr};expect(!SyncNativeGlass(app.graphics,nullptr,ContainerVisual{nullptr},visual,{0,0,440,300},1,16,NativeMaterial::Panel,false)&&!visual&&NativeGlassStates()[nullptr].bytes==0,"Power/hidden fallback retained glass");NativeGlassStates().erase(nullptr);
    app.graphics.translucency=NativeTranslucency::Medium;
    JsonArray medium;
    for(bool dark:{false,true}){
        auto prefix=std::wstring(L"/medium-dock-")+(dark?L"dark-":L"light-");
        for(bool legacy:{true,false}){
            auto tier=NativeMaterial::Dock;
            auto recipe=legacy?LegacyHighGlass::For(tier,dark):NativeGlassMaterial::For(tier,dark);
            AppearancePng(app.graphics,output+prefix+(legacy?L"before.png":L"after.png"),float(source.w),float(source.h),96,
                [&](auto c){Paint(app.graphics,c,output+L"/source.png",recipe,tier,dark,false);});++images;
        }
        auto before=Read(app.graphics,output+prefix+L"before.png").At(842,103);
        auto after=Read(app.graphics,output+prefix+L"after.png").At(842,103);
        expect(HueDistance(after,reference)<HueDistance(before,reference),"Medium Dock hue did not improve");
        JsonObject row;row.Insert(L"dark",JsonValue::CreateBooleanValue(dark));Put(row,L"source",Hex(reference));
        Put(row,L"old",Hex(before));Put(row,L"new",Hex(after));Put(row,L"oldHueDelta",HueDistance(before,reference));
        Put(row,L"newHueDelta",HueDistance(after,reference));medium.Append(row);
        for(auto tier:{NativeMaterial::Dock,NativeMaterial::Panel,NativeMaterial::Card,NativeMaterial::Bar,NativeMaterial::Menu})
            expect(Preview70Glass(app.graphics,1,tier,0,dark)!=nullptr,"Medium compositor rejected a blur brush");
    }
    JsonObject details;details.Insert(L"mediumD2DProbe",medium);details.Insert(L"matrices",matrices);details.Insert(L"registeredBlue",samples);details.Insert(L"actualD2DProbe",rendered);std::ofstream(std::filesystem::path(output)/L"production-matrices.json")<<to_string(details.Stringify());JsonObject report;Put(report,L"checks",double(checks));Put(report,L"images",double(images));report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));report.Insert(L"applicationHwndCreated",JsonValue::CreateBooleanValue(false));report.Insert(L"liveDesktopCaptured",JsonValue::CreateBooleanValue(false));std::ofstream(std::filesystem::path(output)/L"report.json")<<to_string(report.Stringify());return 0;
}
