#pragma once
// Only visible windows retain DWM relationships. The same live thumbnail
// follows its card throughout the short close reflow, without taking screenshots.
inline NativePreviewMotion::Layout NativePopup::DockPreviewLayout(JsonObject const &payload,RECT work,JsonArray const &windows)
{
    previewWork=work;
    auto anchor=payload.GetNamedObject(L"desiredPosition");
    POINT point{static_cast<LONG>(Num(anchor,L"x")),static_cast<LONG>(Num(anchor,L"y"))};
    std::vector<SIZE> sizes;
    sizes.reserve(std::min(windows.Size(),256u));
    for(UINT i=0;i<windows.Size()&&i<256;++i){
        auto source=reinterpret_cast<HWND>(static_cast<INT_PTR>(Num(windows.GetAt(i).GetObject(),L"hwnd")));
        auto size=NativePreviewMotion::WindowSize(source);
        auto measured=previewMeasurements.find(source);
        if(measured!=previewMeasurements.end()&&measured->second.observed.cx==size.cx&&measured->second.observed.cy==size.cy){
            sizes.push_back(measured->second.source);
            continue;
        }
        // Query without opening a DWM relationship. Defer offscreen rows
        // until they are scrolled into view.
        SIZE actual{};
        if(previewGraphics&&i<NativePreviewMotion::LiveThumbnailLimit){
            actual=NativeSharedPreview::DwmSharedThumbnailApi::Instance().SourceSize(source);
            if(actual.cx>0&&actual.cy>0)previewMeasurements[source]={size,actual};
        }
        sizes.push_back(actual.cx>0&&actual.cy>0?actual:size);
    }
    return NativePreviewMotion::Place(work,point,Str(payload,L"alignX"),Str(payload,L"alignY"),dpi/96,sizes,DockMediaPreview());
}

inline void NativePopup::LayoutDockMediaPreview()
{
    auto media=Data().GetNamedObject(L"dockMedia");
    bool playing=Bool(media,L"playing");
    float size=std::max(0.f,std::min({32.f,(width-28)/3,height-16}));
    constexpr float gap=5.f;
    float x=(width-3*size-2*gap)/2,y=height-NativePreviewMotion::Gap-size;
    const auto track=Str(media,L"trackId");
    rows.clear();
    focus=-1;
    auto add=[&](std::wstring_view action,std::wstring label,std::wstring glyph,bool enabled){
        PopupRow row;
        row.action=action;
        row.id=row.key=row.action+L":"+track;
        row.label=std::move(label);
        row.detail=std::move(glyph);
        row.control=L"button";
        row.enabled=enabled&&size>=14;
        row.offscreen=size<14;
        row.rect={x,y,x+size,y+size};
        rows.push_back(std::move(row));
        x+=size+gap;
    };
    add(L"media-previous",Ui(L"上一曲",L"Previous track"),L"skip-back",Bool(media,L"canPrevious"));
    add(L"media-toggle",playing?Ui(L"暂停",L"Pause"):Ui(L"播放",L"Play"),
        playing?L"pause":L"play",Bool(media,playing?L"canPause":L"canPlay"));
    add(L"media-next",Ui(L"下一曲",L"Next track"),L"skip-forward",Bool(media,L"canNext"));
}

inline void NativePopup::BuildDockPreviewRows()
{
    hover=-1;previewPressed.clear();
    if(DockMediaPreview()){ClearTaskPreviews();LayoutDockMediaPreview();return;}
    auto windows=Data().GetNamedArray(L"windows",JsonArray{});
    auto focused=focus>=0&&focus<static_cast<int>(rows.size())?rows[focus].key:L"";
    std::map<HWND,std::wstring> previousSources;
    for(auto const &row:rows)if(row.control==L"dock-preview")previousSources[reinterpret_cast<HWND>(static_cast<INT_PTR>(_wcstoi64(row.handle.c_str(),nullptr,10)))]=row.key;
    rows.clear();focus=-1;std::vector<HWND> live;
    for(UINT i=0;i<windows.Size()&&i<256;i++){
        auto item=windows.GetAt(i).GetObject();auto identity=Str(item,L"nativeWindowId");
        PopupRow row;row.handle=std::to_wstring(static_cast<long long>(Num(item,L"hwnd")));
        row.id=L"window:"+row.handle;row.key=row.id+L"\n"+identity;
        auto source=reinterpret_cast<HWND>(static_cast<INT_PTR>(_wcstoi64(row.handle.c_str(),nullptr,10)));live.push_back(source);
        // The provider generation distinguishes HWND reuse even within the same
        // process/thread and dimensions. Never transfer its live relationship.
        if(auto previous=previousSources.find(source);previous!=previousSources.end()&&previous->second!=row.key){
            if(auto thumbnail=previewThumbnails.items.find(source);thumbnail!=previewThumbnails.items.end()){thumbnail->second.Clear();previewThumbnails.items.erase(thumbnail);}
            previewCards.Erase(source);
        }
        row.label=Str(item,L"title");row.control=L"dock-preview";row.action=L"focus";
        if(!identity.empty()&&row.key==focused)focus=static_cast<int>(rows.size());rows.push_back(row);
        PopupRow close;close.id=L"close:"+row.handle;close.key=close.id+L"\n"+identity;close.handle=row.handle;
        close.label=Ui(L"关闭",L"Close");close.action=L"close";close.control=L"dock-preview-close";
        if(!identity.empty()&&close.key==focused)focus=static_cast<int>(rows.size());rows.push_back(std::move(close));
    }
    std::erase_if(previewThumbnails.items,[&](auto const &item){return std::find(live.begin(),live.end(),item.first)==live.end();});
    previewCards.Prune(live);previewSourcesDirty=true;LayoutDockPreviewRows();
}

