#pragma once
namespace NativeBarSizing {
struct Metrics{float scale;int body,margin;int Reservation()const{return body+2*margin;}};
inline int Pixels(JsonObject const &preferences,JsonObject const &initial,bool dock,bool primary=true){
    if(!primary){
        int secondary=static_cast<int>(Num(preferences,dock?L"secondaryDockPixelHeight":L"secondaryToolbarPixelHeight"));
        if(secondary>0)return secondary;
        secondary=static_cast<int>(Num(initial,dock?L"secondaryDockPixels":L"secondaryToolbarPixels"));
        if(secondary>0)return secondary;
    }
    int saved=static_cast<int>(Num(preferences,dock?L"dockPixelHeight":L"toolbarPixelHeight"));
    return saved>0?saved:static_cast<int>(Num(initial,dock?L"dockPixels":L"toolbarPixels",dock?64:40));
}
inline Metrics Resolve(JsonObject const &preferences,JsonObject const &settings,bool dock,float crossPixels,int draftPixels=0){
    float basis=std::max(1.f,static_cast<float>(Num(settings,dock?L"size":L"itemSize",dock?40:16)+2*Num(settings,L"padding",8)));
    float margin=std::max(0.f,static_cast<float>(Num(settings,L"margin",dock?8:0)));
    float target=draftPixels?static_cast<float>(draftPixels):static_cast<float>(Pixels(preferences,nullptr,dock));
    float pixels=std::clamp(target,dock?32.f:24.f,dock?160.f:96.f);
    float scale=pixels/basis;
    scale=std::max(.01f,std::min(scale,std::max(1.f,crossPixels-32)/(basis+2*margin)));
    return {scale,std::max(1,static_cast<int>(std::lround(basis*scale))),static_cast<int>(std::lround(margin*scale))};
}
inline bool FitDock(Metrics &metrics,JsonObject const &settings,float axisPixels,float length){
    axisPixels=std::max(1.f,axisPixels);
    if(length<=std::max(1.f,axisPixels-2*metrics.margin)/metrics.scale+.01f)return false;
    // The configured metrics remain the upper bound. Only the rendered Dock shrinks.
    metrics.scale=std::min(metrics.scale,axisPixels/std::max(1.f,length));
    float body=static_cast<float>(Num(settings,L"size",40)+2*Num(settings,L"padding",8));
    metrics.body=std::max(1,static_cast<int>(std::lround(body*metrics.scale)));
    metrics.margin=static_cast<int>(std::lround(std::max(0.,Num(settings,L"margin",8))*metrics.scale));
    return true;
}
inline LONG DockBottomInset(RECT area,RECT body){return std::max(1L,area.bottom-body.top);}
inline RECT DockArea(RECT area,std::wstring_view toolbarSide,int reservation){
    if(toolbarSide==L"Bottom")area.bottom-=reservation;else area.top+=reservation;
    return area;
}
inline RECT Place(RECT area,bool dock,std::wstring_view side,int width,int height,int margin){
    LONG x=area.left+margin;
    LONG y=(dock?side!=L"Top":side==L"Bottom")?area.bottom-margin-height:area.top+margin;
    if(dock){
        if(side==L"Left"||side==L"Right"){
            if(side==L"Right")x=area.right-margin-width;
            y=area.top+(area.bottom-area.top-height)/2;
        }else x=area.left+(area.right-area.left-width)/2;
    }
    return {x,y,x+width,y+height};
}
}
