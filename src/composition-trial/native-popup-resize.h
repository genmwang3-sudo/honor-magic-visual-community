#pragma once
// Reuses the notification/folder rounded morph. Two foreground rasters,
// one live material; one latest-only update slot and one finite cleanup timer.
struct NativePopupResize {
    static constexpr int Duration=240,TrayDuration=220,Timer=94;
    static constexpr size_t RasterBudget=8*1024*1024;
    static size_t ShadowBytes(NativePopup const &p){
        return NativeLowPower(p.app.model)?0:NativePanelShadow::Atlas{p.MaterialRadius(),p.dpi/96}.Bytes();
    }
    static bool Fits(NativePopup const &p,size_t oldBytes,size_t newBytes,size_t reserve){
        return oldBytes+newBytes+reserve+ShadowBytes(p)<=RasterBudget;
    }
    static size_t RasterBytes(float2 pixels,float scale){
        return static_cast<size_t>(std::ceil(pixels.x*scale))*static_cast<size_t>(std::ceil(pixels.y*scale))*4;
    }
    // Keep the complete preparation cover and reserve a full-resolution final
    // frame. Under pressure only the two short-lived foregrounds are reduced.
    static float ForegroundScale(float2 before,float2 after,size_t reserve,float unit,bool adaptive){
        const auto full=RasterBytes(before,1)+RasterBytes(after,1);
        if(reserve+full<=RasterBudget)return 1;
        if(!adaptive||reserve>=RasterBudget||!full)return 0;
        float minimum=std::min(1.f,1/unit);
        float scale=std::floor(64*std::sqrt(static_cast<float>(RasterBudget-reserve)/full))/64;
        for(;scale>minimum;scale-=1.f/64)
            if(reserve+RasterBytes(before,scale)+RasterBytes(after,scale)<=RasterBudget)return scale;
        return reserve+RasterBytes(before,minimum)+RasterBytes(after,minimum)<=RasterBudget?minimum:0;
    }
    int duration=Duration;std::vector<CompositionDrawingSurface> iconSurfaces;std::vector<SpriteVisual> icons;
    struct PowerFlow {
        float split=0,travel=0;
        bool opening=false;
    };
    NativeMorphFrame frame;
    SpriteVisual previous{nullptr},next{nullptr},powerTail{nullptr};
    InsetClip powerReveal{nullptr};
    RECT target{};size_t bytes=0;

    static std::optional<PowerFlow> TimerFlow(NativePopup const &p,std::wstring const &oldSelection,
                               D2D1_RECT_F oldDrawer,std::vector<PopupRow> const &oldRows,
                               float oldHeight)
    {
        bool opening=oldSelection.empty();
        // A drawer swap has two different anchors. Use the same retained
        // foreground transition as a Wi-Fi disclosure in that case.
        if(!opening&&!p.powerTimerSelection.empty())return std::nullopt;
        auto drawer=opening?p.PowerDrawerBounds():oldDrawer;
        if(p.kind==L"@magic/power-menu")
            return PowerFlow{drawer.top,drawer.bottom-drawer.top,opening};

        auto const &closed=opening?oldRows:p.rows;
        auto const &action=opening?p.powerTimerSelection:oldSelection;
        auto anchor=std::find_if(closed.begin(),closed.end(),[&](auto const &row){return row.action==action;});
        if(anchor==closed.end())return {};
        float split=drawer.top-2; // The gutter between the selected row and the drawer.
        float closedHeight=opening?oldHeight:p.height;
        if(split<100||split>closedHeight-16.f||std::abs(anchor->rect.bottom+2-split)>.5f)
            return {}; // The scroll clamp can move the anchor. Never blend two list positions.
        return PowerFlow{split,NativePopup::PowerDrawerSpace,opening};
    }