inline void NativePopup::LayoutDockPreviewRows()
{
    using namespace NativePreviewMotion;
    float finalHeight=(previewLayout.bounds.bottom-previewLayout.bounds.top)*96/dpi;
    previewScroll=std::clamp(previewScroll,0.f,std::max(0.f,previewLayout.contentHeight-finalHeight));
    for(size_t i=0;i<rows.size()/2;++i){
        auto &row=rows[i*2];
        auto &close=rows[i*2+1];
        if(i>=previewLayout.cards.size()){row.offscreen=close.offscreen=true;continue;}
        auto rect=previewLayout.cards[i].rect;
        rect.top-=previewScroll;rect.bottom-=previewScroll;
        if(auto from=previewResize.origins.find(row.id);from!=previewResize.origins.end()){
            float move=1-previewResize.progress;
            float dx=(from->second.x-rect.left)*move,dy=(from->second.y-rect.top)*move;
            rect.left+=dx;rect.right+=dx;rect.top+=dy;rect.bottom+=dy;
        }
        row.rect=rect;
        close.rect=CloseBounds(rect);
        row.offscreen=rect.bottom<=Gap||rect.top>=height-Gap||rect.right<=Gap||rect.left>=width-Gap;
        close.offscreen=row.offscreen||close.rect.bottom<=Gap||close.rect.top>=height-Gap||
            close.rect.right<=Gap||close.rect.left>=width-Gap;
    }
}

inline bool NativePopup::ScrollDockPreview(float scroll)
{
    using namespace NativePreviewMotion;
    if(!DockWindowPreview()||!visible||dismissing)return false;
    if(previewResize.Active())TickDockPreviewResize(previewResize.started+ResizeDuration);
    float viewportHeight=(previewLayout.bounds.bottom-previewLayout.bounds.top)*96/dpi;
    float next=std::clamp(scroll,0.f,std::max(0.f,previewLayout.contentHeight-viewportHeight));
    if(next==previewScroll)return false;
    if(opening)ResetPanelMotion(false);
    hover=-1;
    interactionVisual.Release(popupRoot);
    previewScroll=next;
    LayoutDockPreviewRows();
    Draw();
    return true;
}

inline void NativePopup::PositionDockPreview(RECT bounds,bool retainHost)
{
    LONG w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
    float scale=dpi/96;
    float oldX=contentX,oldY=contentY;
    width=w/scale;
    height=h/scale;
    RECT previous{};
    LONG x=0,y=0;
    if(retainHost){
        previous=previewResize.painted;
        x=bounds.left-previewResize.host.left;
        y=bounds.top-previewResize.host.top;
        previewResize.painted=bounds;
    }else{
        GetWindowRect(hwnd,&previous);
        if(!EqualRect(&previous,&bounds))
            SetWindowPos(hwnd,nullptr,bounds.left,bounds.top,w,h,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOOWNERZORDER);
        popupRoot.Size({static_cast<float>(w),static_cast<float>(h)});
        popupScene.Size({static_cast<float>(w),static_cast<float>(h)});
    }
    contentX=x/scale;
    contentY=y/scale;
    if(contentX!=oldX||contentY!=oldY)visual.Offset({static_cast<float>(x),static_cast<float>(y),0});
    if(DockMediaPreview()&&(!EqualRect(&previous,&bounds)||contentX!=oldX||contentY!=oldY)){
        int radius=static_cast<int>(2*MaterialRadius()*scale);
        auto region=NativeCornerGeometry::GuardedRegion(x,y,x+w+1,y+h+1,radius,radius);
        if(region&&!SetWindowRgn(hwnd,region,FALSE))DeleteObject(region);
    }
}

