#pragma once
#include "native-corner-policy.h"
// 2026-11 panel references: equal highlights on all four sides. Geometry and
// material opacity belong to the caller; this module draws the perimeter only.
namespace NativeContour {
enum class Kind{Surface,Inner,Selection,DesktopFile};
struct Style{D2D1_COLOR_F edge,inner,rim;};
inline Style Colors(Kind kind=Kind::Surface,bool dark=false){
    // Desktop selection remains the previously accepted white glass treatment.
    // Ordinary material boundaries follow the panel theme, including inner cards.
    if(dark&&kind==Kind::Surface)return {D2D1::ColorF(0x101820,.76f),D2D1::ColorF(0x101820,.60f),D2D1::ColorF(0x000000,.12f)};
    if(dark&&kind==Kind::Inner)return {D2D1::ColorF(0x0e1721,.46f),D2D1::ColorF(0x0e1721,.34f),D2D1::ColorF(0x000000,.08f)};
    if(kind==Kind::Inner)return {D2D1::ColorF(0xffffff,.43f),D2D1::ColorF(0xffffff,.43f),D2D1::ColorF(0x2d485f,.14f)};
    if(kind==Kind::Selection)return {D2D1::ColorF(0xffffff,.55f),D2D1::ColorF(0xffffff,.22f),D2D1::ColorF(0x2d485f,.05f)};
    if(kind==Kind::DesktopFile)return {D2D1::ColorF(0xffffff,.55f),D2D1::ColorF(0xffffff,.22f),D2D1::ColorF(0x2d485f,.13f)};
    return {D2D1::ColorF(0xffffff,.95f),D2D1::ColorF(0xffffff,.75f),D2D1::ColorF(0x213752,.05f)};
}
// Adjacent half-width strokes alpha-blend their antialiased shared boundary
// twice. One full-width band has no internal seam; retain the same integrated
// straight-edge opacity instead of making the corners arbitrarily heavier.
inline D2D1_COLOR_F Band(Kind kind=Kind::Surface,bool dark=false){auto s=Colors(kind,dark);auto color=s.edge;color.a=(s.edge.a+s.inner.a)*.5f;return color;}
// Every inset changes BOTH the bounds and radius. All arcs then share the
// original corner centres, so their normal separation also equals that on a
// straight edge. Reusing the original radius shifts the arcs at each inset.
inline D2D1_ROUNDED_RECT Inset(D2D1_RECT_F r,float radius,float inset){
    radius=std::clamp(radius,0.f,std::max(0.f,std::min(r.right-r.left,r.bottom-r.top)/2));
    auto b=D2D1::RectF(r.left+inset,r.top+inset,r.right-inset,r.bottom-inset);
    float inner=std::max(0.f,radius-inset);return D2D1::RoundedRect(b,inner,inner);
}
// Equal insets retain the same corner centres (R - inset). With unequal
// margins use the closest actual edge; the parent mask remains authoritative.
inline float NestedRadius(D2D1_RECT_F parent,float radius,D2D1_RECT_F child){
    radius=Inset(parent,radius,0).radiusX;
    float inset=std::max(0.f,std::min({child.left-parent.left,child.top-parent.top,parent.right-child.right,parent.bottom-child.bottom}));
    return Inset(child,std::max(0.f,radius-inset),0).radiusX;
}
inline D2D1_RECT_F Padded(D2D1_RECT_F rect){
    return {rect.left-2,rect.top-2,rect.right+2,rect.bottom+2};
}

inline constexpr size_t CoverageBudget=4*1024*1024;
inline constexpr size_t CoverageEntries=16;
inline constexpr float PixelPhase=64.f;

// Integrate the edge pixels. Solid runs need no samples. Each vertical slice
// contributes its exact horizontal overlap with the rounded rectangle.
inline std::vector<uint8_t> ArcCoverage(std::array<int,6> const &key,int width,int height,double smoothing){
    float left=key[0]/PixelPhase,top=key[1]/PixelPhase;
    float right=key[2]/PixelPhase,bottom=key[3]/PixelPhase;
    float rx=std::min(key[4]/PixelPhase,(right-left)/2);
    float ry=std::min(key[5]/PixelPhase,(bottom-top)/2);
    double room=rx>0&&ry>0?std::max(0.,std::min(double(right-left)/(2*rx),double(bottom-top)/(2*ry))-1):0;
    auto corner=NativeContinuousCorners::Corner(1,std::min(smoothing,room));
    auto inset=[&](float y){
        if(ry<=0||rx<=0)return 0.f;
        double edge=std::max(0.,std::min(double(y-top),double(bottom-y))/ry);
        return float(rx*corner.InsetAt(edge));
    };
    std::vector<uint8_t> pixels(static_cast<size_t>(width)*height);
    constexpr int samples=24;
    for(int y=0;y<height;++y){
        float y0=std::max(static_cast<float>(y),top),y1=std::min(y+1.f,bottom),extent=y1-y0;
        if(extent<=0)continue;
        float wide=inset(std::clamp((top+bottom)/2,y0,y1));
        float narrow=std::max(inset(y0),inset(y1));
        int start=std::max(0,static_cast<int>(std::floor(left+wide)));
        int end=std::min(width,static_cast<int>(std::ceil(right-wide)));
        if(start>=end)continue;
        int solidStart=std::clamp(static_cast<int>(std::ceil(left+narrow)),start,end);
        int solidEnd=std::clamp(static_cast<int>(std::floor(right-narrow)),solidStart,end);
        auto row=pixels.data()+static_cast<size_t>(y)*width;
        std::fill(row+solidStart,row+solidEnd,static_cast<uint8_t>(std::lround(255*extent)));
        if(start==solidStart&&solidEnd==end)continue;
        std::array<float,samples> offsets;
        for(int k=0;k<samples;k++)offsets[k]=inset(y0+(k+.5f)*extent/samples);
        auto partial=[&](int first,int last){
            for(int x=first;x<last;x++){
                float sum=0;
                for(float off:offsets)sum+=std::max(0.f,std::min(x+1.f,right-off)-std::max(static_cast<float>(x),left+off));
                row[x]=static_cast<uint8_t>(std::lround(255*extent*sum/samples));
            }
        };
        partial(start,solidStart);
        partial(solidEnd,end);
    }
    return pixels;
}

inline com_ptr<ID2D1BitmapBrush1> CoverageBrush(Graphics &g,ID2D1DeviceContext *c,D2D1_RECT_F rect,float radius){
    D2D1_MATRIX_3X2_F transform;
    c->GetTransform(&transform);
    if(transform._12!=0||transform._21!=0||transform._11<=0||transform._22<=0)return {};
    float dpiX,dpiY;
    c->GetDpi(&dpiX,&dpiY);
    float sx=transform._11*dpiX/96,sy=transform._22*dpiY/96;
    float tx=transform._31*dpiX/96,ty=transform._32*dpiY/96;
    float x=rect.left*sx+tx,y=rect.top*sy+ty;
    float originX=std::floor(x)-1,originY=std::floor(y)-1;
    float right=rect.right*sx+tx-originX,bottom=rect.bottom*sy+ty-originY;
    if(right<=0||bottom<=0||right>=4095||bottom>=4095)return {};
    auto units=[](float n){return static_cast<int>(std::lround(n*PixelPhase));};
    auto coordinates=std::array{units(x-originX),units(y-originY),units(right),units(bottom),units(radius*sx),units(radius*sy)};
    auto key=std::pair{coordinates,NativeCornerPolicy::Smoothing()};
    int w=static_cast<int>(std::ceil(coordinates[2]/PixelPhase))+1,h=static_cast<int>(std::ceil(coordinates[3]/PixelPhase))+1;
    size_t bytes=static_cast<size_t>(w)*h;
    if(bytes>CoverageBudget)return {};
    auto found=g.cornerMasks.find(key);
    if(found==g.cornerMasks.end()){
        auto pixels=ArcCoverage(coordinates,w,h,key.second);
        auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
        Graphics::CornerMask mask;
        if(FAILED(c->CreateBitmap(D2D1::SizeU(w,h),pixels.data(),w,&props,mask.bitmap.put())))return {};
        while(!g.cornerMasks.empty()&&(g.cornerMasks.size()>=CoverageEntries||g.cornerMaskBytes+bytes>CoverageBudget)){
            auto oldest=std::min_element(g.cornerMasks.begin(),g.cornerMasks.end(),[](auto const &a,auto const &b){return a.second.age<b.second.age;});
            g.cornerMaskBytes-=oldest->second.bytes;
            g.cornerMasks.erase(oldest);
        }
        mask.bytes=bytes;
        g.cornerMaskBytes+=bytes;
        found=g.cornerMasks.emplace(key,std::move(mask)).first;
    }
    found->second.age=++g.cornerMaskAge;
    auto props=D2D1::BitmapBrushProperties1(D2D1_EXTEND_MODE_CLAMP,D2D1_EXTEND_MODE_CLAMP,D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    auto brushTransform=D2D1::Matrix3x2F::Scale(1/sx,1/sy)*D2D1::Matrix3x2F::Translation((originX-tx)/sx,(originY-ty)/sy);
    auto brushProps=D2D1::BrushProperties(1,brushTransform);
    com_ptr<ID2D1BitmapBrush1> brush;
    if(FAILED(c->CreateBitmapBrush(found->second.bitmap.get(),&props,&brushProps,brush.put())))return {};
    return brush;
}

// Combine the material, artwork and border before applying one mask at
// physical pixel resolution. Unusual transforms use the native geometry.
struct RoundedLayer {
    inline static thread_local RoundedLayer *active=nullptr;
    ID2D1DeviceContext *dc;
    D2D1_ANTIALIAS_MODE previous;
    RoundedLayer *parent=nullptr;D2D1_RECT_F bounds{};float corner=0;double smoothing=0;D2D1_MATRIX_3X2_F matrix{};float dpiX=0,dpiY=0;bool pushed=false;
    static bool Matches(ID2D1DeviceContext*c,D2D1_RECT_F r,float radius){
        if(!active||active->dc!=c||memcmp(&active->bounds,&r,sizeof(r))||active->corner!=radius||active->smoothing!=NativeCornerPolicy::Smoothing())return false;
        D2D1_MATRIX_3X2_F m;c->GetTransform(&m);float x,y;c->GetDpi(&x,&y);return !memcmp(&m,&active->matrix,sizeof(m))&&x==active->dpiX&&y==active->dpiY;
    }
    RoundedLayer(Graphics &g,ID2D1DeviceContext *c,D2D1_RECT_F rect,float radius)
        : dc(c),previous(c->GetAntialiasMode()){
        radius=Inset(rect,radius,0).radiusX;
        if(Matches(c,rect,radius))return;
        bounds=rect;corner=radius;smoothing=NativeCornerPolicy::Smoothing();c->GetTransform(&matrix);c->GetDpi(&dpiX,&dpiY);parent=active;
        auto brush=CoverageBrush(g,c,rect,radius);
        com_ptr<ID2D1PathGeometry> shape;
        if(!brush){
            shape=NativeCornerGeometry::Path(c,rect,radius);
        }
        dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        dc->PushLayer(D2D1::LayerParameters1(Padded(rect),shape.get(),D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
            D2D1::IdentityMatrix(),1,brush.get()),nullptr);
        active=this;pushed=true;
    }
    RoundedLayer(RoundedLayer const &)=delete;
    RoundedLayer &operator=(RoundedLayer const &)=delete;
    void Close(){
        if(!dc)return;
        if(pushed){dc->PopLayer();dc->SetAntialiasMode(previous);active=parent;}
        dc=nullptr;
    }
    ~RoundedLayer(){Close();}
};
inline void Fill(ID2D1DeviceContext*c,D2D1_RECT_F r,float radius,ID2D1Brush*brush){
    radius=Inset(r,radius,0).radiusX;
    if(RoundedLayer::Matches(c,r,radius))c->FillRectangle(Padded(r),brush);else NativeCornerGeometry::Fill(c,r,radius,brush);
}

// Call inside RoundedLayer so the rectangle outside the inset is trimmed by
// the same outer mask as the fill. Only the inner boundary has its own AA.
inline void InsetBand(ID2D1DeviceContext *c,D2D1_RECT_F rect,float radius,float width,ID2D1Brush *brush){
    if(width<=0)return;
    auto outerBounds=Padded(rect);
    auto inside=Inset(rect,radius,width);
    if(inside.rect.left>=inside.rect.right||inside.rect.top>=inside.rect.bottom){
        c->FillRectangle(outerBounds,brush);
        return;
    }
    com_ptr<ID2D1Factory> factory;c->GetFactory(factory.put());
    com_ptr<ID2D1RectangleGeometry> outer;
    auto inner=NativeCornerGeometry::Path(c,inside.rect,inside.radiusX);
    check_hresult(factory->CreateRectangleGeometry(outerBounds,outer.put()));
    ID2D1Geometry *parts[]{outer.get(),inner.get()};
    com_ptr<ID2D1GeometryGroup> band;
    check_hresult(factory->CreateGeometryGroup(D2D1_FILL_MODE_ALTERNATE,parts,2,band.put()));
    c->FillGeometry(band.get(),brush);
}
inline void Draw(ID2D1DeviceContext *c,D2D1_RECT_F r,float radius,Kind kind=Kind::Surface,float unit=.5f,bool dark=false){
    if(r.right<=r.left||r.bottom<=r.top||unit<=0)return;auto style=Colors(kind,dark);com_ptr<ID2D1SolidColorBrush> brush;check_hresult(c->CreateSolidColorBrush(style.rim,brush.put()));
    auto aa=c->GetAntialiasMode();c->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    NativeCornerGeometry::StrokeRounded(c,Inset(r,radius,-unit*.5f),brush.get(),unit);
    brush->SetColor(Band(kind,dark));NativeCornerGeometry::StrokeRounded(c,Inset(r,radius,unit),brush.get(),unit*2);
    c->SetAntialiasMode(aa);
}
// Dock surfaces end at this exact rectangle. Fill a closed inner ring instead
// of centring strokes on its edge: no part can be cut by a tight surface, and
// there is only one antialiased perimeter at fractional monitor DPI.
inline void Dock(ID2D1DeviceContext *c,D2D1_RECT_F r,float radius,bool dark=false){
    if(r.right-r.left<=2||r.bottom-r.top<=2)return;com_ptr<ID2D1Factory> factory;c->GetFactory(factory.put());
    auto outside=Inset(r,radius,0),inside=Inset(r,radius,1);auto outer=NativeCornerGeometry::Path(c,outside.rect,outside.radiusX),inner=NativeCornerGeometry::Path(c,inside.rect,inside.radiusX);
    ID2D1Geometry *parts[]{outer.get(),inner.get()};com_ptr<ID2D1GeometryGroup> ring;check_hresult(factory->CreateGeometryGroup(D2D1_FILL_MODE_ALTERNATE,parts,2,ring.put()));
    com_ptr<ID2D1SolidColorBrush> brush;check_hresult(c->CreateSolidColorBrush(Band(Kind::Surface,dark),brush.put()));auto aa=c->GetAntialiasMode();c->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);c->FillGeometry(ring.get(),brush.get());c->SetAntialiasMode(aa);
}
inline bool RoundedContains(D2D1_RECT_F r,float radius,float x,float y){
    auto m=NativeContinuousCorners::Measure(r.right-r.left,r.bottom-r.top,radius,NativeCornerPolicy::Smoothing());
    return NativeContinuousCorners::Contains(m,r.right-r.left,r.bottom-r.top,x-r.left,y-r.top);
}
}
