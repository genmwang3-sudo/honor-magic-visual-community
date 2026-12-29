#pragma once
// A retained lens over the existing live host backdrop. Windows Composition
// rejects displacement/affine sampling of that brush. Instead approximate
// inward bending by the first moment of a spatially weighted Gaussian:
//     edge = blur(scene * weight) / blur(weight)
// A premultiplied alpha color matrix normalizes the filtered result. Only
// background pixels take this path. Foreground visuals stay above the lens.
namespace NativeLiquidGlass {
using Source=Windows::Graphics::Effects::IGraphicsEffectSource;
using Value=Windows::Foundation::PropertyValue;
using Properties=std::vector<Windows::Foundation::IInspectable>;
using Matrix=std::array<float,20>;

inline bool Active(Graphics const &g) {
    return g.liquid.enabled && g.translucency!=NativeTranslucency::Low && g.liquidPermitted && !g.warp && !g.liquidFailed;
}

// The default 8 MiB is enough for a few folder covers, not a portrait
// page of cards. Only spend actual surface estimates, with a per-window
// limit that also reserves the desktop, page transition and other surfaces.
inline size_t PageBudget(bool liquid,size_t screenBytes,size_t occupied) {
    constexpr size_t legacy=8u<<20, ceiling=24u<<20;
    if(!liquid)return legacy;
    const size_t page=std::min(screenBytes,ceiling);
    return std::min(std::clamp(page+page/2,legacy,ceiling),SurfaceLimit-std::min(occupied,SurfaceLimit));
}

struct Lens {
    float width,sigma;
    int nx,ny;
    size_t Bytes() const {return size_t(nx)*ny*4;}
};
inline Lens Layout(float w,float h,float scale,NativeLiquidOptions const &options) {
    float width=std::min(options.edgeWidth*scale,.32f*std::min(w,h));
    // Only this smooth coefficient field is reduced. The backdrop, icons and
    // glyphs are never downsampled. Thin rims need single-pixel precision.
    float ratio=std::min(width<6?1.f:.5f,std::sqrt(131072.f/std::max(1.f,w*h)));
    // Refraction changes how far we sample, independently of the blur
    // slider. Bound the sampling band on short bars and narrow tiles.
    float spread=width*(.18f+.0031f*options.refraction);
    return {width,std::max(.35f,spread),std::max(1,int(std::ceil(w*ratio))),std::max(1,int(std::ceil(h*ratio)))};
}

inline Source Filter(GUID id,Properties props,Source const &first,Source const &second=nullptr) {
    return make<Preview70Effect>(id,std::move(props),first,second).as<Source>();
}
inline Source MatrixPass(Source const &source,Matrix const &matrix) {
    return Filter(CLSID_D2D1ColorMatrix,{Value::CreateSingleArray(matrix),
        Value::CreateUInt32(D2D1_COLORMATRIX_ALPHA_MODE_PREMULTIPLIED),Value::CreateBoolean(true)},source);
}
inline Source BlurPass(Source const &source,float sigma) {
    if(sigma<=0)return source;
    return Filter(CLSID_D2D1GaussianBlur,{Value::CreateSingle(sigma),
        Value::CreateUInt32(D2D1_GAUSSIANBLUR_OPTIMIZATION_BALANCED),Value::CreateUInt32(D2D1_BORDER_MODE_HARD)},source);
}
inline Source Composite(Source const &destination,Source const &source,D2D1_COMPOSITE_MODE mode) {
    return Filter(CLSID_D2D1Composite,{Value::CreateUInt32(mode)},destination,source);
}

// Gaussian sigma is not a blur radius. At the default 12 DIP, the old
// 72-DIP-wide kernel erased the very detail the rim should bend.
inline float CenterSigma(float radius) {return radius*(.205f+.0095f*radius);}
inline Source Graph(NativeLiquidOptions const &options,float sigma,float blur,Matrix const &tone) {
    auto scene=CompositionEffectSourceParameter(L"scene");
    auto field=CompositionEffectSourceParameter(L"field");
    Source result=BlurPass(scene,blur);
    if(options.refraction){
        Matrix weight{};weight[3]=1;
        auto masked=Composite(scene,MatrixPass(field,weight),D2D1_COMPOSITE_MODE_DESTINATION_IN);
        Matrix normalize{};normalize[0]=normalize[5]=normalize[10]=normalize[19]=1;
        auto shifted=MatrixPass(BlurPass(masked,sigma),normalize);
        const float strength=options.refraction*.01f;
        Matrix rim{};rim[7]=strength*(2-strength);
        auto edge=Composite(shifted,MatrixPass(field,rim),D2D1_COMPOSITE_MODE_DESTINATION_IN);
        result=Composite(result,edge,D2D1_COMPOSITE_MODE_SOURCE_OVER);
    }
    result=MatrixPass(result,tone);
    if(options.highlight){
        // Blue stores signed light around byte 128. A one-byte dead band
        // keeps the centre strictly neutral after texture interpolation.
        float light=options.highlight*.01f;
        Matrix shade{};shade[11]=-light;shade[19]=light*(127.f/255);
        result=Composite(result,MatrixPass(field,shade),D2D1_COMPOSITE_MODE_SOURCE_OVER);
        Matrix specular{};specular[16]=specular[17]=specular[18]=1;
        specular[11]=2*light;specular[19]=-2*light*(129.f/255);
        result=Composite(result,MatrixPass(field,specular),D2D1_COMPOSITE_MODE_SOURCE_OVER);
    }
    return result;
}

// R = sampling weight, G = edge mix, B = directional highlight. The map
// follows the same continuous path as the real clip, including 100% smoothing.
inline void PaintField(ID2D1DeviceContext *dc,Lens const &lens,float w,float h,float radius,POINT offset) {
    dc->SetDpi(96,96);
    dc->SetTransform(D2D1::Matrix3x2F::Scale(lens.nx/w,lens.ny/h)*
                     D2D1::Matrix3x2F::Translation(float(offset.x),float(offset.y)));
    dc->Clear(D2D1::ColorF(1.f,0.f,128.f/255));
    auto shape=NativeCornerGeometry::Path(dc,{0,0,w,h},radius);
    com_ptr<ID2D1SolidColorBrush> band;
    check_hresult(dc->CreateSolidColorBrush(D2D1::ColorF(0,0),band.put()));
    int steps=std::clamp(int(std::ceil(lens.width*lens.nx/w)),6,24);
    for(int i=steps;i>=1;--i){
        float t=(i-.5f)/steps;
        // Bias the first moment toward detail inside the contour. Roll the
        // blend off before reaching the flat centre. The inner dark band and
        // outer reflection are independent of the displacement control.
        float u=std::clamp((t-.25f)*1.65f,0.f,1.f);
        float weight=.012f+.988f*u*u*u;
        float mix=(1-t)*(1-t)*(1+2*t);
        float valley=std::max(0.f,1-std::abs(t-.31f)*3.2f);
        band->SetColor(D2D1::ColorF(weight,mix,128.f/255-.245f*valley*valley));
        dc->DrawGeometry(shape.get(),band.get(),2*lens.width*i/steps);
    }
    // Keep the actual common corner path. Compress the linear gradient
    // across the short axis too, so long horizontal bars still have a rim.
    const D2D1_GRADIENT_STOP stops[]={{0,D2D1::ColorF(0x0000ff)}, {.40f,D2D1::ColorF(0x000086)},
        {.65f,D2D1::ColorF(0x000014)}, {1,D2D1::ColorF(0x0000e0)}};
    float norm=2.f/(1.f/(w*w)+1.f/(h*h));
    D2D1_POINT_2F vector{norm/w,norm/h};
    com_ptr<ID2D1GradientStopCollection> colors;com_ptr<ID2D1LinearGradientBrush> light;
    check_hresult(dc->CreateGradientStopCollection(stops,4,colors.put()));
    check_hresult(dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0,0},vector),colors.get(),light.put()));
    auto previous=dc->GetPrimitiveBlend();dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_ADD);
    light->SetOpacity(.14f);dc->DrawGeometry(shape.get(),light.get(),.42f*lens.width);
    light->SetOpacity(.46f);dc->DrawGeometry(shape.get(),light.get(),std::min(.22f*lens.width,8.f));
    dc->SetPrimitiveBlend(previous);
}

