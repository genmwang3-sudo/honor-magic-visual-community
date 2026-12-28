#pragma once
namespace NativeDesktopCornerGeometry {
inline float Radius(double configured,float global,float scale,int width,int height){
    float dip=std::isfinite(configured)&&configured>0?static_cast<float>(std::clamp(configured,1.,64.)):global;
    return std::clamp(dip*scale,1.f,static_cast<float>(std::max(1,std::min({512,width/2,height/2}))));
}
inline unsigned char Alpha(int x,int y,int radius,int corner){
    float cx=corner%2?0.f:static_cast<float>(radius),cy=corner/2?0.f:static_cast<float>(radius);
    float dx=x+.5f-cx,dy=y+.5f-cy;
    return static_cast<unsigned char>(std::round(std::clamp(std::sqrt(dx*dx+dy*dy)-radius+.5f,0.f,1.f)*255.f));
}
inline int TopRows(RECT bar,RECT monitor,int radius){
    if(bar.left!=monitor.left||bar.right!=monitor.right||bar.top!=monitor.top||bar.bottom<=bar.top)return 0;
    return std::min(radius,static_cast<int>(bar.bottom-bar.top));
}
}