    void AnimatePowerFlow(NativePopup const &p,PowerFlow flow)
    {
        auto c=p.app.graphics.compositor;
        float unit=p.dpi/96;
        auto expanded=flow.opening?next:previous;
        auto closed=flow.opening?previous:next;
        previous.Opacity(1);
        next.Opacity(1);
        if(flow.travel<=0){
            previous.IsVisible(false);
            return;
        }

        float split=flow.split*unit,travel=flow.travel*unit;
        float expandedHeight=expanded.Size().y;
        // Use one foreground for each band. The drawer and the list tail
        // meet at the same moving seam, so underlying text cannot show through.
        auto upper=p.kind==L"@magic/power-menu"?closed:next;
        auto top=c.CreateSpriteVisual();
        top.Size(upper.Size());
        top.Offset(upper.Offset());
        top.Brush(upper.Brush());
        top.Clip(c.CreateInsetClip(0,0,0,std::max(0.f,top.Size().y-split)));
        frame.content.Children().InsertAtTop(top);

        closed.IsVisible(false);
        float openBottom=std::max(0.f,expandedHeight-split-travel);
        float closedBottom=std::max(0.f,expandedHeight-split);
        powerReveal=c.CreateInsetClip(0,split,0,flow.opening?closedBottom:openBottom);
        expanded.Clip(powerReveal);
        auto crop=c.CreateScalarKeyFrameAnimation();
        crop.InsertExpressionKeyFrame(0,L"this.StartingValue");
        crop.InsertKeyFrame(1,flow.opening?openBottom:closedBottom,NativeInteractionMotion::Ease(c));
        crop.Duration(std::chrono::milliseconds(duration));
        powerReveal.StartAnimation(L"BottomInset",crop);

        if(p.kind!=L"@magic/user-menu")return;
        powerTail=c.CreateSpriteVisual();
        powerTail.Brush(closed.Brush()); // The same closed-list pixels follow the shifting rows.
        powerTail.Size(closed.Size());
        powerTail.Clip(c.CreateInsetClip(0,split,0,0));
        powerTail.Offset({-10*unit,-10*unit+(flow.opening?0:travel),0});
        frame.content.Children().InsertAtTop(powerTail);
        NativeInteractionMotion::Vector(c,powerTail,L"Offset",{-10*unit,-10*unit+(flow.opening?travel:0),0},duration);
    }
    static void PlaceFinal(NativePopup &p,RECT target){
        // The power panel already sits at its final content offset inside
        // the modal scrim. The content frame never resizes the host HWND.
        if(p.kind==L"@magic/power-menu")return;
        if(p.trayHostFixed){MONITORINFO m{sizeof(m)};if(GetMonitorInfoW(MonitorFromWindow(p.hwnd,MONITOR_DEFAULTTONEAREST),&m)){p.PlaceTrayPanel(target,m.rcWork);return;}}
        if(!p.hwnd)return;int w=target.right-target.left,h=target.bottom-target.top;NativeLayerPosition(p.hwnd,target.left,target.top,w,h,SWP_NOACTIVATE);
        if(p.popupRoot)p.popupRoot.Size({static_cast<float>(w),static_cast<float>(h)});if(p.popupScene)p.popupScene.Size({static_cast<float>(w),static_cast<float>(h)});
        auto region=NativeCornerGeometry::GuardedRegion(0,0,w+1,h+1,static_cast<int>(2*p.MaterialRadius()*p.dpi/96),static_cast<int>(2*p.MaterialRadius()*p.dpi/96));if(!SetWindowRgn(p.hwnd,region,FALSE))DeleteObject(region);
    }
    void RestoreControls(NativePopup &p){
        if(p.refreshVisual&&p.refreshVisual.Parent()!=p.popupRoot){
            if(p.refreshVisual.Parent())p.refreshVisual.Parent().Children().Remove(p.refreshVisual);
            p.popupRoot.Children().InsertAtTop(p.refreshVisual);p.SyncRefreshFeedback();
        }
        for(auto &[id,toggle]:p.toggleVisuals)if(toggle.root&&toggle.root.Parent()!=p.popupRoot)toggle.Place(p.popupRoot);
        for(auto &[_,slider]:p.rangeVisuals)slider.Place(p.popupRoot);
    }
    void Release(NativePopup &p){
        RestoreControls(p);
        frame.Release();previous=nullptr;next=nullptr;powerTail=nullptr;powerReveal=nullptr;icons.clear();iconSurfaces.clear();bytes=0;
        if(p.visual)p.visual.IsVisible(true);if(p.materialVisual)p.materialVisual.IsVisible(true);
    }
    void Start(NativePopup &p,RECT before,RECT after,CompositionDrawingSurface const &old,size_t oldBytes,float oldHeight,float oldWidth,std::vector<PopupRow> const &oldRows={},bool oldList=false,SpriteVisual const &cover=nullptr,size_t reserve=0,std::optional<PowerFlow> power={}){
        target=after;bytes=oldBytes;duration=p.kind==L"@magic/system-tray"?TrayDuration:Duration;float unit=p.dpi/96;auto &g=p.app.graphics;auto c=g.compositor;
        RECT extent{std::min(before.left,after.left),std::min(before.top,after.top),std::max(before.right,after.right),std::max(before.bottom,after.bottom)};
        if(p.trayHostFixed||p.Modal())GetWindowRect(p.hwnd,&extent);
        else NativeLayerPosition(p.hwnd,extent.left,extent.top,extent.right-extent.left,extent.bottom-extent.top,SWP_NOACTIVATE);
        if(p.popupRoot)p.popupRoot.Size({static_cast<float>(extent.right-extent.left),static_cast<float>(extent.bottom-extent.top)});
        if(p.popupScene)p.popupScene.Size({static_cast<float>(extent.right-extent.left),static_cast<float>(extent.bottom-extent.top)});
        if(!p.Modal()){
            auto region=CreateRectRgn(0,0,extent.right-extent.left,extent.bottom-extent.top);
            if(!SetWindowRgn(p.hwnd,region,FALSE))DeleteObject(region);
        }
        float2 start{(oldWidth-20)*unit,(oldHeight-20)*unit},end{(p.width-20)*unit,(p.height-20)*unit};Preview70Theme theme{.dark=p.dark,.translucency=g.translucency};
        frame.Create(g,p.popupRoot,{std::max(start.x,end.x),std::max(start.y,end.y)},start,p.MaterialRadius()*unit,theme.Material(p.MaterialTier(),p.Glass()),p.dark,p.materialVisual?p.materialVisual.Brush():CompositionBrush{nullptr},unit,false);
        // The third raster reserve is only used by the prepared transaction.
        const size_t prepared=oldBytes+p.surfaceBytes+reserve;
        // If the frame cannot carry the shadow, use the normal final paint
        // instead of exposing a resize interval without a shadow.
        if(!Fits(p,oldBytes,p.surfaceBytes,reserve))throw std::runtime_error("Popup resize exceeds raster budget");
        if(!NativeLowPower(p.app.model)){
            if(!frame.shadow.Create(g,frame.root,start,p.MaterialRadius(),unit,p.dark,RasterBudget-prepared))
                throw std::runtime_error("Popup resize shadow unavailable");
            bytes+=frame.shadow.bytes;
        }
        frame.root.Offset({static_cast<float>(before.left-extent.left)+10*unit,static_cast<float>(before.top-extent.top)+10*unit,0});
        auto pixels=[&](CompositionDrawingSurface const &surface,float height,float width){
            auto v=c.CreateSpriteVisual();v.Size({width*unit,height*unit});v.Offset({-10*unit,-10*unit,0});
            auto brush=c.CreateSurfaceBrush(surface);brush.Stretch(CompositionStretch::Fill);v.Brush(brush);
            frame.content.Children().InsertAtTop(v);return v;
        };
        previous=pixels(old,oldHeight,oldWidth);next=pixels(p.surface,p.height,p.width);next.Opacity(0);
        if(p.refreshVisual){auto offset=p.refreshVisual.Offset();if(p.refreshVisual.Parent())p.refreshVisual.Parent().Children().Remove(p.refreshVisual);frame.content.Children().InsertAtTop(p.refreshVisual);p.refreshVisual.Offset({offset.x-10*unit,offset.y-10*unit,0});}
        // Switches stay live while their device list changes the panel height.
        // Reparent the same visuals; neither raster snapshot paints a second knob.
        for(auto &[id,toggle]:p.toggleVisuals)toggle.Place(frame.content,10*unit);
        for(auto &[_,slider]:p.rangeVisuals)slider.Place(frame.content,10*unit);
        frame.Animate(c,end,p.MaterialRadius()*unit,theme.Material(p.MaterialTier(),p.Glass()),duration);
        if(!p.Modal())NativeInteractionMotion::Vector(c,frame.root,L"Offset",
            {static_cast<float>(after.left-extent.left)+10*unit,static_cast<float>(after.top-extent.top)+10*unit,0},duration);
        if(power)AnimatePowerFlow(p,*power);
        else {
            NativeInteractionMotion::Opacity(c,previous,0,duration*3/5);
            NativeInteractionMotion::Opacity(c,next,1,duration*4/5);
        }
        // A single retained image follows each app identity across the two layouts.
        // Labels/pins crossfade in unscaled foregrounds; app icons never duplicate.
        if(p.kind==L"@magic/system-tray")for(auto const &r:p.rows)if(r.control==L"tray"&&!r.offscreen){
            auto found=std::find_if(oldRows.begin(),oldRows.end(),[&](auto const &v){return v.id==r.id&&v.control==L"tray"&&!v.offscreen;});if(found==oldRows.end())continue;
            auto from=NativePanelLayout::TrayIcon(found->rect,oldList),to=NativePanelLayout::TrayIcon(r.rect,p.trayList);int size=static_cast<int>(std::ceil(NativePanelLayout::TrayImage*unit));size_t cost=size*size*4;
            if(bytes+p.surfaceBytes+reserve+cost>RasterBudget)continue;
            auto surface=g.composition.CreateDrawingSurface({static_cast<float>(size),static_cast<float>(size)},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
            auto draw=surface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> dc;POINT offset{};check_hresult(draw->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),dc.put_void(),&offset));
            bool ended=false;try{dc->SetDpi(p.dpi,p.dpi);dc->SetTransform(D2D1::Matrix3x2F::Translation(offset.x/unit,offset.y/unit));dc->Clear(D2D1::ColorF(0,0));NativePaint paint(dc.get(),g,p.dark);if(!p.appearanceIcons.Draw(dc.get(),r.id,{0,0,NativePanelLayout::TrayImage,NativePanelLayout::TrayImage}))paint.Icon(L"tray",{0,0,NativePanelLayout::TrayImage,NativePanelLayout::TrayImage},theme.Ink());auto hr=draw->EndDraw();ended=true;check_hresult(hr);}catch(...){if(!ended)draw->EndDraw();throw;}
            auto icon=c.CreateSpriteVisual();auto brush=c.CreateSurfaceBrush(surface);brush.Stretch(CompositionStretch::Fill);icon.Brush(brush);icon.Size({(from.right-from.left)*unit,(from.bottom-from.top)*unit});icon.Offset({(from.left-10)*unit,(from.top-10)*unit,0});frame.content.Children().InsertAtTop(icon);
            NativeMorphFrame::Vector2(c,icon,L"Size",{(to.right-to.left)*unit,(to.bottom-to.top)*unit},duration);NativeInteractionMotion::Vector(c,icon,L"Offset",{(to.left-10)*unit,(to.top-10)*unit,0},duration);
            iconSurfaces.push_back(surface);icons.push_back(icon);bytes+=cost;
        }
        // Build the whole graph behind the previous frame, then publish it.
        // Half-built backgrounds otherwise briefly add a second tint layer.
        if(cover&&cover.Parent())cover.Parent().Children().Remove(cover);
        p.visual.IsVisible(false);if(p.materialVisual)p.materialVisual.IsVisible(false);frame.root.IsVisible(true);
    }
};
inline size_t NativePopup::ResizeBytes()const{return resizeMotion?resizeMotion->bytes:0;}
inline void NativePopup::FinishResize(bool redraw,bool flush,bool animatePending){
    // A COM/font call may dispatch the completion timer inside another draw.
    // Keep the final retained frame until a complete material can be painted.
    if((resizeMotion||resizePendingDisclosure)&&redraw&&visible&&!dismissing&&NativeRenderScope::busy&&hwnd&&SetTimer(hwnd,NativePopupResize::Timer,16,nullptr))return;
    if(hwnd)KillTimer(hwnd,NativePopupResize::Timer);auto pending=std::exchange(resizePending,JsonObject{nullptr});
    bool disclosure=std::exchange(resizePendingDisclosure,false);
    if(resizeMotion){auto motion=std::move(resizeMotion);auto target=motion->target;
        // The retained frame is still covering Draw below. Its terminal offset
        // is relative to the union HWND; rebase it before moving that HWND to
        // target, otherwise the same travel is applied a second time.
        if(!trayHostFixed&&!Modal()&&motion->frame.root){
            float unit=dpi/96;
            motion->frame.SetSize({(width-20)*unit,(height-20)*unit},MaterialRadius()*unit);
            motion->frame.root.StopAnimation(L"Offset");motion->frame.root.Offset({10*unit,10*unit,0});
        }
        NativePopupResize::PlaceFinal(*this,target);
        motion->RestoreControls(*this);
        // Prepare the complete final material while the retained foreground is
        // still covering it. Releasing the morph first exposed an untinted frame.
        if(redraw&&visible&&!dismissing){
            // next still displays this foreground. Paint the final tinted frame
            // into a fresh surface instead of tinting that visible raster twice.
            auto foreground=surface;auto foregroundBytes=surfaceBytes;surface=nullptr;surfaceBytes=0;
            try{Draw();}catch(...){surface=foreground;surfaceBytes=foregroundBytes;motion->Release(*this);resizeInputsBlocked=false;throw;}
        }
        motion->Release(*this);resizeInputsBlocked=false;
        if(redraw&&visible&&!dismissing)SetMotionInputs(!opening);
    }
    if(flush&&pending&&visible&&!dismissing&&Str(pending,L"token")==token){
        bool before=std::exchange(resizeImmediate,!animatePending&&!disclosure);
        bool priorDisclosure=std::exchange(resizeDisclosure,disclosure);
        try{Update(pending);}catch(...){resizeImmediate=before;resizeDisclosure=priorDisclosure;throw;}
        resizeImmediate=before;resizeDisclosure=priorDisclosure;
    }
}
inline bool NativePopup::TryResizeUpdate(JsonObject const &value){
    bool powerResize=PowerTimerPanel()&&value.HasKey(PowerDrawerRequest)&&
        powerTimerSelection!=Str(value,PowerDrawerRequest);
    if(resizeMotion){resizePending=value;resizePendingDisclosure|=resizeDisclosure||powerResize;return true;}
    // A local disclosure can arrive while D2D or DirectWrite is dispatching
    // messages. Defer the entire transaction, not only its repaint.
    if((resizeDisclosure||resizePendingDisclosure||powerResize)&&NativeRenderScope::busy&&
       hwnd&&NativeMotion(app.model)&&SetTimer(hwnd,NativePopupResize::Timer,16,nullptr)){
        resizePending=value;resizePendingDisclosure=true;return true;
    }
    bool deferred=std::exchange(resizePendingDisclosure,false);
    bool disclosure=resizeDisclosure||deferred;
    if(deferred)resizePending=nullptr;
    auto incoming=value.GetNamedObject(L"data");
    bool centerLayout=kind==L"@magic/quick-settings"&&
        (ControlCenterHome()||Bool(Data(),L"centerSubview")||Bool(incoming,L"nativeControlCenter")||Bool(incoming,L"centerSubview"));
    bool centerSwitch=centerLayout&&(ControlCenterHome()!=Bool(incoming,L"nativeControlCenter")||
        Bool(Data(),L"centerSubview")!=Bool(incoming,L"centerSubview")||
        Bool(Data(),L"centerEditing")!=Bool(incoming,L"centerEditing"));
    disclosure|=centerSwitch||powerResize;
    bool dropdown=ToolbarDropdown()&&(FunctionalPanel()||kind==L"@magic/system-tray"||kind==L"@magic/user-menu"||kind==L"@magic/keyboard-selector");
    if((!dropdown&&!powerResize)||!hwnd||!surface||!visual||resizeImmediate||opening||measurement&&!app.model.synthetic||app.popupCycles||app.stopping||!NativeMotion(app.model)||GetCapture()==hwnd)return false;
    if(Bool(incoming,L"dark",dark)!=dark)return false;
    bool removedNotification=false;
    if(kind==L"@magic/notifications"){
        std::set<std::wstring> offered;
        for(auto const &entry:incoming.GetNamedArray(L"rows",JsonArray{})){
            auto id=Str(entry.GetObject(),L"id");
            if(id.starts_with(L"notification:"))offered.insert(std::move(id));
        }
        removedNotification=std::any_of(rows.begin(),rows.end(),[&](auto const &row){
            return row.id.starts_with(L"notification:")&&!offered.contains(row.id);
        });
    }
    MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor);float unit=dpi/96;
    NativePopup probe(app);probe.kind=kind;probe.width=width;probe.height=height;probe.dpi=dpi;probe.english=english;
    // Updates carry only token and data. Layout still needs the original
    // packet, including the user menu's account and placement.
    probe.packet=JsonObject{};
    for(auto const &entry:packet)probe.packet.Insert(entry.Key(),entry.Value());
    probe.packet.Insert(L"data",incoming);
    probe.scroll=scroll;probe.quickDevices=quickDevices;probe.bluetoothExpanded=bluetoothExpanded;probe.networkExpanded=networkExpanded;probe.networkTargets=networkTargets;probe.audioAdvanced=audioAdvanced;probe.trayList=trayList;
    probe.musicEditing=musicEditing;probe.musicAlways=musicAlways;probe.musicTextLimit=musicTextLimit;probe.musicAutoWidth=musicAutoWidth;probe.musicWidthConfigured=musicWidthConfigured;
    if(probe.MusicView()&&!musicEditing&&!disclosure)probe.width=std::min(probe.MusicWidth(),(monitor.rcWork.right-monitor.rcWork.left)/unit-20);
    if(kind==L"@magic/system-tray")probe.width=std::min(NativePanelLayout::TrayWidth(trayList),(monitor.rcWork.right-monitor.rcWork.left)/unit-20);
    float nextHeight;
    bool fixedPower=kind==L"@magic/power-menu"&&powerResize;
    if(fixedPower)nextHeight=PowerMenuSize(monitor.rcWork,unit,!Str(value,PowerDrawerRequest).empty()).height;
    else{
        if(PowerTimerPanel())probe.powerTimerSelection=powerResize?Str(value,PowerDrawerRequest):powerTimerSelection;
        probe.BuildRows();
        if(probe.PowerView()!=PowerView()&&!centerLayout)return false;
        nextHeight=probe.FunctionalHeight(monitor.rcWork,unit);
    }
    if(!disclosure&&!removedNotification&&std::abs(nextHeight-height)<=.5f&&std::abs(probe.width-width)<=.5f)return false;
    bool adaptive=powerResize||centerLayout||removedNotification||kind==L"@magic/notifications"||MusicView()||disclosure&&ConnectivityPanel();
    float2 currentPixels{std::ceil(width*unit),std::ceil(height*unit)},nextPixels{std::ceil(probe.width*unit),std::ceil(nextHeight*unit)};
    size_t reserve=std::max(surfaceBytes,NativePopupResize::RasterBytes(nextPixels,1));
    float detail=NativePopupResize::ForegroundScale(currentPixels,nextPixels,reserve+NativePopupResize::ShadowBytes(*this),unit,adaptive);
    if(detail<=0)return false;
    bool fixedHost=trayHostFixed||fixedPower;
    auto oldSelection=powerResize?powerTimerSelection:std::wstring{};
    auto oldDrawer=oldSelection.empty()?D2D1_RECT_F{}:PowerDrawerBounds();
    RECT before=fixedHost?ContentScreenRect():RECT{};if(!fixedHost)GetWindowRect(hwnd,&before);float oldHeight=height,oldWidth=width;auto oldRows=rows;bool oldList=trayLayoutList;size_t oldBytes=surfaceBytes,oldGlass=NativeGlassStates()[hwnd].bytes;
    // Keep the complete original frame visible while generating icon-free old
    // and new foregrounds. Never paint over a surface already shown by the cover.
    SpriteVisual preparation{nullptr};CompositionDrawingSurface original{nullptr};const size_t coverBytes=surfaceBytes;
    {
        original=surface;preparation=app.graphics.compositor.CreateSpriteVisual();preparation.Brush(app.graphics.compositor.CreateSurfaceBrush(original));preparation.Size({oldWidth*unit,oldHeight*unit});preparation.Offset({contentX*unit,contentY*unit,0});popupRoot.Children().InsertAtTop(preparation);visual.IsVisible(false);surface=nullptr;surfaceBytes=0;
    }
    struct Uncover{NativePopup &p;SpriteVisual &v;~Uncover(){if(v&&v.Parent())v.Parent().Children().Remove(v);if(!p.resizeMotion&&p.visual)p.visual.IsVisible(true);}}uncover{*this,preparation};
    struct Preparing{NativePopup &p;~Preparing(){p.resizePreparing=p.resizePainting=false;p.resizeRasterScale=1;if(!p.resizeMotion){p.resizeInputsBlocked=false;if(p.visible&&!p.dismissing)p.SetMotionInputs(!p.opening);}}} scope{*this};
    resizeInputsBlocked=true;SetMotionInputs(false);resizePainting=true;resizeRasterScale=detail;
    auto painted=redraws;Draw();
    if(painted==redraws){surface=original;surfaceBytes=coverBytes;return false;}
    auto old=surface;oldBytes=surfaceBytes;
    // The recursive pass uses the existing update/layout path exactly once.
    // It paints the final content without another material/tint underneath it.
    // A disclosure can rearrange rows while the screen-limited height stays
    // unchanged. Preserve the old foreground instead of repainting it in place.
    surface=nullptr;surfaceBytes=0;resizePreparing=true;Update(value);resizePreparing=resizePainting=false;resizeRasterScale=1;
    RECT after=fixedHost?ContentScreenRect():RECT{};if(!fixedHost)GetWindowRect(hwnd,&after);
    float2 finalPixels{std::ceil(width*unit),std::ceil(height*unit)};
    const size_t finalReserve=std::max(coverBytes,NativePopupResize::RasterBytes(finalPixels,1));
    if(!visible||dismissing||!surface||!NativePopupResize::Fits(*this,oldBytes,surfaceBytes,finalReserve)){Draw();return true;}
    auto motion=std::make_shared<NativePopupResize>();
    std::optional<NativePopupResize::PowerFlow> flow;
    if(powerResize)flow=NativePopupResize::TimerFlow(*this,oldSelection,oldDrawer,oldRows,oldHeight);
    try{motion->Start(*this,before,after,old,oldBytes,oldHeight,oldWidth,oldRows,oldList,preparation,finalReserve,flow);resizeMotion=motion;interactionVisual.Release(popupRoot);NativeGlassStates()[hwnd].bytes=std::max(oldGlass,NativeGlassStates()[hwnd].bytes);
        if(!SetTimer(hwnd,NativePopupResize::Timer,motion->duration+16,nullptr))FinishResize();
    }catch(...){motion->Release(*this);resizeMotion=nullptr;resizeInputsBlocked=false;NativePopupResize::PlaceFinal(*this,after);Draw();}
    return true;
}

inline void NativePopup::RelayoutDisclosure(){
    if(!visible||!hwnd){BuildRows();Draw();return;}
    bool before=std::exchange(resizeDisclosure,true);
    try{Update(packet);}catch(...){resizeDisclosure=before;throw;}
    resizeDisclosure=before;
}