inline CompositionSurfaceBrush Field(Graphics &g,Lens const &lens,float w,float h,float radius) {
    using namespace Windows::Graphics::DirectX;
    auto surface=g.composition.CreateDrawingSurface({float(lens.nx),float(lens.ny)},
        DirectXPixelFormat::B8G8R8A8UIntNormalized,DirectXAlphaMode::Premultiplied);
    auto target=surface.as<abiComposition::ICompositionDrawingSurfaceInterop>();
    com_ptr<ID2D1DeviceContext> dc;POINT offset{};
    check_hresult(target->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),dc.put_void(),&offset));
    try{
        PaintField(dc.get(),lens,w,h,radius,offset);
    }catch(...){target->EndDraw();throw;}
    check_hresult(target->EndDraw());
    auto brush=g.compositor.CreateSurfaceBrush(surface);brush.Stretch(CompositionStretch::Fill);
    brush.BitmapInterpolationMode(CompositionBitmapInterpolationMode::Linear);
    ++g.liquidFieldBuilds;
    return brush;
}

inline float Preferred(Graphics const &g,NativeMaterial tier,bool dark,float limit=0) {
    if(!Active(g))return NativeGlassMaterial::Blur(g,tier,dark,limit);
    // Existing callers use zero as "no surface". A zero blur user choice
    // still needs a surface, but Factory omits the centre filter entirely.
    float requested=std::max(1.f,CenterSigma(g.liquid.blur));
    return limit>0?std::min(limit,requested):requested;
}
inline size_t Estimate(Graphics const &g,float w,float h,float scale,float blur) {
    if(!Active(g)||!(g.liquid.refraction||g.liquid.highlight))
        return NativeGlassMaterial::BackdropBytes(w,h,scale,blur);
    auto lens=Layout(w,h,scale,g.liquid);
    float halo=g.liquid.refraction?std::max(lens.sigma/scale,blur):blur;
    return lens.Bytes()+NativeGlassMaterial::BackdropBytes(w,h,scale,halo);
}

