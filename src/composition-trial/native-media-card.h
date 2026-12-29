#pragma once
#include "native-card-text.h"
#include "native-media-optics.h"
inline bool NativeMediaSession(JsonObject const &data){return data&&Bool(data,L"available")&&Bool(data,L"hasSession")&&!Str(data,L"id").empty();}
inline bool NativeMediaPlaying(JsonObject const &data){return NativeMediaSession(data)&&Num(data,L"status")==4;}
inline double NativeMediaPosition(JsonObject const &data){
    if(!NativeMediaSession(data))return 0;double value=Num(data,L"positionMs");if(NativeMediaPlaying(data))value+=std::max(0.,static_cast<double>(GetTickCount64())-Num(data,L"observedTick",static_cast<double>(GetTickCount64())))*std::clamp(Num(data,L"playbackRate",1),.25,4.);
    return std::clamp(value,0.,std::max(0.,Num(data,L"durationMs")));
}
inline std::wstring NativeMediaTime(double milliseconds){int seconds=static_cast<int>(std::clamp(milliseconds/1000,0.,604800.));return std::to_wstring(seconds/60)+L":"+(seconds%60<10?L"0":L"")+std::to_wstring(seconds%60);}
inline std::wstring NativeMediaDisplayLine(JsonObject const &data){auto lyric=NativeMediaPlaying(data)?Str(data,L"lyricsText"):L"";return lyric.empty()?Str(data,L"title"):lyric;}
struct NativeMediaLayout {
    D2D1_RECT_F frame{},title{},artist{},seek{},header{},controls{};float controlY=0,controlX=0;bool compact=false;
    static constexpr NativeCardLayout::Minimum Minimum{160,160};
};
inline NativeMediaLayout NativeMediaPlan(float w,float h,bool compact){
    using namespace NativeCardLayout;NativeMediaLayout r;r.compact=compact;r.frame=Inset({0,0,std::max(0.f,w),std::max(0.f,h)},std::min(14.f,std::max(0.f,w)/4),8);
    auto frame=r.frame;r.controlX=compact?w-27:w/2;r.controlY=compact?h/2:std::max(frame.top,std::min(frame.bottom-9,h-32));
    r.header=Clamp({38,12,w-16,31},frame);
    if(compact){r.title=Clamp({13,h*.43f,w-50,h-13},frame);r.controls=Clamp({w-44,h/2-17,w-10,h/2+17},frame);return r;}
    r.controls=Clamp({w/2-65,r.controlY-17,w/2+65,r.controlY+18},frame);
    r.seek=Clamp({w>300?16.f:15.f,r.controlY-37,w-(w>300?16.f:15.f),r.controlY-21},frame);
    float artistBottom=r.seek.top-6,artistTop=std::max(r.header.bottom+4,artistBottom-21);
    r.artist=Clamp({w>300?16.f:15.f,artistTop,w-15,artistBottom},frame);
    float titleBottom=r.artist.top-6,titleTop=std::max(r.header.bottom+4,titleBottom-(w>300?29.f:36.f));
    r.title=Clamp({w>300?16.f:15.f,titleTop,w-15,titleBottom},frame);return r;
}
inline float NativeMediaTitleFont(float w,bool compact){return compact||w<=300?NativeCardType::Body:NativeCardType::Title;}
inline D2D1_RECT_F NativeMediaTitleRect(float w,float h,bool compact){return NativeMediaPlan(w,h,compact).title;}
inline D2D1_RECT_F NativeMediaTitleRect(float w,float h){return NativeMediaTitleRect(w,h,h<100);}
inline D2D1_RECT_F NativeMediaSeekRect(float w,float h){return h<100?D2D1_RECT_F{}:NativeMediaPlan(w,h,false).seek;}
inline constexpr float NativeMediaSliderRadius=6.f;
inline D2D1_RECT_F NativeMediaSeekCenters(float w,float h){auto rect=NativeMediaSeekRect(w,h);float inset=std::min(NativeMediaSliderRadius,NativeCardLayout::Width(rect)/2);rect.left+=inset;rect.right-=inset;return rect;}
inline int NativeMediaActionAt(float x,float y,float w,float h,bool compact){
    auto plan=NativeMediaPlan(w,h,compact);auto r=plan.controls;
    if(x<r.left||x>=r.right||y<r.top||y>=r.bottom)return 0;
    if(compact)return 2;float cx=plan.controlX;return x<cx-23?1:x>cx+23?3:2;
}
inline int NativeMediaActionAt(float x,float y,float w,float h){return NativeMediaActionAt(x,y,w,h,h<100);}
inline bool NativeMediaSeekSupported(Tile const &tile,JsonObject const &data){return NativeMediaSession(data)&&!Str(data,L"trackId").empty()&&Bool(data,L"canSeek")&&Num(data,L"durationMs")>0&&Num(tile.card,L"rows",2)>1&&Bool(tile.card.GetNamedObject(L"settings",JsonObject{}),L"allowSeek",true)&&Num(data,L"seekMaxMs")>Num(data,L"seekMinMs");}
#include "native-media-card-view.h"
inline void Window::CancelMediaSeek(){
    const bool had=!mediaSeekKey.empty();
    mediaSeekKey.clear();mediaSeekSession.clear();mediaSeekTrack.clear();++mediaSeekEpoch;
    if(had&&GetCapture()==hwnd)ReleaseCapture();
}
inline bool Window::MediaSeekCurrent(){
    auto tile=Find(mediaSeekKey);auto data=app.model.mediaData;
    return tile&&tile->card&&NativeMediaSeekSupported(*tile,data)&&
        mediaSeekSession==Str(data,L"id")&&mediaSeekTrack==Str(data,L"trackId");
}
inline void Window::MediaSend(std::wstring const &key,std::wstring const &kind,double value,std::wstring const &session,std::wstring const &track){
    auto tile=Find(key);if(!tile||!tile->card||Str(tile->card,L"type")!=L"system.media")return;auto data=app.model.mediaData;bool retry=!data||!Bool(data,L"available");if(!retry&&!NativeMediaSession(data))return;JsonObject request;Put(request,L"op",std::wstring(L"card-action"));Put(request,L"board",boardId);Put(request,L"cardId",Str(tile->card,L"id"));Put(request,L"kind",retry?std::wstring(L"media-retry"):kind);Put(request,L"sessionId",session.empty()?(data?Str(data,L"id"):L""):session);Put(request,L"trackId",track.empty()?(data?Str(data,L"trackId"):L""):track);Put(request,L"positionMs",value);if(kind==L"media-open")AllowSetForegroundWindow(app.parent);
    if(kind!=L"media-seek"){app.Request(request);return;}
    // The provider can reject a seek or report its old position unchanged.
    // Reconcile even when payload deduplication emits no new media-data event.
    auto owner=providerState;auto epoch=mediaSeekEpoch;
    auto reconcile=[owner,epoch](JsonObject const &){if(auto window=Live(owner);window&&window->mediaSeekEpoch==epoch&&window->mediaSeekKey.empty())window->DrawCards(true,L"system.media");};
    app.Request(request,reconcile);
}
inline bool Window::MediaPointer(UINT message,float x,float y){
    if(message==WM_CAPTURECHANGED){bool had=!mediaSeekKey.empty();if(had){CancelMediaSeek();DrawCards(true,L"system.media");}return had;}
    if(!mediaSeekKey.empty()){
        if(!MediaSeekCurrent()){CancelMediaSeek();DrawCards(true,L"system.media");return true;}
        auto tile=Find(mediaSeekKey);auto rect=CardBounds(tile->key);auto size=NativeCardGeometry::RenderContent(*tile,rect);float w=size.x,h=size.y,scale=(rect.right-rect.left)/w;auto data=app.model.mediaData;
        double duration=std::max(1.,Num(data,L"durationMs"));
        double ratio=NativeSlider::Fraction(NativeMediaSeekCenters(w,h),(x-rect.left)/scale);
        mediaSeekValue=std::clamp(ratio*duration,std::max(0.,Num(data,L"seekMinMs")),std::max(0.,Num(data,L"seekMaxMs")));
        bool released=message==WM_LBUTTONUP;
        auto slider=mediaSliders.find(tile->key);
        const bool retained=slider!=mediaSliders.end()&&static_cast<bool>(slider->second.root);
        if(retained)slider->second.Target(static_cast<float>(mediaSeekValue/duration),!released,slider->second.allowMotion);
        if(released){
            auto key=std::exchange(mediaSeekKey,L""),session=mediaSeekSession,identity=mediaSeekTrack;
            mediaSeekSession.clear();mediaSeekTrack.clear();ReleaseCapture();MediaSend(key,L"media-seek",mediaSeekValue,session,identity);
        }
        if(!retained)DrawCards(true,L"system.media");
        return true;
    }
    if(message!=WM_LBUTTONDOWN)return false;auto tile=Find(Hit(x,y));if(!tile||!tile->card||Str(tile->card,L"type")!=L"system.media"||Num(tile->card,L"rows",2)<=1||Num(app.model.mediaData,L"durationMs")<=0)return false;
    auto rect=CardBounds(tile->key);auto size=NativeCardGeometry::RenderContent(*tile,rect);float w=size.x,h=size.y;auto track=NativeMediaSeekRect(w,h);auto point=NativeCardGeometry::Point(*tile,rect,x,y);float ty=point.y,tx=point.x;
    if(tx<track.left||tx>track.right||ty<track.top||ty>track.bottom)return false;
    // A read-only capsule consumes its own hit area; it must not start a card drag.
    if(!NativeMediaSeekSupported(*tile,app.model.mediaData))return true;
    Select(tile->key);++mediaSeekEpoch;mediaSeekKey=tile->key;mediaSeekSession=Str(app.model.mediaData,L"id");mediaSeekTrack=Str(app.model.mediaData,L"trackId");SetCapture(hwnd);MediaPointer(WM_MOUSEMOVE,x,y);return true;
}
inline bool Window::MediaKey(UINT key){
    if(GetKeyState(VK_CONTROL)&0x8000)return false;
    auto tile=Find(focusKey);if(!tile||!tile->card||Str(tile->card,L"type")!=L"system.media")return false;auto data=app.model.mediaData;
    bool compact=Num(tile->card,L"rows",2)==1;if(compact&&mediaControlFocus!=0&&mediaControlFocus!=3)mediaControlFocus=3;
    if(key==VK_TAB){if(compact)mediaControlFocus=mediaControlFocus==3?0:3;else{mediaControlFocus=(mediaControlFocus+((GetKeyState(VK_SHIFT)&0x8000)?4:1))%5;if(mediaControlFocus==1&&!NativeMediaSeekSupported(*tile,data))mediaControlFocus=2;}DrawCards(true,L"system.media");return true;}
    if(mediaControlFocus==1&&(key==VK_LEFT||key==VK_RIGHT||key==VK_PRIOR||key==VK_NEXT||key==VK_HOME||key==VK_END)){
        if(!NativeMediaSeekSupported(*tile,data))return true;
        double value=NativeMediaPosition(data)+(key==VK_LEFT?-5000:key==VK_RIGHT?5000:key==VK_PRIOR?30000:-30000);if(key==VK_HOME)value=Num(data,L"seekMinMs");if(key==VK_END)value=Num(data,L"seekMaxMs");value=std::clamp(value,std::max(0.,Num(data,L"seekMinMs")),std::max(0.,Num(data,L"seekMaxMs")));MediaSend(tile->key,L"media-seek",value);return true;}
    if(key==VK_RETURN||key==VK_SPACE){MediaSend(tile->key,mediaControlFocus==2?L"media-previous":mediaControlFocus==3?L"media-toggle":mediaControlFocus==4?L"media-next":L"media-open");return true;}return false;
}
inline void Window::SyncMediaSliders(){
    auto board=app.model.Find(boardId);
    if(!pageLayer||!board||sessionPaused||GridEditing()){ClearMediaSliders();return;}
    auto data=app.model.mediaData;
    double duration=Num(data,L"durationMs");
    if(duration<=0||!NativeMediaSession(data)){ClearMediaSliders();return;}
    if(!mediaSeekKey.empty()&&!MediaSeekCurrent())CancelMediaSeek();
    auto &compositor=app.graphics.compositor;
    Preview70Theme theme{NativeMusicDark(app)};
    std::optional<bool> motion;
    std::set<std::wstring> live;
    for(auto const &tile:board->tiles){
        if(live.size()>=8)break;
        if(!tile.card||Str(tile.card,L"type")!=L"system.media"||Num(tile.card,L"rows",2)<=1)continue;
        auto rect=CardBounds(tile.key);
        if(rect.right<=0||rect.bottom<=0||rect.left>=width||rect.top>=height)continue;
        auto size=NativeCardGeometry::RenderContent(tile,rect);
        auto track=NativeMediaSeekCenters(size.x,size.y);
        if(track.right<=track.left)continue;
        float scale=(rect.right-rect.left)/size.x;
        D2D1_RECT_F centers{rect.left+track.left*scale,rect.top+track.top*scale,
            rect.left+track.right*scale,rect.top+track.bottom*scale};
        bool pressing=mediaSeekKey==tile.key;
        double position=pressing?mediaSeekValue:NativeMediaPosition(data);
        if(!motion)motion=NativeMotion(app.model);
        auto &slider=mediaSliders[tile.key];
        slider.Sync(compositor,pageLayer,centers,{0,0,width,height},dpi/96,
            static_cast<float>(position/duration),NativeMediaSeekSupported(tile,data),pressing,*motion,theme.SectionFilm(),theme.Accent(),NativeMediaSliderRadius*scale);
        if(slider.root)slider.root.IsVisible(!DragSourceHidden(tile.key)&&!DropMotionOwns(tile.key));
        live.insert(tile.key);
    }
    for(auto it=mediaSliders.begin();it!=mediaSliders.end();){
        if(!live.contains(it->first)){it->second.Release();it=mediaSliders.erase(it);}else ++it;
    }
}
inline void Window::ClearMediaTitles(){
    for(auto &[_,v]:mediaTitles){if(v.visual)v.visual.StopAnimation(L"Offset");if(v.clip)if(auto parent=v.clip.Parent())parent.Children().Remove(v.clip);}mediaTitles.clear();
}
inline void Window::SyncMediaTitles(){
    if(!pageLayer||GridEditing()||sessionPaused||!NativeMotion(app.model)||!NativeMediaPlaying(app.model.mediaData)){ClearMediaTitles();return;}auto board=app.model.Find(boardId);if(!board){ClearMediaTitles();return;}
    std::set<std::wstring> live;size_t used=0;auto title=NativeMediaDisplayLine(app.model.mediaData);if(title.size()>512)title.resize(512);
    for(auto const &tile:board->tiles){if(!tile.card||Str(tile.card,L"type")!=L"system.media"||!Bool(tile.card.GetNamedObject(L"settings",JsonObject{}),L"marqueeTitle",true)||live.size()>=8)continue;
        auto rect=CardBounds(tile.key);auto size=NativeCardGeometry::RenderContent(tile,rect);float w=size.x,h=size.y;bool compact=Num(tile.card,L"rows",2)==1;if(w<200&&!compact)continue;auto box=NativeMediaTitleRect(w,h,compact);
        float sx=(rect.right-rect.left)/w,sy=(rect.bottom-rect.top)/h,ratio=sx*dpi/96,ratioY=sy*dpi/96,viewport=box.right-box.left,textHeight=box.bottom-box.top;
        float font=NativeCardType::Font(NativeMediaTitleFont(w,compact),NativeCardType::ReadabilityFloor(RootUnit()),std::min(sx,sy));
        auto line=NativeCardMeasure(app.graphics,L"Mg国",font,600);if(line.line>textHeight&&line.line>0)font*=textHeight/line.line;
        com_ptr<IDWriteTextLayout> measure;check_hresult(app.graphics.text->CreateTextLayout(title.c_str(),static_cast<UINT32>(title.size()),app.graphics.Format(font,false,600),65536,32,measure.put()));DWRITE_TEXT_METRICS metric{};measure->GetMetrics(&metric);float textWidth=metric.widthIncludingTrailingWhitespace+3;if(textWidth<=viewport||textWidth>1024)continue;
        // Keep text at physical-pixel density. Under memory pressure use the
        // normal vector/ellipsis painter instead of upscaling a smaller raster.
        float period=textWidth+28,renderWidth=period*2,pw=std::ceil(renderWidth*ratio),ph=std::ceil(textHeight*ratioY);size_t bytes=static_cast<size_t>(pw)*static_cast<size_t>(ph)*4;if(bytes>1024*1024||used+bytes>2*1024*1024)continue;used+=bytes;live.insert(tile.key);
        auto key=title+L":"+std::to_wstring(viewport)+L":"+std::to_wstring(ratio)+L":"+std::to_wstring(ratioY)+L":"+std::to_wstring(font)+L":"+std::to_wstring(textHeight)+L":"+std::to_wstring(NativeMusicDark(app));auto &v=mediaTitles[tile.key];
        if(!v.clip){v.clip=app.graphics.compositor.CreateContainerVisual();v.visual=app.graphics.compositor.CreateSpriteVisual();v.clip.Children().InsertAtTop(v.visual);pageLayer.Children().InsertAtTop(v.clip);}
        v.clip.Offset({rect.left*dpi/96+box.left*ratio,rect.top*dpi/96+box.top*ratioY,0});v.clip.Size({viewport*ratio,textHeight*ratioY});v.clip.Clip(app.graphics.compositor.CreateInsetClip());
        v.clip.IsVisible(!DragSourceHidden(tile.key)&&!DropMotionOwns(tile.key));
        if(v.key==key)continue;v.visual.StopAnimation(L"Offset");v.pixels=app.graphics.composition.CreateDrawingSurface({pw,ph},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);auto interop=v.pixels.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> c;POINT origin{};check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),c.put_void(),&origin));
        try{c->SetDpi(96*ratio,96*ratioY);c->SetTransform(D2D1::Matrix3x2F::Translation(origin.x/ratio,origin.y/ratioY));c->Clear(D2D1::ColorF(0,0));NativePaint p(c.get(),app.graphics,Preview70Theme::systemDark);NativeMusicInk(app,p);p.cardTypography=false;NativeMusicText(p,app,tile,title,{0,0,textWidth,textHeight},font,600);NativeMusicText(p,app,tile,title,{period,0,period+textWidth,textHeight},font,600);check_hresult(interop->EndDraw());}catch(...){interop->EndDraw();throw;}
        v.visual.Brush(app.graphics.compositor.CreateSurfaceBrush(v.pixels));v.visual.Size({pw,ph});v.visual.Offset({0,0,0});auto motion=app.graphics.compositor.CreateVector3KeyFrameAnimation();motion.InsertKeyFrame(0,{0,0,0});motion.InsertKeyFrame(1,{-period*ratio,0,0},app.graphics.compositor.CreateLinearEasingFunction());motion.Duration(std::chrono::milliseconds(static_cast<int>(period/16*1000)));motion.IterationBehavior(AnimationIterationBehavior::Forever);v.visual.StartAnimation(L"Offset",motion);v.key=key;v.bytes=bytes;
    }
    for(auto it=mediaTitles.begin();it!=mediaTitles.end();)if(!live.contains(it->first)){if(it->second.visual)it->second.visual.StopAnimation(L"Offset");if(auto parent=it->second.clip.Parent())parent.Children().Remove(it->second.clip);it=mediaTitles.erase(it);}else ++it;
}