inline void NativePopup::ResetDockPreviewResize()
{
    if(!previewResize.Active())return;
    if(hwnd)KillTimer(hwnd,DockPreviewResizeTimer);
    if(previewResize.frames)previewResize.frames->stopped=true;
    previewResize={};
}

inline void NativePopup::TickDockPreviewResize(NativePreviewMotion::ResizeClock::time_point now)
{
    if(!previewResize.Active()||NativeRenderScope::busy)return;
    if(!visible||dismissing||!hwnd){ResetDockPreviewResize();return;}
    auto bounds=previewLayout.bounds;
    auto elapsed=now-previewResize.started;
    if(elapsed>=NativePreviewMotion::ResizeDuration){
        ResetDockPreviewResize();
    }else{
        float t=NativeInteractionMotion::Progress(std::chrono::duration<float>(elapsed)/NativePreviewMotion::ResizeDuration);
        previewResize.progress=t;
        auto lerp=[t](LONG from,LONG to){return std::lround(std::lerp(static_cast<float>(from),static_cast<float>(to),t));};
        auto from=previewResize.from;
        bounds={lerp(from.left,bounds.left),lerp(from.top,bounds.top),
                lerp(from.right,bounds.right),lerp(from.bottom,bounds.bottom)};
    }
    PositionDockPreview(bounds,previewResize.Active());
    LayoutDockPreviewRows();
    Draw();
}

inline void NativePopup::UpdateDockPreviewList(JsonArray const &windows,JsonObject const &payload,RECT work)
{
    auto data=Data();
    auto oldCount=data.GetNamedArray(L"windows").Size();
    auto next=DockPreviewLayout(payload,work,windows);
    bool sameBounds=EqualRect(&previewLayout.bounds,&next.bounds);
    if(sameBounds&&windows.Size()==oldCount){
        previewLayout=std::move(next);
        data.Insert(L"windows",windows);
        packet.Insert(L"payload",payload);
        BuildDockPreviewRows();
        Draw();
        return;
    }

    RECT current=ContentScreenRect(),host{};
    GetWindowRect(hwnd,&host);
    // Keep the HWND and its drawing surface stable while the visible region and
    // clipped preview children move. A second close starts at the presented frame.
    bool withinHost=next.bounds.left>=host.left&&next.bounds.top>=host.top&&
        next.bounds.right<=host.right&&next.bounds.bottom<=host.bottom;
    bool animate=windows.Size()<oldCount&&NativeMotion(app.model)&&!opening&&withinHost;
    ResetDockPreviewResize();
    if(animate){
        previewResize.from=current;
        previewResize.host=host;
        previewResize.painted=current;
        previewResize.raster={host.right-host.left,host.bottom-host.top};
        previewResize.progress=0;
        for(auto const &row:rows)if(row.control==L"dock-preview")
            previewResize.origins.emplace(row.id,float2{row.rect.left,row.rect.top});
        previewResize.started=NativePreviewMotion::ResizeClock::now();
        previewResize.frames=NativePreviewMotion::ResizeFrames::Start(hwnd,DockPreviewFrameMessage,
            previewResize.started+NativePreviewMotion::ResizeDuration);
        if(!previewResize.frames&&!SetTimer(hwnd,DockPreviewResizeTimer,16,nullptr))ResetDockPreviewResize();
    }
    if(opening)ResetPanelMotion(false);
    auto finalBounds=next.bounds;
    previewLayout=std::move(next);
    data.Insert(L"windows",windows);
    packet.Insert(L"payload",payload);

    auto bounds=previewResize.Active()?current:finalBounds;
    float scale=dpi/96;
    float finalHeight=(finalBounds.bottom-finalBounds.top)/scale;
    auto align=Str(payload,L"alignY");
    auto anchor=payload.GetNamedObject(L"desiredPosition");
    previewOrigin={static_cast<float>((Num(payload,L"previewAnchorX",Num(anchor,L"x"))-finalBounds.left)/scale),
                   align==L"End"?finalHeight:align==L"Start"?0.f:static_cast<float>((Num(payload,L"previewAnchorY",Num(anchor,L"y"))-finalBounds.top)/scale)};
    PositionDockPreview(bounds,previewResize.Active());
    BuildDockPreviewRows();
    Draw();
}