inline CompositionBrush Brush(Graphics &g,float w,float h,float scale,float radius,
                              NativeMaterial tier,float blur,bool dark){
    if(!Active(g))return Preview70Glass(g,scale,tier,blur,dark);
    auto const &o=g.liquid;
    auto lens=Layout(w,h,scale,o);
    float sigma=std::round(lens.sigma*64)/64;
    float center=std::round(std::min(CenterSigma(o.blur),blur)*scale*64)/64;
    auto key=std::tuple{tier,g.translucency,dark,int(sigma*64),int(center*64),o.refraction,o.highlight};
    auto factory=g.liquidFactories.find(key);
    if(factory==g.liquidFactories.end()){
        if(g.liquidFactories.size()>=16)g.liquidFactories.clear();
        auto recipe=NativeGlassMaterial::For(tier,dark,g.translucency);
        // Do not introduce an independent colour gain in the lens.
        auto tone=NativeGlassMaterial::ColorMatrix(recipe,tier,dark,g.translucency);
        auto graph=Graph(o,sigma,center,tone);
        auto plan=g.compositor.CreateEffectFactory(graph.as<Windows::Graphics::Effects::IGraphicsEffect>());
        check_hresult(plan.ExtendedError());
        factory=g.liquidFactories.emplace(key,plan).first;
    }
    auto brush=factory->second.CreateBrush();
    // One live system brush on this compositor. DWM resolves each surface
    // relative to its own HWND/monitor. There is no screen bitmap or poller.
    if(!g.liquidBackdrop)g.liquidBackdrop=g.compositor.CreateHostBackdropBrush();
    brush.SetSourceParameter(L"scene",g.liquidBackdrop);
    if(o.highlight||o.refraction)brush.SetSourceParameter(L"field",Field(g,lens,w,h,radius*scale));
    return brush;
}

inline void Fail(Graphics &g,HRESULT hr) {
    g.liquidFailed=true;g.liquidError=hr;g.ClearLiquidResources();
}

inline float Bind(Graphics &g,SpriteVisual const &visual,float w,float h,float scale,float radius,
                 NativeMaterial tier,float blur,bool dark,size_t budget) {
    if(!Active(g)){visual.Brush(Preview70Glass(g,scale,tier,blur,dark));return blur;}
    try{
        visual.Brush(Brush(g,w,h,scale,radius,tier,blur,dark));
        return blur;
    }catch(hresult_error const &e){Fail(g,e.code());}
    catch(...){Fail(g,E_FAIL);}
    float old=NativeGlassMaterial::Blur(g,tier,dark,std::min(blur,NativeGlassMaterial::Blur(g,tier,dark)));
    if(NativeGlassMaterial::BackdropBytes(w,h,scale,old)>budget)throw_hresult(E_OUTOFMEMORY);
    visual.Brush(Preview70Glass(g,scale,tier,old,dark));
    return old;
}
}
