#pragma once
// Texture density is separate from physical bar geometry and input coordinates.
// Keep spare pixels for peak Dock hover; fall back to the base raster under the
// existing item-surface budget rather than dropping an otherwise fitting icon.
namespace NativeBarRaster {
inline constexpr size_t Budget=8*1024*1024;
struct Plan{int width,height;size_t bytes;};
inline Plan Fit(int width,int height,float demand,size_t available){
    auto at=[&](float scale){int w=std::max(1,static_cast<int>(std::ceil(width*scale))),h=std::max(1,static_cast<int>(std::ceil(height*scale)));return Plan{w,h,static_cast<size_t>(w)*h*4};};
    float scale=std::clamp(demand,1.f,2.f);auto result=at(scale);
    if(result.bytes<=available)return result;
    auto base=at(1);if(base.bytes>=available)return base;
    scale=std::min(scale,static_cast<float>(std::sqrt(static_cast<double>(available)/base.bytes)));
    for(;;){result=at(scale);if(result.bytes<=available||scale<=1)return result;scale=std::max(1.f,scale-1.f/64);}
}
}
