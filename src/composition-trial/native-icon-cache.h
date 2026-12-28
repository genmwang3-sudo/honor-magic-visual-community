#pragma once
// Every requested working set must fit both cache bounds. Keeping 256px sources
// at full decoded size fits only 32 entries in 8 MiB and causes endless LRU churn.
inline constexpr size_t NativeIconEntries=128;
inline constexpr UINT NativeIconEdge=128;
static_assert(NativeIconEntries*NativeIconEdge*NativeIconEdge*4<=IconLimit);

inline bool NeutralTrayGlyph(std::span<const BYTE> pixels)
{
    // Analyze premultiplied pixels once at decode. A shell glyph has a
    // transparent surround and a single light or dark neutral foreground.
    // Mixed ink or a colored status badge keeps the original artwork.
    size_t transparent=0,ink=0;
    int polarity=0;
    for(size_t i=0;i+3<pixels.size();i+=4){
        const int alpha=pixels[i+3];
        if(alpha<12){++transparent;continue;}
        if(alpha<36)continue;
        const auto [low,high]=std::minmax({pixels[i],pixels[i+1],pixels[i+2]});
        if((high-low)*255>16*alpha)return false;
        const int shade=low*255>=210*alpha?1:high*255<=45*alpha?-1:0;
        if(!shade||(polarity&&polarity!=shade))return false;
        polarity=shade;
        ++ink;
    }
    return ink>=4&&transparent>0&&transparent*10>=pixels.size()/4;
}

inline bool NeutralTrayGlyph(IWICBitmapSource *source,UINT width,UINT height)
{
    std::vector<BYTE> pixels(size_t(width)*height*4);
    return SUCCEEDED(source->CopyPixels(nullptr,width*4,static_cast<UINT>(pixels.size()),pixels.data()))&&
        NeutralTrayGlyph(pixels);
}
struct NativeIconCoverage {
    UINT left,top,right=0,bottom=0,count=0;
    bool Valid()const{return right>left&&bottom>top;}
    UINT Edge()const{return Valid()?std::max(right-left,bottom-top):0;}
};
inline NativeIconCoverage NativeIconAlphaBounds(std::vector<BYTE> const &pixels,UINT width,UINT height,BYTE threshold){
    NativeIconCoverage bounds{width,height};
    for(UINT y=0;y<height;++y)for(UINT x=0;x<width;++x){
        if(pixels[(y*width+x)*4+3]<threshold)continue;
        bounds.left=std::min(bounds.left,x);bounds.top=std::min(bounds.top,y);
        bounds.right=std::max(bounds.right,x+1);bounds.bottom=std::max(bounds.bottom,y+1);
        ++bounds.count;
    }
    return bounds;
}
inline com_ptr<IWICBitmapSource> NativeIconContent(IWICImagingFactory *factory,IWICBitmapSource *source,UINT &width,UINT &height,std::vector<BYTE> *reusePixels=nullptr){
    com_ptr<IWICBitmapSource> original;original.copy_from(source);
    // Some Shell/ICO sources put a tiny glyph in a large transparent square.
    // Remove excessive transparent padding once at decode time. A sparse,
    // faint frame around a small solid glyph (e.g. Abaqus CAE) is padding too.
    // Rectangular source images and dense translucent artwork keep their bounds.
    if(width!=height||width<32||width>256)return original;
    com_ptr<IWICFormatConverter> pixels;check_hresult(factory->CreateFormatConverter(pixels.put()));
    check_hresult(pixels->Initialize(source,GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
    std::vector<BYTE> local;
    auto &bytes=reusePixels?*reusePixels:local;
    bytes.resize(static_cast<size_t>(width)*height*4);
    check_hresult(pixels->CopyPixels(nullptr,width*4,static_cast<UINT>(bytes.size()),bytes.data()));
    // A desktop caller may upload this exact PBGRA buffer when no crop
    // or scale is needed. All other callers keep the original WIC source.
    // Two solid samples more than half a width apart prove BOTH coverage
    // tests below will keep the original image. Sparse glyphs, outlines,
    // transparency or an inconclusive middle row take the exact path.
    auto mid=bytes.data()+(height/2)*width*4+3;
    UINT first=0;
    while(first<=width/2&&mid[first*4]<96)++first;
    for(UINT last=width;last>first+width/2;--last)
        if(mid[(last-1)*4]>=96)return original;
    auto content=NativeIconAlphaBounds(bytes,width,height,8);
    if(!content.Valid())return original;
    if(content.Edge()*2>width){
        auto solid=NativeIconAlphaBounds(bytes,width,height,96);
        if(!solid.Valid()||solid.Edge()*2>width||content.count-solid.count>width*height/10)
            return original;
        content=solid;
    }
    UINT side=std::min(width,content.Edge()+2);
    WICRect bounds{
        std::clamp((static_cast<INT>(content.left+content.right)-static_cast<INT>(side))/2,0,static_cast<INT>(width-side)),
        std::clamp((static_cast<INT>(content.top+content.bottom)-static_cast<INT>(side))/2,0,static_cast<INT>(height-side)),
        static_cast<INT>(side),static_cast<INT>(side)};
    com_ptr<IWICBitmapClipper> clip;check_hresult(factory->CreateBitmapClipper(clip.put()));check_hresult(clip->Initialize(source,&bounds));width=height=side;return clip.as<IWICBitmapSource>();
}
inline com_ptr<IWICBitmapSource> NativeIconRaster(IWICImagingFactory *factory,IWICBitmapSource *source,UINT &width,UINT &height,UINT limit=NativeIconEdge,std::vector<BYTE> *reusePixels=nullptr)
{
    auto content=NativeIconContent(factory,source,width,height,reusePixels);source=content.get();
    com_ptr<IWICBitmapSource> result;
    limit=std::clamp(limit,NativeIconEdge,256u);
    if(std::max(width,height)<=limit){result.copy_from(source);return result;}
    double scale=static_cast<double>(limit)/std::max(width,height);
    UINT w=std::max(1u,static_cast<UINT>(std::lround(width*scale))),h=std::max(1u,static_cast<UINT>(std::lround(height*scale)));
    com_ptr<IWICBitmapScaler> scaler;check_hresult(factory->CreateBitmapScaler(scaler.put()));
    check_hresult(scaler->Initialize(source,w,h,WICBitmapInterpolationModeHighQualityCubic));
    width=w;height=h;return scaler.as<IWICBitmapSource>();
}