inline void NativePopup::PaintDockMediaPreview(ID2D1DeviceContext *c)
{
    NativePaint p(c,app.graphics,dark);
    auto &theme=p.theme;
    auto panel=MaterialBounds();
    auto ink=theme.Ink(),muted=theme.MaterialMuted();
    const float radius=MaterialRadius();
    p.Material(panel,NativeMaterial::Card,Glass(),radius,false);
    NativeContour::RoundedLayer boundary(app.graphics,c,panel,radius);
    if(dockMediaCover){
        auto size=dockMediaCover->GetSize();
        float zoom=std::max(width/size.width,height/size.height);
        float sourceWidth=width/zoom,sourceHeight=height/zoom;
        float x=(size.width-sourceWidth)/2,y=(size.height-sourceHeight)/2;
        D2D1_RECT_F crop{x,y,x+sourceWidth,y+sourceHeight};
        auto shade=D2D1::ColorF(dark?0x141820:0xf7f8fa);
        D2D1_GRADIENT_STOP stops[]={{0,{shade.r,shade.g,shade.b,.03f}},
            {.32f,{shade.r,shade.g,shade.b,dark?.12f:.18f}},
            {.62f,{shade.r,shade.g,shade.b,.90f}},{1,shade}};
        com_ptr<ID2D1GradientStopCollection> colors;
        check_hresult(c->CreateGradientStopCollection(stops,static_cast<UINT>(std::size(stops)),colors.put()));
        com_ptr<ID2D1LinearGradientBrush> veil;
        check_hresult(c->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0,0},{0,height}),colors.get(),veil.put()));
        c->DrawBitmap(dockMediaCover.get(),panel,1.f,D2D1_INTERPOLATION_MODE_LINEAR,crop);
        c->FillRectangle(panel,veil.get());
        ink=D2D1::ColorF(dark?0xffffff:0x171a20);
        muted=D2D1::ColorF(dark?0xf1f4f9:0x444b56);
    }
    auto media=Data().GetNamedObject(L"dockMedia");
    constexpr float padding=14.f;
    if(width>2*padding&&height>78){
        float y=height-87;
        if(!dockMediaCover)p.Icon(L"music",{padding,15,padding+20,35},muted);
        p.Text(Str(media,L"title"),{padding,y,width-padding,y+25},14.f,ink,600);
        p.Text(Str(media,L"artist"),{padding,y+25,width-padding,y+44},11.f,muted);
    }
    for(size_t i=0;i<rows.size();++i){
        auto const &row=rows[i];
        if(row.offscreen)continue;
        auto bounds=row.rect;
        bool primary=i==1&&row.enabled;
        auto color=ink;
        if(!row.enabled)color.a=.35f;
        bool hot=hover==static_cast<int>(i);
        if(primary||hot){
            auto film=dockMediaCover?D2D1::ColorF(dark?0xffffff:0x171a20,dark?(hot?.26f:.17f):(hot?.13f:.08f)):theme.Film(hot);
            p.Fill(bounds,film,8);
        }
        float x=(bounds.left+bounds.right)/2,y=(bounds.top+bounds.bottom)/2;
        p.Icon(row.detail,{x-8,y-8,x+8,y+8},color);
    }
}

