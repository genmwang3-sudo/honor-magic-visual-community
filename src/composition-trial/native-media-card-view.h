#pragma once
#include "native-media-optics.h"

inline void LoadNativeMediaArtwork(App &app,JsonObject const &data){
    // Retain the immutable WinRT string rather than a second UTF-16 buffer.
    auto field=data?data.TryLookup(L"artworkPng"):nullptr;
    auto encoded=field&&field.ValueType()==JsonValueType::String?field.GetString():hstring{};
    auto identity=Str(data,L"artworkIdentity");
    if(encoded==app.mediaArtworkEncoded&&(identity==app.mediaArtworkIdentity||app.mediaArtwork)){
        // A fresh JSON packet owns a new HSTRING even for unchanged pixels.
        // Share that payload and release the previous packet's backing store.
        app.mediaArtworkEncoded=std::move(encoded);
        app.mediaArtworkIdentity=std::move(identity);
        return;
    }
    ResetNativeMusicOptics(app);
    app.mediaArtworkEncoded=std::move(encoded);
    app.mediaArtworkIdentity=std::move(identity);
    app.mediaArtwork=DecodeNativeMediaArtwork(app.graphics,app.mediaArtworkEncoded,app.mediaArtworkBytes,512,&app.mediaArtworkLuma);
    PrepareNativeMusicOptics(app);
}
inline std::wstring NativeMediaAppName(JsonObject const &data){
    auto name=Str(data,L"applicationName");return name.empty()?L"媒体应用":name;
}
inline void PaintNativeMedia(Window &window,NativePaint &p,Tile const &tile,float w,float h,bool retainedTitle=true,NativeMusicTransitionText *reuse=nullptr){
    NativeMusicInkScope scope(window.app,p);
    auto data=window.app.model.mediaData;bool ready=NativeMediaSession(data),compact=Num(tile.card,L"rows",2)==1,wide=w>300,playing=NativeMediaPlaying(data);auto ink=p.theme.Ink(),muted=p.theme.MaterialMuted();auto plan=NativeMediaPlan(w,h,compact);
    PaintNativeMusicCover(window,p,tile,w,h);
    p.Icon(L"music",{compact?13.f:16.f,compact?h*.43f-18:14.f,compact?27.f:30.f,compact?h*.43f-4:28.f},muted);
    if(!compact){
        auto time=Str(data,L"sourceKind")==L"application-audio"?L"应用音频":ready?NativeMediaTime(NativeMediaPosition(data))+L" / "+NativeMediaTime(Num(data,L"durationMs")):L"—";
        float advance=reuse&&reuse->time.layout&&reuse->time.text==time?reuse->advance:NativeCardTextWidth(p,time,NativeCardType::Caption);
        if(reuse)reuse->advance=advance;
        float end=plan.header.right,left=std::max(plan.header.left,end-advance-2);
        auto source=plan.header;source.right=std::max(source.left,left-8);
        NativeMusicText(p,window.app,tile,ready?NativeMediaAppName(data):L"音乐播放器",source,NativeCardType::Caption,400,1,DWRITE_TEXT_ALIGNMENT_LEADING,true,reuse?&reuse->source:nullptr);
        NativeMusicText(p,window.app,tile,time,{left,plan.header.top,end,plan.header.bottom},NativeCardType::Caption,400,1,DWRITE_TEXT_ALIGNMENT_TRAILING,true,reuse?&reuse->time:nullptr);
    }
    auto title=NativeMediaTitleRect(w,h,compact);auto line=ready?NativeMediaDisplayLine(data):!data?L"正在读取媒体…":Bool(data,L"available")?L"暂无正在播放的媒体":L"媒体状态暂不可用";
    if(!retainedTitle||!window.mediaTitles.contains(tile.key)){NativeMusicText(p,window.app,tile,line,title,NativeMediaTitleFont(w,compact),600,!wide&&!compact?2:1,DWRITE_TEXT_ALIGNMENT_LEADING,false,reuse?&reuse->title:nullptr);}
    if(!compact)NativeMusicText(p,window.app,tile,ready?Str(data,L"artist"):L"",plan.artist,NativeCardType::Caption,400,1,DWRITE_TEXT_ALIGNMENT_LEADING,true,reuse?&reuse->artist:nullptr);
    float left=compact?13.f:wide?16.f:15.f,right=w-left,y=compact?h-10:(plan.seek.top+plan.seek.bottom)/2;double duration=ready?Num(data,L"durationMs"):0,position=window.mediaSeekKey==tile.key?window.mediaSeekValue:NativeMediaPosition(data);
    if(!compact&&duration>0){
        auto centers=NativeMediaSeekCenters(w,h);
        if(!retainedTitle||!window.mediaSliders.contains(tile.key))
            p.Slider(centers,position/duration,NativeMediaSeekSupported(tile,data),NativeMediaSliderRadius);
        if(window.focusKey==tile.key&&window.mediaControlFocus==1&&NativeMediaSeekSupported(tile,data))
            p.Interaction(NativeRegion(NativeMediaSeekRect(w,h),{0,0,w,h},NativeMediaSliderRadius),false,false,true);
    }else{
        p.Fill({left,y-(compact?1.f:1.5f),right,y+(compact?1.f:1.5f)},p.theme.SectionFilm(),1.5f);
        if(duration>0){
            float end=left+static_cast<float>(std::clamp(position/duration,0.,1.))*(right-left);
            p.Fill({left,y-(compact?1.f:1.5f),end,y+(compact?1.f:1.5f)},ink,1.5f);
        }
    }
    float cy=plan.controlY,cx=plan.controlX;auto film=D2D1::ColorF(p.theme.dark?0xffffff:0x0e1f33,p.theme.dark?.10f:.06f),border=D2D1::ColorF(p.theme.dark?0xffffff:0x0e1f33,p.theme.dark?.16f:.14f);
    for(int i=0;i<3;i++){if(compact&&i!=1)continue;float x=cx+(i-1)*48;bool enabled=ready&&(i==0?Bool(data,L"canPrevious"):i==2?Bool(data,L"canNext"):Bool(data,L"canPlay")||Bool(data,L"canPause"));float radius=compact?14.f:i==1?17.f:15.f;
        p.c->FillEllipse({{x,cy},radius,radius},p.Color(i==1?p.theme.SectionFilm():film));p.c->DrawEllipse({{x,cy},radius,radius},p.Color(border),1);
        auto glyph=i==0?L"previous":i==2?L"next":data&&!Bool(data,L"available")?L"refresh":playing?L"pause":L"play";float size=i==1?16.f:14.f;p.Icon(glyph,{x-size/2,cy-size/2,x+size/2,cy+size/2},enabled?ink:muted);
        if(window.focusKey==tile.key&&window.mediaControlFocus==i+2)p.c->DrawEllipse({{x,cy},radius+2,radius+2},p.Color(p.theme.Accent()),1);
    }
}
