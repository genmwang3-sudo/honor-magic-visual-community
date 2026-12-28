#pragma once
// The four 20-unit glyphs in prototypes/large-folder/index.html form one set.
namespace NativeFolderStyleIcons {
struct Mark { float x,y,w,h,r,opacity=1; };
inline constexpr Mark List[]{
    {2,2.5f,4,4,1},{7.5f,3.5f,10.5f,2,1},
    {2,8,4,4,1},{7.5f,9,10.5f,2,1},
    {2,13.5f,4,4,1},{7.5f,14.5f,6.5f,2,1}
};
inline constexpr Mark Compact[]{
    {2,2,4.4f,4.4f,1.2f},{7.8f,2,4.4f,4.4f,1.2f},{13.6f,2,4.4f,4.4f,1.2f},
    {2,7.8f,4.4f,4.4f,1.2f},{7.8f,7.8f,4.4f,4.4f,1.2f},{13.6f,7.8f,4.4f,4.4f,1.2f},
    {2,13.6f,4.4f,4.4f,1.2f},{7.8f,13.6f,4.4f,4.4f,1.2f},{13.6f,13.6f,4.4f,4.4f,1.2f,.45f}
};
inline constexpr Mark Large[]{
    {2,2,7,7,1.8f},{11,2,7,7,1.8f},{2,11,7,7,1.8f},
    {11,11,3,3,.8f,.55f},{15,11,3,3,.8f,.55f},{11,15,3,3,.8f,.55f},{15,15,3,3,.8f,.55f}
};
inline constexpr Mark Hero[]{
    {2,2,10.2f,10.2f,2.2f},{13.8f,2,4.2f,4.2f,1.1f},{13.8f,8,4.2f,4.2f,1.1f},
    {2,13.8f,4.2f,4.2f,1.1f},{8,13.8f,4.2f,4.2f,1.1f},{13.8f,13.8f,4.2f,4.2f,1.1f,.45f}
};
inline void Draw(NativePaint &p,std::wstring_view id,D2D1_RECT_F rect,D2D1_COLOR_F ink){
    std::span<const Mark> marks=Large;
    if(id==L"cover:app-drawer")marks=List;
    else if(id==L"cover:grid-3x3")marks=Compact;
    else if(id==L"cover:hero")marks=Hero;
    float scale=(rect.right-rect.left)/20;
    for(auto const &mark:marks){
        float x=rect.left+mark.x*scale,y=rect.top+mark.y*scale;
        auto color=ink;color.a*=mark.opacity;
        p.Fill({x,y,x+mark.w*scale,y+mark.h*scale},color,mark.r*scale);
    }
}
}
