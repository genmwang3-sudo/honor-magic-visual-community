#pragma once
inline int CheckGridMotion(std::wstring const &output){
    std::filesystem::create_directories(output);
    std::string phase="initialization";
    try{
    App app;app.graphics.Start();app.model.synthetic=true;app.model.desktopRuntime=true;app.model.preferences=JsonObject{};app.model.cardData=JsonObject{};app.shell=std::make_unique<NativeShell>(app);
    int checks=0;size_t peak=0;auto expect=[&](bool ok,char const *why){if(!ok){std::ofstream f{std::filesystem::path(output+L"/failure.txt")};f<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    app.relay=CreateWindowExW(0,L"STATIC",L"Magic hidden grid relay",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    Board board;board.id=L"grid-motion";board.x=board.y=0;board.width=2240;board.height=1440;app.model.boards={board};auto c=app.graphics.compositor;
    for(float dpi:{96.f,144.f,192.f,288.f})for(bool saver:{false,true}){
        float unit=dpi/96;app.model.saverKnown=true;app.model.saverActive=saver;Window w(app,board.id);w.width=1120;w.height=720;w.dpi=dpi;w.rootPixelWidth=static_cast<int>(1120*unit);w.rootPixelHeight=static_cast<int>(720*unit);w.estimatedSurfaceBytes=static_cast<size_t>(w.rootPixelWidth)*w.rootPixelHeight*4;
        w.root=c.CreateContainerVisual();w.pageLayer=c.CreateContainerVisual();w.root.Children().InsertAtTop(w.pageLayer);w.desktop=c.CreateSpriteVisual();w.pageLayer.Children().InsertAtTop(w.desktop);
        w.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Magic hidden grid scene",WS_POPUP,0,0,w.rootPixelWidth,w.rootPixelHeight,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        // Only the retained editor scene is initialized here. Keep full desktop
        // Draw() on its normal hidden-window path; test the editor scene directly.
        expect(w.hwnd&&!IsWindowVisible(w.hwnd),"Grid check created a visible desktop");w.everShown=true;
        w.gridEdit=JsonObject::Parse(LR"owned({"editId":"owned","columns":16,"rows":9,"minColumns":6,"minRows":6,"maxColumns":24,"maxRows":16,"columnSide":"split","rowSide":"split","workspaceWidth":1120,"workspaceHeight":656,"scale":2,"cell":67,"font":11.6,"icon":42.6,"canCommit":true})owned");w.gridPreview=board;
        auto dock=std::make_unique<NativeBar>(app,*app.shell,board.id,true);dock->dpi=dpi;dock->width=300;dock->height=56;dock->iconSize=40;dock->padding=8;dock->visible=false;dock->settings=JsonObject::Parse(LR"owned({"position":"Bottom","margin":8,"hideMode":"Never"})owned");dock->data=JsonObject{};
        dock->full={static_cast<LONG>(100*unit),static_cast<LONG>(656*unit),static_cast<LONG>(400*unit),static_cast<LONG>(712*unit)};dock->toolbarRoot=c.CreateContainerVisual();dock->toolbarLayer=c.CreateContainerVisual();dock->barHost=c.CreateContainerVisual();dock->barHost.Children().InsertAtTop(dock->toolbarRoot);
        dock->visual=c.CreateSpriteVisual();dock->visual.Size({300*unit,56*unit});dock->toolbarRoot.Children().InsertAtTop(dock->visual);dock->toolbarRoot.Children().InsertAtTop(dock->toolbarLayer);
        dock->hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Magic hidden Dock body",WS_POPUP,0,0,static_cast<int>(400*unit),static_cast<int>(150*unit),nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        dock->surface=app.graphics.composition.CreateDrawingSurface({300*unit,56*unit},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);dock->surfaceBytes=static_cast<size_t>(300*unit)*static_cast<size_t>(56*unit)*4;dock->visual.Brush(c.CreateSurfaceBrush(dock->surface));app.shell->bars[L"owned"]=std::move(dock);
        phase="ordinary grid scene at "+std::to_string(dpi);
        w.SyncGridScene();auto &bar=*app.shell->bars.at(L"owned");
        expect(w.gridLayer&&w.gridSurface&&w.gridSurfaceBytes>0&&w.gridSurfaceBytes<=8*1024*1024,"Grid retained panel missing or over budget");expect(w.estimatedSurfaceBytes<=SurfaceLimit,"Grid exceeded per-screen surface budget");peak=std::max(peak,w.gridSurfaceBytes);
        expect(w.gridDockLayer&&std::abs(w.gridDockLayer.Size().y-56*unit)<.01f&&bar.gridSuppressed,"Preview Dock copied hover HWND height instead of body height");
        bar.Reveal();expect(bar.edge&&bar.gridSuppressed&&!IsWindowVisible(bar.hwnd),"Suppressed Dock revealed during edit");
        auto center=w.GridPanelBounds();
        MONITORINFO display{sizeof(display)};RECT viewport{},work{};
        expect(GetWindowRect(w.hwnd,&viewport)&&GetMonitorInfoW(MonitorFromWindow(w.hwnd,MONITOR_DEFAULTTONEAREST),&display)&&
            IntersectRect(&work,&viewport,&display.rcWork),"Hidden work-area fixture has no monitor");
        expect(std::abs((center.left+center.right)*unit-(work.left+work.right-2*viewport.left))<.1f&&
            std::abs((center.top+center.bottom)*unit-(work.top+work.bottom-2*viewport.top))<.1f,
            "Panel center does not follow the Windows work area");
        auto fullPanel=w.gridSurface;auto draft=w.gridEdit;w.GridAction(L"grid:toggle");
        if(NativeMotion(app.model)){
            expect(w.gridBarCollapsing&&!w.gridBarHidden&&w.gridSurface==fullPanel&&w.gridLayer.TryGetAnimationController(L"Opacity"),"Collapse replaced the panel before playing its closing motion");
            w.SyncGridScene();expect(w.gridSurface==fullPanel,"Pending update removed the collapsing panel");w.FinishGridMotion();
        }
        expect(w.gridBarHidden&&!w.gridBarCollapsing&&bar.gridSuppressed,"Collapse exited the editor or restored the live Dock");
        expect(w.gridEdit==draft&&!w.gridLayer.IsVisible()&&!w.gridSurface&&!w.gridBackdrop&&w.gridControls.empty()&&w.Hit(0,0).empty(),
            "Collapsed panel retained its caption, raster or input region");
        w.GridKey(VK_SPACE);expect(!w.gridBarHidden&&!w.gridBarCollapsing,"Collapsed grid editor could not reopen by keyboard");w.SyncGridScene();
        if(NativeMotion(app.model)){
            expect(w.pageLayer.TryGetAnimationController(L"Scale")&&w.gridLayer.TryGetAnimationController(L"Scale")&&
                w.gridLayer.TryGetAnimationController(L"Offset"),"Grid entry is not parallel compositor motion");
            auto pose=NativeInteractionMotion::Panel(w.gridLayer.Size().x/unit,w.gridLayer.Size().y/unit,false,true,1);
            expect(std::abs(w.gridLayer.CenterPoint().x-pose.origin.x*unit)<.01f&&std::abs(w.gridLayer.CenterPoint().y-pose.origin.y*unit)<.01f,
                "Grid entrance did not use the Start menu's centered panel pose");
        }
        else expect(w.pageLayer.Scale().x==.9f&&!w.gridLayer.TryGetAnimationController(L"Scale"),"Saver retained editor motion");
        w.FinishGridMotion();expect(w.pageLayer.Scale().x==.9f&&w.gridLayer.Scale().x==1,"Grid entry did not settle");
        auto actualToolbar=std::make_unique<NativeBar>(app,*app.shell,board.id,false);
        actualToolbar->hwnd=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"Magic hidden toolbar body",WS_POPUP,0,0,220,40,
            nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        actualToolbar->visible=false;actualToolbar->data=JsonObject::Parse(LR"owned({"toolbar":{"left":[],"center":[],"right":[]}})owned");
        actualToolbar->settings=JsonObject::Parse(LR"owned({"position":"Top","padding":8,"itemSize":16,"hideMode":"Never"})owned");
        actualToolbar->reserved=true;actualToolbar->barHost=c.CreateContainerVisual();
        auto *toolbar=actualToolbar.get();app.shell->bars[L"sample-toolbar"]=std::move(actualToolbar);
        auto sizing=JsonObject::Parse(LR"owned({"toolbarPixels":24,"dockPixels":32})owned");
        w.gridEdit.Insert(L"barSizing",sizing);
        phase="enter height preview at "+std::to_string(dpi);
        w.GridAction(L"grid:tab-bars");w.SyncGridScene();
        expect(toolbar->gridSuppressed&&toolbar->reserved&&!toolbar->barHost.IsVisible()&&bar.gridSuppressed&&!w.gridDockLayer.IsVisible(),
            "Sizing tab kept the live Bar or removed its work-area reservation");
        expect(w.gridPanel.left==center.left&&w.gridPanel.top==center.top&&w.gridPanel.bottom==center.bottom,
            "Entering height preview moved the centered panel");
        expect(w.gridChrome[0].layer&&w.gridChrome[1].layer&&w.gridChrome[0].layer.Parent()==w.root&&
            w.gridChrome[1].layer.Parent()==w.root&&w.gridChrome[0].layer.Size().y==24&&w.gridChrome[1].layer.Size().y==32,
            "Sizing samples were scaled by DPI or inherited the desktop editor scale");
        phase="update retained chrome at "+std::to_string(dpi);
        auto mockToolbar=w.gridChrome[0].layer,mockDock=w.gridChrome[1].layer,mockIcons=w.gridChrome[1].iconsLayer;
        expect(mockToolbar.Shapes().Size()==1&&!w.gridChrome[0].shapes[1]&&mockDock.Shapes().Size()==1&&
            mockIcons.Parent()==w.root&&mockIcons.Shapes().Size()==7,
            "Preview icons were lost or still share the tight Dock body visual");
        auto oldPanel=w.GridPanelBounds();auto requestId=app.nextId;
        auto dockRange=std::find_if(w.gridButtons.begin(),w.gridButtons.end(),[](auto const &button){return button.first==L"grid:dock-range";});
        expect(dockRange!=w.gridButtons.end(),"Dock slider does not fit panel");
        w.gridSizeDrag=L"grid:dock-range";
        expect(w.GridSizingPointer(WM_MOUSEMOVE,dockRange->second.right,dockRange->second.top),"Dock did not consume drag");
        w.SyncGridScene();
        expect(app.nextId==requestId&&mockToolbar.Size().y==24&&mockDock.Size().y==160&&
            Num(app.model.preferences,L"dockPixelHeight",64)==64,"Pointer move did not stay in local retained draft");
        w.gridSizeDrag.clear();Put(sizing,L"toolbarPixels",96.0);w.SyncGridScene();
        auto hoverRange=w.Bounds(L"grid:dock-hover-range");
        expect(hoverRange.right>hoverRange.left,"Dock hover range does not fit the centered panel");
        auto &sample=w.gridChrome[1];w.focusKey=L"grid:dock-hover-range";w.gridSizeDrag=w.focusKey;
        auto sampleWidthBefore=sample.hoverIcons[3].target.z;
        w.GridSizingPointer(WM_MOUSEMOVE,hoverRange.left,(hoverRange.top+hoverRange.bottom)/2);
        w.SyncGridScene();
        expect(Num(sizing,L"dockHoverPercent")==100&&sample.hoverIcons[3].target.z==sampleWidthBefore&&app.nextId==requestId,
            "The 100 percent preview grew or slider tracking sent a live request");
        auto liftRange=w.Bounds(L"grid:dock-lift-range");
        expect(liftRange.right>liftRange.left,"Dock lift range does not fit the centered panel");
        w.focusKey=L"grid:dock-lift-range";w.gridSizeDrag=w.focusKey;
        w.GridSizingPointer(WM_MOUSEMOVE,liftRange.left,(liftRange.top+liftRange.bottom)/2);w.SyncGridScene();
        const auto unraised=sample.hoverIcons[3].target;
        w.GridSizingPointer(WM_MOUSEMOVE,liftRange.right,(liftRange.top+liftRange.bottom)/2);w.SyncGridScene();
        const auto raised=sample.hoverIcons[3].target;
        expect(Num(sizing,L"dockHoverLiftPixels")==24&&sample.hoverIcons[3].target.z==unraised.z&&
            std::abs(unraised.y-raised.y-24)<.01f&&app.nextId==requestId,
            "100 percent lift preview changed size or failed to move 24 physical pixels locally");
        w.focusKey=L"grid:dock-hover-range";w.gridSizeDrag=w.focusKey;
        Put(sizing,L"dockHoverLiftPixels",10.0);
        w.GridSizingPointer(WM_MOUSEMOVE,hoverRange.right,(hoverRange.top+hoverRange.bottom)/2);
        w.SyncGridScene();
        float centerSize=sample.hoverIcons[3].target.z,neighborSize=sample.hoverIcons[4].target.z;
        expect(Num(sizing,L"dockHoverPercent")==200&&std::abs(centerSize/sampleWidthBefore-2.f)<.01f&&
            neighborSize>sampleWidthBefore&&neighborSize<centerSize&&app.nextId==requestId,
            "Draft hover did not preview the chosen ratio and attenuated neighbors");
        auto const &centerTrack=sample.hoverIcons[3];
        bool motion=NativeMotion(app.model);
        expect(!motion? !sample.shapes[4].ImplicitAnimations() :
            sample.shapes[4].TryGetAnimationController(L"Size")&&sample.shapes[4].TryGetAnimationController(L"Offset")&&centerTrack.started&&
            std::abs(centerTrack.At(centerTrack.started).z-sampleWidthBefore)<.01f&&
            centerTrack.At(centerTrack.started+NativeInteractionMotion::DockMs/2).z>sampleWidthBefore&&
            centerTrack.At(centerTrack.started+NativeInteractionMotion::DockMs/2).z<centerSize,
            "Preview icon entered at its final geometry instead of easing from its original bounds");
        auto iconBounds=[&](size_t n){
            auto rect=sample.hoverIcons[n-1].target;
            return D2D1_RECT_F{rect.x,rect.y,rect.x+rect.z,rect.y+rect.w};
        };
        auto const &body=sample.last.bounds;
        auto enlarged=iconBounds(4);
        expect(enlarged.top<body.top&&enlarged.top>=mockIcons.Offset().y&&
            enlarged.bottom<=mockIcons.Offset().y+mockIcons.Size().y&&sample.Contains((enlarged.left+enlarged.right)/2,(body.top+body.bottom)/2),
            "An enlarged preview icon is clipped at the Dock body or cannot be hovered above it");
        w.gridSizeDrag.clear();w.focusKey=L"grid:tab-bars";w.SyncGridScene();
        auto first=iconBounds(1);
        float firstCenter=(first.left+first.right)/2-body.left;
        w.GridPointer(WM_MOUSEMOVE,(body.left+firstCenter)/unit,(body.top+body.bottom)/(2*unit));
        expect(sample.hoverIcons[0].target.z>sample.hoverIcons[3].target.z&&iconBounds(1).left>=body.left-.01f,
            "Preview did not follow the pointer or exceeded its axial edge");
        w.GridPointer(WM_MOUSELEAVE,0,0);
        expect(std::abs(sample.hoverIcons[0].target.z-sampleWidthBefore)<.01f,"Preview did not reset on pointer departure");
        w.focusKey=L"grid:dock-mode-fixed";w.SyncGridScene();
        auto fixed=iconBounds(3);
        expect(mockDock.Scale().x==1&&sample.hoverOutset.target==0,"Fixed preview changed the body width");
        w.focusKey=L"grid:dock-mode-yield";w.GridAction(w.focusKey);w.SyncGridScene();
        expect(Bool(sizing,L"dockHoverYields")&&sample.hoverYields&&iconBounds(3).left<fixed.left-.5f&&
            mockDock.Scale().x>1&&sample.hoverOutset.target>0&&!Bool(app.model.preferences,L"dockHoverYields"),
            "Yield preview did not move its neighbors and expand the body in the draft");
        w.gridBusy=false;
        w.focusKey=L"grid:tab-bars";w.SyncGridScene();
        expect(mockToolbar==w.gridChrome[0].layer&&mockDock==w.gridChrome[1].layer&&mockIcons==w.gridChrome[1].iconsLayer&&mockToolbar.Size().y==96&&
            w.GridPanelBounds().left==oldPanel.left&&w.GridPanelBounds().bottom==oldPanel.bottom,
            "Geometry update replaced retained shapes or moved the controls");
        Put(bar.settings,L"position",std::wstring(L"Right"));w.SyncGridScene();auto side=w.GridChromeLayout()[1];
        expect(side.Vertical()&&mockDock.Size().x==160&&mockDock.Offset().x+mockDock.Size().x<=w.width*unit,
            "Side-mounted Dock did not use its physical horizontal thickness");
        Put(sizing,L"dockPixels",96.0);w.focusKey=L"grid:dock-mode-yield";w.SyncGridScene();
        side=w.GridChromeLayout()[1];
        auto sideIcon=iconBounds(4);
        expect(side.yieldRoom>0&&sideIcon.left<side.bounds.left&&sideIcon.left>=mockIcons.Offset().x&&
            mockDock.Scale().x==1&&mockDock.Scale().y>1,
            "Side Dock lost inward icon room or expanded along the wrong axis");
        Put(bar.settings,L"position",std::wstring(L"Bottom"));
        phase="exit height preview at "+std::to_string(dpi);
        w.GridAction(L"grid:tab-grid");w.SyncGridScene();
        expect(!toolbar->gridSuppressed&&bar.gridSuppressed&&w.gridDockLayer.IsVisible()&&
            !w.gridChrome[0].layer&&!w.gridChrome[1].layer&&!w.gridChrome[1].iconsLayer,"Switching tabs retained stale sizing chrome");
        auto pixels=w.gridSurface;w.SyncGridScene();expect(w.gridSurface==pixels,"Unchanged grid scene rerasterized/reallocated");
        for(auto const &[key,rect]:w.gridButtons)expect(w.Hit((rect.left+rect.right)/2,(rect.top+rect.bottom)/2)==key,"Grid scene hit geometry differs from drawing");
        w.gridBusy=true;w.SyncGridScene();expect(w.gridEnabled.empty(),"Busy grid still exposed enabled controls");w.gridBusy=false;w.SyncGridScene();expect(w.gridEnabled.contains(L"grid:done"),"Unchanged reply did not re-enable controls");
        w.GridAction(L"grid:tab-bars");w.SyncGridScene();w.FinishGridMotion();
        w.GridAction(L"grid:toggle");w.FinishGridMotion();
        expect(w.gridBarHidden&&!w.gridLayer.IsVisible()&&!w.gridSurfaceBytes&&w.gridButtons.empty()&&
            w.gridChrome[0].layer&&w.gridChrome[1].layer&&toolbar->gridSuppressed,
            "Collapse discarded the sizing preview or retained an invisible pane");
        w.GridPointer(WM_LBUTTONDOWN,w.width/2,w.height/2);w.SyncGridScene();w.FinishGridMotion();
        expect(!w.gridBarHidden&&w.gridSizingTab&&w.gridLayer.IsVisible()&&w.gridEdit==draft,
            "Desktop click did not reopen the same drafting tab");
        auto position=w.gridLayer.Offset();
        w.gridEdit=nullptr;w.gridOpening=false;w.AnimateGrid(true);
        if(w.gridLayer)expect(w.gridLayer.Offset().x==position.x&&w.gridLayer.Offset().y==position.y,"Grid exit moved panel to desktop origin");
        w.FinishGridMotion();expect(!w.gridLayer&&!w.gridSurface&&!w.gridDockLayer&&!w.gridSurfaceBytes&&!w.gridDockBytes&&
            !w.gridChrome[0].layer&&!w.gridChrome[1].layer&&w.pageLayer.Scale().x==1&&!bar.gridSuppressed&&!toolbar->gridSuppressed,
            "Grid exit did not release mock bars and restore live visibility policy");
        bar.rows.resize(3);
        for(int i=0;i<3;++i)bar.rows[i].rect={8.f+48*i,8,48.f+48*i,48};
        bar.width=152;bar.height=56;bar.iconSize=40;bar.edge=false;bar.dockMotionEnabled=true;bar.pointerKind=PT_MOUSE;bar.dockHoverAxis=76;
        Put(app.model.preferences,L"dockHoverPercent",100.0);
        expect(bar.DockPose(1).scale==1&&bar.DockPose(0).scale==1,"A 100 percent preference expanded live Dock icons");
        for(auto side:{L"Bottom",L"Top",L"Right",L"Left"}){
            bool vertical=side==std::wstring_view(L"Right")||side==std::wstring_view(L"Left");
            Put(bar.settings,L"position",std::wstring(side));
            bar.width=vertical?56.f:152.f;bar.height=vertical?152.f:56.f;
            for(int i=0;i<3;++i){
                float first=8.f+48*i,last=first+40;
                bar.rows[i].rect=vertical?D2D1_RECT_F{8,first,48,last}:D2D1_RECT_F{first,8,last,48};
            }
            for(bool yields:{false,true}){
                app.model.preferences.Insert(L"dockHoverYields",JsonValue::CreateBooleanValue(yields));
                Put(app.model.preferences,L"dockHoverPercent",100.0);
                Put(app.model.preferences,L"dockHoverLiftPixels",24.0);
                bar.UpdateDockYield();
                auto pose=bar.DockPose(1),neighbor=bar.DockPose(0);
                float direction=side==std::wstring_view(L"Top")||side==std::wstring_view(L"Left")?1.f:-1.f;
                float inward=direction*(vertical?pose.offset.x:pose.offset.y)*bar.dpi/96;
                float neighborLift=direction*(vertical?neighbor.offset.x:neighbor.offset.y)*bar.dpi/96;
                expect(pose.scale==1&&std::abs(inward-24)<.01f&&neighborLift>0&&neighborLift<inward&&
                    (vertical?pose.offset.y:pose.offset.x)==0,
                    "Live Dock did not preserve physical lift and neighbor decay at 100 percent");
                Put(app.model.preferences,L"dockHoverPercent",150.0);
                Put(app.model.preferences,L"dockHoverLiftPixels",0.0);
                bar.UpdateDockYield();pose=bar.DockPose(1);
                expect(pose.scale>1&&(vertical?pose.offset.x:pose.offset.y)==0,
                    "Zero lift prevented magnification around the original icon edge");
                Put(app.model.preferences,L"dockHoverLiftPixels",24.0);
                bar.UpdateDockYield();
                auto zoomed=bar.DockPose(1);
                inward=direction*(vertical?zoomed.offset.x:zoomed.offset.y)*bar.dpi/96;
                expect(zoomed.scale==pose.scale&&std::abs(inward-24)<.01f,
                    "Axial fitting scaled the independent lift or changed magnification");
                if(!yields){
                    Put(app.model.preferences,L"dockHoverPercent",200.0);
                    expect(bar.DockPose(1).scale==2.f&&bar.DockPose(0).scale<2.f,
                        "The center icon did not reach 200 percent, or its neighbor lost attenuation");
                }
            }
        }
        app.model.preferences.Remove(L"dockHoverYields");
        Put(app.model.preferences,L"dockHoverLiftPixels",0.0);
        Put(bar.settings,L"position",std::wstring(L"Bottom"));
        bar.width=152;bar.height=56;
        for(int i=0;i<3;++i)bar.rows[i].rect={8.f+48*i,8,48.f+48*i,48};
        Put(app.model.preferences,L"dockHoverPercent",150.0);
        expect(bar.DockPose(1).scale==1.5f&&bar.DockPose(0).scale>1&&bar.DockPose(0).scale<1.4f,
            "Live Dock did not use the new value, distance decay and viewport room");
        for(bool vertical:{false,true}){
            bar.ResetDockBodyMotion();
            Put(bar.settings,L"position",std::wstring(vertical?L"Right":L"Bottom"));
            bar.width=vertical?56.f:152.f;bar.height=vertical?152.f:56.f;
            for(int i=0;i<3;++i){
                float first=8.f+48*i,last=first+40;
                bar.rows[i].rect=vertical?D2D1_RECT_F{8,first,48,last}:D2D1_RECT_F{first,8,last,48};
            }
            app.model.preferences.Insert(L"dockHoverYields",JsonValue::CreateBooleanValue(true));bar.UpdateDockYield();
            auto a=bar.VisualRowBounds(0),b=bar.VisualRowBounds(1),third=bar.VisualRowBounds(2);
            expect(bar.DockPose(1).scale>1&&bar.DockPose(1).scale<1.5f&&
                ((vertical?(a.top>=0&&a.bottom<b.top&&b.bottom<third.top&&third.bottom<=152.01f):
                          (a.left>=0&&a.right<b.left&&b.right<third.left&&third.right<=152.01f))),
                "Yield mode failed to preserve order, gaps and the narrow viewport limit");
            expect(bar.Hit((a.left+a.right)/2,(a.top+a.bottom)/2)==0&&bar.Hit((b.left+b.right)/2,(b.top+b.bottom)/2)==1,
                "Shifted icon hit-testing disagrees with rendered geometry");
            bar.dockYieldRoom=32;
            bar.UpdateDockYield();
            auto first=bar.VisualRowBounds(0),last=bar.VisualRowBounds(2);
            expect(bar.dockYieldOutset>8&&std::abs(bar.DockPose(1).scale-1.5f)<.01f&&
                (vertical?first.top<0&&last.bottom>152:first.left<0&&last.right>152),
                "Compact live Dock did not let neighbors move beyond the fixed slots");
            bar.dockViewportClip=c.CreateInsetClip();
            bar.toolbarLayer.Clip(bar.dockViewportClip);
            bar.SyncDockYieldBody();bar.UpdateDockRegion(true);
            expect((vertical?bar.visual.Scale().y>1&&bar.dockViewportClip.TopInset()<0&&bar.dockRegionBody.top<0:
                bar.visual.Scale().x>1&&bar.dockViewportClip.LeftInset()<0&&bar.dockRegionBody.left<0)&&
                bar.Hit((first.left+first.right)/2,(first.top+first.bottom)/2)==0,
                "Live Dock background, clip, region and hit test did not use shifted geometry");
            bar.dockYieldRoom=0;
            Put(app.model.preferences,L"dockHoverPercent",100.0);bar.UpdateDockYield();
            bar.SyncDockYieldBody();
            expect(bar.visual.Scale().x==1&&bar.visual.Scale().y==1&&!bar.dockYieldApplied,
                "Yield body did not release its finite return");
            auto idle=bar.DockPose(1);
            expect(idle.scale==1&&idle.offset.x==0&&idle.offset.y==0,"100 percent left a yielded position");
            Put(app.model.preferences,L"dockHoverPercent",150.0);
        }
        app.model.preferences.Remove(L"dockHoverYields");app.model.preferences.Remove(L"dockHoverPercent");
        app.model.preferences.Remove(L"dockHoverLiftPixels");
        expect(std::abs(bar.DockPose(1).scale-1.34f)<.01f,"Legacy Dock hover behavior was changed");
        auto inherited=JsonObject::Parse(LR"owned({"toolbarPixels":63,"dockPixels":112})owned");
        expect(NativeBarSizing::Pixels(app.model.preferences,inherited,false)==63&&NativeBarSizing::Pixels(app.model.preferences,inherited,true)==112,
            "First shell packet ignored migrated height");
        Put(app.model.preferences,L"dockPixelHeight",80.0);
        expect(NativeBarSizing::Pixels(app.model.preferences,inherited,true)==80,"Stale shell fallback hid a saved height");
        app.model.preferences.Remove(L"dockPixelHeight");
        expect(!IsWindowVisible(w.hwnd)&&!IsWindowVisible(bar.hwnd),"Hidden scene check showed a real window");toolbar->reserved=false;NativeGlassStates().erase(w.hwnd);DestroyWindow(w.hwnd);w.hwnd=nullptr;app.shell->bars.clear();
    }
    phase="panel motion";
    app.model.saverKnown=true;app.model.saverActive=false;
    for(auto kind:{L"@magic/user-menu",L"@magic/calendar-popup",L"@magic/keyboard-selector",L"@magic/bluetooth-popup",L"@magic/network-popup",L"@magic/media-popup",L"@magic/system-tray",L"@magic/quick-settings",L"@magic/notifications",L"@magic/power-menu"})for(float dpi:{96.f,192.f})for(bool above:{false,true})for(float anchor:{23.f,180.f}){
        NativePopup p(app);p.kind=kind;p.width=360;p.height=440;p.dpi=dpi;p.motionAnchorX=anchor;p.packet=JsonObject::Parse(above?LR"owned({"data":{},"payload":{"alignY":"End"}})owned":LR"owned({"data":{},"payload":{"alignY":"Start"}})owned");p.popupRoot=c.CreateContainerVisual();p.visual=c.CreateSpriteVisual();p.popupRoot.Children().InsertAtTop(p.visual);
        p.hwnd=CreateWindowExW(0,L"STATIC",L"Magic hidden bar motion",WS_POPUP,0,0,360,440,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);SetWindowLongPtrW(p.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&p));
        p.AnimatePanel(false);float y=p.Modal()?220.f:above?440.f:0.f;
        expect(p.popupRoot.CenterPoint().x==(p.Modal()?180.f:anchor)*dpi/96&&p.popupRoot.CenterPoint().y==y*dpi/96,"Topbar motion changed its existing placement origin");
        expect(p.opening&&p.popupRoot.TryGetAnimationController(L"Scale")&&p.PanelCloseMs()==110,"Topbar did not reuse context spring");NativePopup::Proc(p.hwnd,WM_TIMER,89,0);expect(!p.opening&&p.popupRoot.Scale().x==1,"Topbar spring failed to settle");p.AnimatePanel(true);expect(bool(p.popupRoot.TryGetAnimationController(L"Opacity")),"Topbar close missing");p.Release();SetWindowLongPtrW(p.hwnd,GWLP_USERDATA,0);DestroyWindow(p.hwnd);p.hwnd=nullptr;
    }
    phase="Start and card picker opening";
    app.model.preferences.Insert(L"folderAnimations",JsonValue::CreateBooleanValue(false));
    JsonArray openingResults;
    app.model.cardDefinitions=JsonArray{};
    for(int i=0;i<16;++i){
        auto card=JsonObject::Parse(LR"owned({"type":"system.calendar","title":"Calendar","sizes":[{"columns":2,"rows":2}]})owned");
        Put(card,L"type",L"system.calendar-"+std::to_wstring(i));
        app.model.cardDefinitions.Append(card);
    }
    for(auto kind:{L"@magic/apps-menu",L"@magic/card-picker"}){
        auto packet=JsonObject::Parse(LR"owned({"token":"opening","account":{},"payload":{"desiredPosition":{"x":100,"y":100}},
            "data":{"measurement":true,"dark":false,"appsView":"favorites","rows":[{"id":"search","label":"Search","control":"text"}]}})owned");
        Put(packet,L"kind",std::wstring(kind));
        auto rows=packet.GetNamedObject(L"data").GetNamedArray(L"rows");
        for(int i=0;i<40;++i){
            JsonObject row;Put(row,L"id",L"app:owned-"+std::to_wstring(i));Put(row,L"label",L"Owned application");
            rows.Append(row);
        }
        NativePopup pane(app);
        pane.Show(packet);
        expect(pane.visible&&pane.SpringPanel()&&!IsWindowVisible(pane.hwnd)&&pane.redraws>=1,
            "Spring fixture could not open on its hidden host");
        const auto painted=pane.redraws;
        if(NativeMotion(app.model)){
            expect(pane.opening&&pane.popupRoot.TryGetAnimationController(L"Scale")&&
                pane.popupRoot.TryGetAnimationController(L"Offset")&&pane.PanelCloseMs()==185,
                "Start or picker did not use the selected spring");
            float unit=pane.dpi/96;
            expect(std::abs(pane.popupRoot.CenterPoint().x-(pane.contentX+pane.width/2)*unit)<.01f,
                "Spring pivot is not on the retained panel's bottom center");
            NativePopup::Proc(pane.hwnd,WM_PAINT,0,0);
            const auto &r=pane.rows.back().rect;
            NativePopup::Proc(pane.hwnd,WM_MOUSEMOVE,0,MAKELPARAM(std::lround((pane.contentX+(r.left+r.right)/2)*unit),
                std::lround((pane.contentY+(r.top+r.bottom)/2)*unit)));
            NativePopup::Proc(pane.hwnd,WM_MOUSELEAVE,0,0);
            expect(pane.redraws==painted,"Window paint or mouse feedback repainted the retained spring frame");
            if(pane.LocalPicker())expect(pane.pickerCatalogPending,"Catalog refresh started within the picker animation");
            NativePopup::Proc(pane.hwnd,WM_TIMER,89,0);
            expect(!pane.opening&&!pane.pickerCatalogPending&&pane.popupRoot.Scale().x==1,
                "Spring host did not settle and release its catalog refresh");
        }
        JsonObject timing;
        Put(timing,L"kind",std::wstring(kind));
        Put(timing,L"dpi",pane.dpi);Put(timing,L"initialPaints",static_cast<double>(painted));
        Put(timing,L"extraPaintsDuringEntry",static_cast<double>(pane.redraws-painted));
        Put(timing,L"prepareMs",pane.openPrepareMs);Put(timing,L"drawMs",pane.openDrawMs);Put(timing,L"presentMs",pane.openPresentMs);
        openingResults.Append(timing);
        pane.FinishHide();
    }
    {
        NativePopup dialog(app);
        dialog.kind=L"@magic/card-confirmation";dialog.width=360;dialog.height=152;
        dialog.caption=L"B 站动态";
        dialog.packet=JsonObject::Parse(LR"owned({"data":{"title":"B 站动态","text":"退出此卡片的 B 站账号？"}})owned");
        int confirms=0;dialog.confirmationAction=[&]{++confirms;};dialog.BuildRows();
        expect(dialog.Modal()&&dialog.rows.size()==2&&dialog.rows[0].id==L"cancel"&&dialog.focus==0,
            "Card confirmation did not default to the shared modal's cancel action");
        dialog.Activate(0);
        expect(confirms==0,"Cancelling card confirmation invoked logout");
        dialog.confirmationAction=[&]{++confirms;};
        dialog.Activate(1);dialog.Activate(1);
        expect(confirms==1,"Confirm did not invoke logout exactly once");
        for(bool dark:{false,true}){
            dialog.dark=dark;dialog.materialPreview=true;
            auto name=output+(dark?L"/bilibili-confirm-dark.png":L"/bilibili-confirm-light.png");
            AppearancePng(app.graphics,name,dialog.width,dialog.height,192,[&](auto dc){dialog.PaintPreview70(dc);});
        }
    }
    std::ofstream(std::filesystem::path(output)/L"opening-work.json")<<to_string(openingResults.Stringify());
    DestroyWindow(app.relay);app.relay=nullptr;std::ofstream f{std::filesystem::path(output+L"/checks.json")};f<<"{\"allPass\":true,\"checks\":"<<checks<<",\"peakPanelBytes\":"<<peak<<",\"visibleWindowsCreated\":false,\"manualAcceptance\":false}";return 0;
    }catch(hresult_error const &error){
        std::ofstream(std::filesystem::path(output)/L"exception.txt")<<phase<<" HRESULT 0x"<<
            std::hex<<static_cast<unsigned>(error.code().value)<<" "<<to_string(error.message());
        return 3;
    }catch(std::exception const &error){
        std::ofstream(std::filesystem::path(output)/L"exception.txt")<<phase<<" "<<error.what();
        return 3;
    }
}
