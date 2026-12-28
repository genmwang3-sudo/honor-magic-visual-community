#pragma once
// Opaque card shadows. Glass folders use the shared material contour only;
// an additional exterior-band frame makes their rounded corners look doubled.
namespace NativeSurfaceShadow {
inline constexpr int Steps=22;
inline constexpr float Step=.80f,Drop=6.f;
inline float Alpha(bool dark){return dark?.012f:.0045f;}
inline float LayerAlpha(bool dark,int band){return Alpha(dark)*(.4f+.6f*std::clamp(band,1,Steps)/Steps);}
template<class Paint>void Card(Paint &p,float width,float height,float radius,bool lowPower){
    if(lowPower)return;float unit=radius/24;
    for(int i=Steps;i>0;--i){float spread=i*Step*unit;p.Fill({-spread,Drop*unit-spread,width+spread,height+Drop*unit+spread},D2D1::ColorF(0,LayerAlpha(p.theme.dark,i)),radius+spread);}
}
}