inline void NativePrepareDockPreviewCards(NativePopup &p){
    using namespace NativePreviewMotion;if(!p.popupRoot)return;
    float unit=p.dpi/96;float2 origin{p.contentX*unit,p.contentY*unit};
    p.previewCards.Begin(p.PopupCompositor(),p.popupRoot,CardPixels({0,0,p.width,p.height},unit,origin));
    std::vector<HWND> live;size_t reserved=0;
    for(size_t i=0;i<p.rows.size();i+=2)if(!p.rows[i].offscreen){auto box=CardPixels(p.rows[i].rect,unit,origin);size_t bytes=size_t(std::max(0L,box.right-box.left))*std::max(0L,box.bottom-box.top)*4;if(bytes>SurfaceBudget-reserved)continue;reserved+=bytes;live.push_back(reinterpret_cast<HWND>(static_cast<INT_PTR>(_wcstoi64(p.rows[i].handle.c_str(),nullptr,10))));}
    // Relationships own native children of these pose parents. Retire them
    // before pruning a parent (including a visible over-budget fallback card).
    std::erase_if(p.previewThumbnails.items,[&](auto const &item){return std::find(live.begin(),live.end(),item.first)==live.end();});
    p.previewCards.Prune(live);
    for(size_t i=0;i<p.rows.size();i+=2)if(!p.rows[i].offscreen){auto source=reinterpret_cast<HWND>(static_cast<INT_PTR>(_wcstoi64(p.rows[i].handle.c_str(),nullptr,10)));if(std::find(live.begin(),live.end(),source)!=live.end())p.previewCards.Place(p.PopupCompositor(),source,CardPixels(p.rows[i].rect,unit,origin),CardRadius*unit);}
}
inline void NativePopup::SyncDockPreviewPose(){
    if(!DockWindowPreview())return;
    auto source=[&](int index){if(index<0||index>=static_cast<int>(rows.size()))return HWND{};auto const &row=rows[index];return reinterpret_cast<HWND>(static_cast<INT_PTR>(_wcstoi64(row.handle.c_str(),nullptr,10)));};
    auto pressed=std::find_if(rows.begin(),rows.end(),[&](auto const &row){return row.id==previewPressed;});
    previewCards.Pose(source(hover),pressed==rows.end()?HWND{}:source(static_cast<int>(pressed-rows.begin())),source(focus),
        visible&&!dismissing&&NativeMotion(app.model)&&!NativeLowPower(app.model));
}
inline void NativePaintDockPreviewCard(NativePopup &popup,ID2D1DeviceContext *context,size_t index){
    using namespace NativePreviewMotion;auto &rows=popup.rows;auto focus=popup.focus;auto dark=popup.dark;auto &app=popup.app;auto &previewThumbnails=popup.previewThumbnails;auto &dockPreviewIcon=popup.dockPreviewIcon;auto &previewSvg=popup.previewSvg;
        auto const &row=rows[index];auto r=row.rect;
        NativePaint p(context,app.graphics,dark);auto &theme=p.theme;
        bool active=focus==static_cast<int>(index);p.Fill(r,theme.Surface(),CardRadius);
        auto image=ImageBounds(r);float x=(image.left+image.right)/2,y=(image.top+image.bottom)/2;
        auto source=reinterpret_cast<HWND>(static_cast<INT_PTR>(_wcstoi64(row.handle.c_str(),nullptr,10)));
        if(!previewThumbnails.Live(source)&&image.bottom-image.top>=24){
            if(dockPreviewIcon)NativeContainedRasterIcon(context,dockPreviewIcon.get(),{x-16,y-16,x+16,y+16});
            else p.Icon(L"app-window",{x-11,y-11,x+11,y+11},theme.Muted());
        }
        auto close=CloseBounds(r);D2D1_RECT_F title{r.left+10,image.bottom,close.left-4,r.bottom};
        auto text=p.CardTextLayout(row.label,title,NativePanelType::Body,500,DWRITE_TEXT_ALIGNMENT_CENTER);
        if(text)context->DrawTextLayout(NativePaint::CardTextOrigin(text.get(),title),text.get(),p.Color(active?theme.Accent():theme.Ink()),D2D1_DRAW_TEXT_OPTIONS_CLIP);
        if(index+1<rows.size()&&!rows[index+1].offscreen){auto box=rows[index+1].rect;float cx=(box.left+box.right)/2,cy=(box.top+box.bottom)/2,half=std::min(7.f,(box.bottom-box.top)/2);previewSvg.Draw(context,L"IoClose",{cx-half,cy-half,cx+half,cy+half},focus==static_cast<int>(index+1)?theme.Accent():theme.Ink());}
}
inline void NativeRenderDockPreviewCards(NativePopup &popup){
    using namespace NativePreviewMotion;if(!popup.popupRoot)return;
    float unit=popup.dpi/96;
    for(size_t i=0;i<popup.rows.size();i+=2){auto const &row=popup.rows[i];if(row.offscreen)continue;auto source=reinterpret_cast<HWND>(static_cast<INT_PTR>(_wcstoi64(row.handle.c_str(),nullptr,10)));auto found=popup.previewCards.items.find(source);if(found==popup.previewCards.items.end())continue;
        popup.previewCards.Paint(found->second,popup.PopupDrawingDevice(),popup.dpi,[&](auto dc,POINT offset){dc->SetTransform(D2D1::Matrix3x2F::Translation(offset.x/unit-row.rect.left,offset.y/unit-row.rect.top));NativePaintDockPreviewCard(popup,dc,i);});
    }
    popup.SyncDockPreviewPose();
}
inline void NativePopup::PaintDockPreview(ID2D1DeviceContext *c,bool includeRetained)
{
    if(DockMediaPreview()){PaintDockMediaPreview(c);return;}
    using namespace NativePreviewMotion;if(width<=2*Gap||height<=2*Gap)return;
    c->PushAxisAlignedClip({Gap,Gap,width-Gap,height-Gap},D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    // Retained cards were painted before the main target's BeginDraw. Avoid
    // nested Composition drawing sessions; only budget fallback uses this plane.
    for(size_t i=0;i<rows.size();i+=2)if(!rows[i].offscreen){auto source=reinterpret_cast<HWND>(static_cast<INT_PTR>(_wcstoi64(rows[i].handle.c_str(),nullptr,10)));auto retained=previewCards.items.find(source);if(includeRetained||!popupRoot||retained==previewCards.items.end()||!retained->second.pixels)NativePaintDockPreviewCard(*this,c,i);}
    c->PopAxisAlignedClip();
}

inline void NativePopup::UpdateDockPreviewThumbnails()
{
    using namespace NativePreviewMotion;
    NativePrepareDockPreviewCards(*this);
    if(!previewGraphics||!previewGraphics->ready){
        previewThumbnails.Clear();
        taskPreviewBytes=0;
        NativeRenderDockPreviewCards(*this);return;
    }
    const float unit=dpi/96;
    const float2 origin{contentX*unit,contentY*unit};
    auto viewport=CardPixels({0,0,width,height},unit,origin);
    std::array<NativeSharedPreview::ThumbnailSlot,LiveThumbnailLimit> slots{};
    size_t count=0;
    for(size_t i=0;i<previewLayout.cards.size()&&i*2<rows.size();++i){
        const auto& row=rows[i*2];
        if(row.offscreen)continue;
        auto image=CardPixels(ImageBounds(row.rect),unit,origin);
        RECT visible{};
        if(!IntersectRect(&visible,&image,&viewport))continue;
        auto source=reinterpret_cast<HWND>(static_cast<INT_PTR>(_wcstoi64(row.handle.c_str(),nullptr,10)));
        slots[count++]={source,CardPixels(row.rect,unit,origin),image,previewLayout.cards[i].window,previewCards.Parent(source)};
        if(count==slots.size())break;
    }
    const auto candidates=std::span(slots).first(count);
    previewThumbnails.Sync(hwnd,previewGraphics,popupRoot,viewport,candidates,CardRadius*unit,
        SurfaceBudget,std::exchange(previewSourcesDirty,false));
    taskPreviewBytes=previewThumbnails.nominalBytes;
    NativeRenderDockPreviewCards(*this);

    // Only newly visible, previously estimated rows can need an aspect correction.
    if(opening||previewResize.Active()||previewMeasureQueued)return;
    for(auto const& slot:candidates){
        auto found=previewThumbnails.items.find(slot.window);
        if(found==previewThumbnails.items.end()||!found->second.frame)continue;
        auto actual=found->second.source;
        auto estimated=slot.observed;
        if(estimated.cx==actual.cx&&estimated.cy==actual.cy)continue;
        float expected=estimated.cx>0&&estimated.cy>0?estimated.cx/static_cast<float>(estimated.cy):16.f/9;
        if(std::abs(expected-actual.cx/static_cast<float>(actual.cy))*(slot.image.bottom-slot.image.top)<1.f)continue;
        if(previewMeasurements.size()>=256)previewMeasurements.clear();
        previewMeasurements[slot.window]={WindowSize(slot.window),actual};
        previewMeasureQueued=PostMessageW(hwnd,DockPreviewMeasureMessage,0,0)!=FALSE;
    }
}

struct NativePreview : NativePopup {
    NativeShell &shell;
    NativeBar *owner=nullptr;
    std::wstring itemId,windowStamp,ownerStamp,mediaStamp;
    float ownerDpi=96;
    bool openedByClick=false;
    bool coverPending=false,coverRequested=false;
    unsigned long long coverGeneration=0;
    std::shared_ptr<int> coverLifetime=std::make_shared<int>(0);
    explicit NativePreview(NativeShell &shell):NativePopup(shell.app),shell(shell){}
    ~NativePreview(){NativePopup::FinishHide();}

    bool ContainsPoint(POINT point)
    {
        if(!visible||dismissing||!hwnd)return false;
        auto rect=ContentScreenRect();
        if(PtInRect(&rect,point)){
            if(!openedByClick||DockMediaPreview())return true;
            POINT client=point;
            if(ScreenToClient(hwnd,&client)&&Hit(client.x*96/dpi,client.y*96/dpi)>=0)return true;
        }
        if(!owner)return false;
        if(openedByClick){
            POINT client=point;
            RECT bounds{};
            if(!GetWindowRect(owner->hwnd,&bounds)||!PtInRect(&bounds,point)||!ScreenToClient(owner->hwnd,&client))return false;
            int index=owner->Hit(client.x*96/owner->dpi,client.y*96/owner->dpi);
            return index>=0&&owner->rows[index].id==itemId;
        }
        auto found=std::find_if(owner->rows.begin(),owner->rows.end(),[&](auto const &row){return row.id==itemId;});
        if(found==owner->rows.end())return false;
        float scale=owner->dpi/96;auto r=found->rect;
        RECT anchor{owner->full.left+static_cast<LONG>(r.left*scale),owner->full.top+static_cast<LONG>(r.top*scale),
                    owner->full.left+static_cast<LONG>(r.right*scale),owner->full.top+static_cast<LONG>(r.bottom*scale)};
        return PtInRect(&anchor,point)||NativePreviewMotion::Bridge(point,anchor,rect,Str(owner->settings,L"position"));
    }

    bool ContainsCursor(){POINT point{};return GetCursorPos(&point)&&ContainsPoint(point);}
    void Hide(bool notify=true,bool restore=false)override
    {
        auto prior=std::exchange(owner,nullptr);
        openedByClick=false;
        ++coverGeneration;
        NativePopup::Hide(false,restore);
        if(prior){
            prior->menuOpen=false;
            POINT point{};
            if(!app.model.synthetic&&(!GetCursorPos(&point)||WindowFromPoint(point)!=prior->hwnd))
                prior->DockPointerLeft(true);
            prior->ScheduleHide();
        }
        (void)notify;
    }

    static std::wstring WindowsStamp(JsonArray const &windows)
    {
        std::wstring stamp;
        for(auto const &v:windows){
            auto row=v.GetObject();auto handle=static_cast<INT_PTR>(Num(row,L"hwnd"));
            auto size=NativePreviewMotion::WindowSize(reinterpret_cast<HWND>(handle));
            stamp+=std::to_wstring(handle)+L":"+Str(row,L"nativeWindowId")+L":"+(Bool(row,L"minimized")?L"m":L"n")+L":"+
                std::to_wstring(size.cx)+L"x"+std::to_wstring(size.cy)+L":"+Str(row,L"title")+L"\n";
        }
        return stamp;
    }
    static JsonObject Placement(NativeBar const &bar,int index)
    {
        auto r=bar.rows[index].rect;
        auto side=Str(bar.settings,L"position");
        float scale=bar.dpi/96;
        int margin=static_cast<int>(Num(bar.settings,L"margin")*scale);
        float iconX=bar.full.left+(r.left+r.right)*scale/2,iconY=bar.full.top+(r.top+r.bottom)*scale/2;
        int x=static_cast<int>(iconX),y=static_cast<int>(iconY);
        if(side==L"Left")x=bar.full.right+margin;
        else if(side==L"Right")x=bar.full.left-margin;
        else if(side==L"Top")y=bar.full.bottom+margin;
        else y=bar.full.top-margin;
        JsonObject payload,position;
        Put(position,L"x",x);Put(position,L"y",y);payload.Insert(L"desiredPosition",position);
        Put(payload,L"previewAnchorX",iconX);Put(payload,L"previewAnchorY",iconY);
        Put(payload,L"alignX",std::wstring(side==L"Left"?L"Start":side==L"Right"?L"End":L"Center"));
        Put(payload,L"alignY",std::wstring(side==L"Top"?L"Start":side==L"Bottom"?L"End":L"Center"));
        return payload;
    }

    JsonObject MediaRequest(wchar_t const *operation)const
    {
        auto media=Data().GetNamedObject(L"dockMedia");
        JsonObject request;
        Put(request,L"op",std::wstring(operation));
        Put(request,L"itemId",itemId);
        Put(request,L"sessionId",Str(media,L"id"));
        Put(request,L"trackId",Str(media,L"trackId"));
        return request;
    }

    void RequestCover()
    {
        if(!owner||!visible||dismissing||!DockMediaPreview()||coverPending||coverRequested||
           app.model.synthetic||app.popupCycles||measurement)return;
        coverRequested=coverPending=true;
        auto generation=coverGeneration;
        auto lifetime=std::weak_ptr<int>(coverLifetime);
        app.Request(MediaRequest(L"dock-media-artwork"),[this,lifetime,generation](JsonObject const &response){
            if(!lifetime.lock())return;
            coverPending=false;
            if(generation==coverGeneration&&visible&&!dismissing&&Bool(response,L"ok")){
                auto result=response.GetNamedObject(L"result",JsonObject{});
                dockMediaCover=DecodeNativeMediaArtwork(app.graphics,Str(result,L"base64"),dockMediaCoverBytes,384);
                if(dockMediaCover)Draw();
            }
            RequestCover();
        });
    }

    void Show(NativeBar &bar,int index,bool byClick,bool animate=true)
    {
        if(index<0||index>=static_cast<int>(bar.entries.size()))return;
        auto entry=bar.entries[index];
        auto media=!byClick?entry.GetNamedObject(L"dockMedia",nullptr):JsonObject{nullptr};
        auto windows=media?JsonArray{}:entry.GetNamedArray(L"windows",JsonArray{});
        if(!media&&!windows.Size())return;
        auto previous=std::exchange(owner,nullptr);
        NativePopup::FinishHide();
        if(previous&&previous!=&bar){previous->menuOpen=false;previous->ScheduleHide();}
        if(!media){
            auto icon=shell.icons.find(Str(entry,L"key"));
            if(icon!=shell.icons.end())dockPreviewIcon=icon->second.bitmap;
        }
        itemId=bar.rows[index].id;
        windowStamp=WindowsStamp(windows);
        mediaStamp=media?std::wstring(media.Stringify()):L"";
        ++coverGeneration;
        coverRequested=false;
        previewMotion=NativePreviewMotion::Read(bar.settings);
        previewSide=Str(bar.settings,L"position");
        ownerDpi=bar.dpi;
        bar.HideBarTooltip();
        auto payload=Placement(bar,index);
        ownerStamp=payload.Stringify();
        JsonObject request,data;
        Put(request,L"kind",std::wstring(L"@magic/dock-preview"));
        Put(request,L"token",std::wstring(L"local-dock-preview"));
        data.Insert(L"previewAnimate",JsonValue::CreateBooleanValue(animate));
        data.Insert(L"rows",JsonArray{});
        data.Insert(L"windows",windows);
        if(media){
            data.Insert(L"dockMedia",media);
            Put(data,L"title",Str(entry,L"label"));
        }
        data.Insert(L"dark",JsonValue::CreateBooleanValue(bar.dark));
        Put(data,L"language",Str(bar.data,L"language"));
        request.Insert(L"payload",payload);
        request.Insert(L"data",data);
        request.Insert(L"account",JsonObject{});
        NativePopup::Show(request);
        owner=&bar;
        openedByClick=byClick;
        bar.menuOpen=true;
        if(byClick&&!app.model.synthetic&&!app.popupCycles&&!measurement)
            outsidePointer.Start(hwnd,OutsidePointerMessage,[this](POINT point){return ContainsPoint(point);});
        RequestCover();
    }

    void Activate(int index)override
    {
        if(!owner||opening||dismissing||index<0||index>=static_cast<int>(rows.size()))return;
        auto row=rows[index];auto bar=owner;
        if(DockMediaPreview()){
            if(row.enabled){
                auto request=MediaRequest(L"dock-media-action");
                Put(request,L"kind",row.action);
                app.Request(request);
            }
            return;
        }
        auto found=std::find_if(bar->rows.begin(),bar->rows.end(),[&](auto const &r){return r.id==itemId;});
        if(found==bar->rows.end()){Hide();return;}
        int target=static_cast<int>(found-bar->rows.begin());
        bool close=row.action==L"close";
        if(!close)Hide(false);
        bar->Send(target,close?L"close-one":L"focus",_wcstoi64(row.handle.c_str(),nullptr,10));
    }
    void MiddleActivate(int index)override
    {
        if(!DockMediaPreview()&&index>=0&&index<static_cast<int>(rows.size()))Activate(index|1);
    }

    void Refresh()
    {
        if(!owner||!visible||dismissing)return;
        auto bar=owner;
        auto found=std::find_if(bar->rows.begin(),bar->rows.end(),[&](auto const &r){return r.id==itemId;});
        if(found==bar->rows.end()){Hide();return;}
        auto index=static_cast<int>(found-bar->rows.begin());
        bool mediaPreview=DockMediaPreview();
        auto entry=bar->entries[index];
        auto media=mediaPreview?entry.GetNamedObject(L"dockMedia",nullptr):JsonObject{nullptr};
        auto windows=mediaPreview?JsonArray{}:entry.GetNamedArray(L"windows",JsonArray{});
        if(mediaPreview?!media:!windows.Size()){Hide();return;}
        if(ownerDpi!=bar->dpi){Show(*bar,index,openedByClick,false);return;}

        auto stamp=WindowsStamp(windows);
        auto payload=Placement(*bar,index);
        auto placement=payload.Stringify();
        std::wstring updatedMedia=media?std::wstring(media.Stringify()):L"";
        if(stamp==windowStamp&&placement==ownerStamp&&dark==bar->dark&&updatedMedia==mediaStamp)return;
        auto anchor=payload.GetNamedObject(L"desiredPosition");
        POINT point{static_cast<LONG>(Num(anchor,L"x")),static_cast<LONG>(Num(anchor,L"y"))};
        MONITORINFO monitor{sizeof(monitor)};
        if(!GetMonitorInfoW(MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST),&monitor))return;
        if(stamp!=windowStamp)previewMeasurements.clear();
        windowStamp=std::move(stamp);
        ownerStamp=std::move(placement);
        dark=bar->dark;
        previewSide=Str(bar->settings,L"position");
        if(media&&updatedMedia!=mediaStamp){
            auto displayed=Data().GetNamedObject(L"dockMedia");
            if(Str(displayed,L"trackId")!=Str(media,L"trackId")||
               Bool(displayed,L"hasArtwork")!=Bool(media,L"hasArtwork")){
                dockMediaCover=nullptr;
                dockMediaCoverBytes=0;
                ++coverGeneration;
                coverRequested=false;
                previewPressed.clear();
            }
            Data().Insert(L"dockMedia",media);
            mediaStamp=std::move(updatedMedia);
        }
        UpdateDockPreviewList(windows,payload,monitor.rcWork);
        RequestCover();
    }
};
