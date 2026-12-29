#pragma once
// Owned hidden hosts only. Do not move the user's pointer, open user previews,
// activate applications, play media or take a desktop lease.
inline int CheckDockFollowup(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;
    int checks=0;auto expect=[&](bool ok,char const *why){if(!ok){std::ofstream f{std::filesystem::path(output+L"/failure.txt")};f<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    auto ownedInput=[&](NativeBar &dock,UINT message,WPARAM w,LPARAM l){
        DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);
        Put(dock.data,L"hostPid",static_cast<double>(pid));
        NativeBar::Proc(dock.hwnd,message,w,l);
    };
    auto c=app.graphics.compositor;size_t peakMediaBytes=0;int transitions=0;
    {
        NativeShell shell(app,false);
        shell.authoritative=JsonObject{};
        auto removed=std::make_unique<Window>(app,L"removed-display");
        removed->pageLayer=c.CreateContainerVisual();
        removed->pageLayer.Close();
        app.windows.push_back(std::move(removed));
        app.stageDesktopHidden=true;
        shell.SyncStage();
        expect(!app.stageDesktopHidden,"A retired display blocked the stage visibility update");
        app.windows.pop_back();
    }
    {
        RECT area{-1700,40,300,1080};
        for(int height:{48,68,108}){
            RECT body=NativeBarSizing::Place(area,true,L"Bottom",320,height,8);
            expect(NativeBarSizing::DockBottomInset(area,body)==height+8&&
                area.bottom-NativeBarSizing::DockBottomInset(area,body)==body.top,
                "Pinned Dock work area did not stop at the resting top edge");
        }
        NativeShell shell(app);
        auto dock=std::make_unique<NativeBar>(app,shell,L"owned",true);
        auto &bar=*dock;
        bar.settings=JsonObject::Parse(LR"({"position":"Bottom"})");
        bar.monitorDockPinned=true;
        shell.bars.emplace(L"owned",std::move(dock));
        auto second=std::make_unique<NativeBar>(app,shell,L"other-display",true);
        auto &unpinned=*second;
        unpinned.settings=JsonObject::Parse(LR"({"position":"Bottom","hideMode":"Always"})");
        shell.bars.emplace(L"other-display",std::move(second));
        expect(!unpinned.KeepsVisible()&&bar.KeepsVisible(),"One display inherited the other display's Dock pin");
        shell.SetWindowsTaskbarVisibility(true);
        expect(bar.taskbarSuppressed&&shell.windowsTaskbarShown&&bar.KeepsVisible(),
            "Temporary taskbar visibility did not take precedence over keeping the Dock pinned");
        shell.SetWindowsTaskbarVisibility(false);
        expect(!bar.taskbarSuppressed&&!unpinned.taskbarSuppressed&&!shell.windowsTaskbarShown&&bar.KeepsVisible()&&!unpinned.KeepsVisible(),
            "Returning to the Dock changed its pinned preference");
    }
    {
        using namespace NativeDockMarkers;
        auto item=JsonObject::Parse(LR"({"dockProgress":{"fraction":0.65,"windowId":"task","state":"normal"},
            "dockMedia":{"progress":{"positionMs":0,"durationMs":60000,"updatedUnixMs":0,"rate":1}}})");
        auto current=JsonObject::Parse(LR"({"windows":[{"nativeWindowId":"task"}]})").GetNamedArray(L"windows");
        auto value=DockProgressValue(item,current);
        expect(value&&value->position==.65&&value->duration==1,"Operation did not take priority over playback");
        auto other=JsonObject::Parse(LR"({"windows":[{"nativeWindowId":"other"}]})").GetNamedArray(L"windows");
        auto playback=DockProgressValue(item,other);
        expect(playback&&playback->duration==60000&&playback->rate==1,"Operation leaked into another split window");
        auto layer=c.CreateContainerVisual();Progress progress;
        Windows::UI::Color foreground{255,32,42,52};
        progress.Sync(c,layer,{50,15,0},40,3,false,foreground,value);
        expect(progress.visual.IsVisible()&&std::abs(progress.fill.Size().x-26)<.01f&&progress.groove.Size().y==3,
            "Horizontal progress did not fill its installed track");
        progress.Sync(c,layer,{50,15,0},40,3,true,foreground,value);
        expect(std::abs(progress.fill.Size().y-26)<.01f&&progress.groove.Size().x==3,"Vertical progress geometry differs");
        progress.Sync(c,layer,{50,15,0},40,3,false,foreground,playback);
        expect(bool(progress.fill.TryGetAnimationController(L"Size")),"Playback progress did not attach a composition timeline");
        progress.Sync(c,layer,{50,15,0},40,3,false,foreground,std::nullopt);
        expect(!progress.visual.IsVisible()&&!progress.fill.TryGetAnimationController(L"Size"),"Completed progress retained visuals");
        ProgressValue paused{1000,60000,10000,0};
        expect(paused.PositionAt(20000)==1000&&ProgressValue{1000,60000,10000,1.5}.PositionAt(12000)==4000,
            "Playback pause or rate projection differs");
    }
    // Map one asymmetric, edge-clamped bottom-Dock fixture onto all four edges.
    for(float scale:{1.f,1.5f,2.f})for(int side=0;side<4;++side){
        auto point=[&](float x,float y){if(side==1)y=-y;else if(side==2){std::swap(x,y);x=-x;}else if(side==3)std::swap(x,y);return POINT{static_cast<LONG>(std::lround(x*scale))-2400,static_cast<LONG>(std::lround(y*scale))-1200};};
        auto rect=[&](float x,float y,float r,float b){auto a=point(x,y),z=point(r,b);return RECT{std::min(a.x,z.x),std::min(a.y,z.y),std::max(a.x,z.x),std::max(a.y,z.y)};};
        auto name=side==0?L"Bottom":side==1?L"Top":side==2?L"Left":L"Right";auto icon=rect(100,340,140,380),panel=rect(-120,100,680,300);
        expect(NativePreviewMotion::Bridge(point(200,340),icon,panel,name),"Expanded corridor lost travel over neighbouring Dock slot");
        expect(!NativePreviewMotion::Bridge(point(600,360),icon,panel,name),"Corridor became an unbounded rectangular hold zone");
        for(float edge:{-120.f,680.f})for(int step=0;step<=40;++step){float t=step/40.f;expect(NativePreviewMotion::Bridge(point(120+(edge-120)*t,360+(300-360)*t),icon,panel,name),"Outer preview corner route has a gap at a DPI or orientation");}
        auto work=rect(-700,-500,900,1100);
        auto anchor=point(120,330);
        auto alignX=side==2?L"Start":side==3?L"End":L"Center";
        auto alignY=side==1?L"Start":side==0?L"End":L"Center";
        std::array<SIZE,1> windows{SIZE{1600,900}};
        auto thumb=NativePreviewMotion::Place(work,anchor,alignX,alignY,scale,windows);
        auto music=NativePreviewMotion::Place(work,anchor,alignX,alignY,scale,{},true);
        auto face=thumb.cards.front().rect;
        LONG thumbEdge=side==0?thumb.bounds.top+std::lround(face.bottom*scale):
            side==1?thumb.bounds.top+std::lround(face.top*scale):
            side==2?thumb.bounds.left+std::lround(face.left*scale):thumb.bounds.left+std::lround(face.right*scale);
        LONG musicEdge=side==0?music.bounds.bottom:side==1?music.bounds.top:side==2?music.bounds.left:music.bounds.right;
        expect(std::abs(thumbEdge-musicEdge)<=1,"Music artwork did not share the visible thumbnail gap to the Dock");
        expect(music.bounds.right-music.bounds.left==std::ceil(NativePreviewMotion::MediaWidth*scale)&&
            music.bounds.bottom-music.bounds.top==std::ceil(NativePreviewMotion::MediaHeight*scale),"Matching preview gaps changed the artwork size");
    }
    for(bool dark:{false,true}){
        NativePopup preview(app);
        preview.kind=L"@magic/dock-preview";preview.dark=dark;preview.width=224;preview.height=176;
        preview.packet=JsonObject::Parse(LR"owned({"data":{"dockMedia":{"title":"Demo track","artist":"Demo artist","canPlay":true}}})owned");
        auto file=output+(dark?L"/dock-music-cover-dark.png":L"/dock-music-cover-light.png");
        AppearancePng(app.graphics,file,preview.width,preview.height,192,[&](auto dc){
            const UINT32 pixels[]={0xff30557c,0xffa97a55,0xffae9270,0xff42667d};
            auto properties=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
            check_hresult(dc->CreateBitmap(D2D1::SizeU(2,2),pixels,8,&properties,preview.dockMediaCover.put()));
            preview.LayoutDockMediaPreview();
            preview.PaintDockMediaPreview(dc);
        });
        com_ptr<IWICBitmapDecoder> decoder;com_ptr<IWICBitmapFrameDecode> frame;com_ptr<IWICFormatConverter> convert;
        check_hresult(app.graphics.wic->CreateDecoderFromFilename(file.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));
        check_hresult(decoder->GetFrame(0,frame.put()));check_hresult(app.graphics.wic->CreateFormatConverter(convert.put()));
        check_hresult(convert->Initialize(frame.get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
        WICRect sample{12,337,1,1};BYTE pixel[4]{};
        check_hresult(convert->CopyPixels(&sample,4,4,pixel));
        expect(pixel[3]==255&&(dark?pixel[1]<50:pixel[1]>215),"Dock artwork footer did not switch with the theme");
    }
    for(float dpi:{96.f,144.f,192.f})for(bool vertical:{false,true})for(bool saver:{false,true}){
        app.model.saverActive=saver;NativeShell shell(app);NativeBar dock(app,shell,L"media-owned",true);dock.dpi=dpi;dock.iconSize=40;dock.gap=8;dock.padding=8;
        dock.settings=JsonObject::Parse(LR"({"position":"Bottom","mode":"MinContent","hideMode":"Never"})");if(vertical)Put(dock.settings,L"position",std::wstring(L"Left"));
        dock.data=JsonObject::Parse(LR"({"dock":{"left":[{"type":"Builtin","key":"left","label":"Left"},{"type":"Media","key":"media","label":"A sufficiently long owned media title for clipping and marquee","hasPlayer":false},{"type":"Builtin","key":"right","label":"Right"}],"center":[],"right":[]},"focused":{},"dark":false})");
        auto media=dock.data.GetNamedObject(L"dock").GetNamedArray(L"left").GetAt(1).GetObject();
        auto layout=[&](bool active,bool first=false,bool fullWidth=false){
            auto previous=dock.full;float oldW=dock.width,oldH=dock.height;media.Insert(L"hasPlayer",JsonValue::CreateBooleanValue(active));
            float axis=fullWidth?400.f:2*dock.padding+dock.DockGroupWidth(L"left");dock.contentLength=axis;dock.width=vertical?56:axis;dock.height=vertical?axis:56;
            dock.full={-30000-static_cast<LONG>(dock.width*dpi/192),-30000-static_cast<LONG>(dock.height*dpi/192),-30000+static_cast<LONG>(dock.width*dpi/192),-30000+static_cast<LONG>(dock.height*dpi/192)};
            if(first)dock.Create();else if(oldW!=dock.width||oldH!=dock.height)dock.PrepareDockReflow(oldW,oldH,previous);
            dock.Layout();dock.Draw();dock.dockHasShown=true;
        };
        layout(false,true);expect(!IsWindowVisible(dock.hwnd),"Media fixture showed a Dock");
        if(dpi==192&&!vertical&&!saver)for(bool dark:{false,true}){
            dock.dark=dark;
            AppearancePng(app.graphics,output+(dark?L"/dock-edge-dark-192.png":L"/dock-edge-light-192.png"),dock.width,dock.height,dpi,
                [&](auto dc){dc->Clear(D2D1::ColorF(dark?0x49627c:0x88a9c9));dock.PaintPreview70(dc);});
        }
        dock.dark=false;
        auto geometry=dock.toolbarVisuals.at(L"media").mediaGeometry;expect(geometry!=nullptr,"Media plate was not retained geometry");
        dock.DockPointer(vertical?28:76,vertical?76:28);
        for(int cycle=0;cycle<8;++cycle){
            bool active=cycle%2==0;layout(active);++transitions;auto &v=dock.toolbarVisuals.at(L"media");
            expect(v.mediaGeometry==geometry,"Media resize replaced its plate");
            bool motion=NativeMotion(app.model);expect((v.mediaResizeAt!=0)==motion,"Media motion ignored reduced rendering policy");
            if(motion){expect(v.mediaGeometry!=nullptr,"Media geometry missing before animation query");expect(dock.dockViewportClip!=nullptr,"Dock viewport missing before animation query");expect(v.mediaGeometry.TryGetAnimationController(L"Size")!=nullptr,"Media width still hard-cuts");expect(dock.dockReflowInsets&&dock.dockReflowInsets.TryGetAnimationController(L"Reflow")&&
                dock.dockBodyLayer.TryGetAnimationController(L"Scale"),"Dock viewport and body did not share reflow motion");}
            auto started=v.mediaResizeAt;auto clip=dock.dockViewportClip;auto surface=v.surface;auto body=dock.surface;auto title=v.mediaSurface;auto itemPaints=dock.itemRedraws;auto paints=dock.redraws;
            for(int repeat=0;repeat<12;++repeat)dock.Draw();
            expect(v.mediaResizeAt==started&&dock.dockViewportClip==clip,"Ordinary redraw restarted or replaced resize animation");
            expect(v.surface==surface&&dock.surface==body&&v.mediaSurface==title&&dock.itemRedraws==itemPaints&&dock.redraws==paints,"Animation redraw allocated or rerasterized unchanged media");
            peakMediaBytes=std::max(peakMediaBytes,v.bytes+v.mediaBytes);expect(v.bytes+v.mediaBytes<=512*1024,"Media exceeded bounded raster resources");
            if(active){Put(media,L"label",L"Owned track update "+std::to_wstring(cycle));dock.Layout();dock.Draw();expect(v.mediaResizeAt==started&&v.mediaGeometry==geometry&&v.mediaClip.Comment()==L"media-size-bound","Track update broke an in-flight width transition");}
        }
        // Full-width Dock has no outer resize but must still animate/finish media.
        dock.ResetDockBodyMotion();layout(false,false,true);dock.ResetDockBodyMotion();layout(true,false,true);
        auto &v=dock.toolbarVisuals.at(L"media");if(NativeMotion(app.model))expect(v.mediaResizeAt&&v.mediaGeometry.TryGetAnimationController(L"Size"),"Fixed-width Dock lost media-only resize");
        dock.edge=true;ownedInput(dock,WM_TIMER,NativeBar::DockBodyTimer,0);dock.edge=false;
        expect(v.mediaGeometry!=nullptr,"Media geometry missing after timer completion");
        expect(!v.mediaResizeAt&&!v.mediaGeometry.TryGetAnimationController(L"Size")&&v.mediaGeometry.Size()==v.mediaSize,"Media-only animation retained its controller after completion");
        expect(!KillTimer(dock.hwnd,NativeBar::DockBodyTimer),"Media resize left a timer running");
        dock.Close();expect(dock.toolbarVisuals.empty()&&!dock.surfaceBytes,"Closing Dock retained media resources");
    }
    app.model.saverActive=false;

    // Hover through real entrance cleanup with a stationary axis, then
    // repeat after leaving. All HWNDs remain hidden; no mouse injection.
    for(float dpi:{96.f,192.f})for(bool vertical:{false,true}){
        Put(app.model.preferences,L"dockHoverPercent",165);
        app.model.preferences.Insert(L"dockHoverYields",JsonValue::CreateBooleanValue(true));
        NativeShell shell(app);
        NativeBar dock(app,shell,L"owned-hover-entrance",true);
        dock.dpi=dpi;dock.iconSize=40;dock.padding=8;dock.gap=8;
        dock.settings=JsonObject::Parse(LR"({"position":"Bottom","mode":"MinContent","hideMode":"Never"})");
        if(vertical)Put(dock.settings,L"position",std::wstring(L"Left"));
        dock.data=JsonObject::Parse(LR"({"dock":{"left":[{"type":"Builtin","key":"first","label":"First"},{"type":"Builtin","key":"second","label":"Second"},{"type":"Builtin","key":"third","label":"Third"}],"center":[],"right":[]},"focused":{},"dark":false})");
        float axis=2*dock.padding+dock.DockGroupWidth(L"left")+dock.DockGroupWidth(L"center");
        dock.contentLength=axis;dock.width=vertical?56:axis;dock.height=vertical?axis:56;
        MONITORINFO monitor{sizeof(monitor)};
        expect(GetMonitorInfoW(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY),&monitor)!=FALSE,"No monitor for the Dock host fixture");
        dock.dockAvailableArea=monitor.rcWork;
        LONG w=std::lround(dock.width*dpi/96),h=std::lround(dock.height*dpi/96);
        auto work=monitor.rcWork;
        LONG x=vertical?work.left+8:(work.left+work.right-w)/2;
        LONG y=vertical?(work.top+work.bottom-h)/2:work.bottom-h-8;
        dock.full={x,y,x+w,y+h};
        dock.Create();dock.PositionBar(SWP_NOACTIVATE);dock.Layout();dock.Draw();
        expect(dock.rows.size()>=3&&dock.rows[0].id==L"first"&&dock.rows[2].id==L"third"&&!IsWindowVisible(dock.hwnd),
            "The hidden entrance fixture did not lay out its three items");
        expect(dock.dockYieldRoom>0,"Entrance fixture has no room for the hover wave");
        auto slot=dock.rows.front().rect;
        float axisBefore=vertical?(slot.top+slot.bottom)/2:(slot.left+slot.right)/2;
        dock.dockHoverAxis=axisBefore;
        dock.recoveryOpen=true;
        dock.DockPointerLeft(true);
        expect(dock.BarInteractionHeld()&&dock.dockHoverAxis==axisBefore,
            "Moving from the recovery icon into its panel reset the hover wave");
        dock.recoveryOpen=false;
        dock.DockPointerLeft(true);
        expect(dock.dockHoverAxis==-FLT_MAX,"Closing recovery outside the Dock did not release hover");
        RECT initial{};GetWindowRect(dock.hwnd,&initial);
        if(NativeMotion(app.model))for(int repeat=0;repeat<2;++repeat){
            dock.StartDockEntrance();expect(dock.dockEnterAt!=0,"Entrance never started");
            auto row=dock.rows.front().rect;
            dock.dockHoverAxis=dock.dockWaveAxis=vertical?(row.top+row.bottom)/2:(row.left+row.right)/2;
            for(int step=0;step<42;++step)dock.AdvanceDockHover(1.f/120);
            expect(dock.dockYieldApplied>0,"The entering Dock constrained the hover wave");
            auto base=dock.visual.Scale();
            auto first=dock.PresentedDockPose(0,NativeInteractionMotion::DockHoverNow());
            auto last=dock.PresentedDockPose(2,NativeInteractionMotion::DockHoverNow());
            auto outset=dock.dockYieldApplied;
            ownedInput(dock,WM_TIMER,NativeBar::DockBodyTimer,0);
            RECT settled{};GetWindowRect(dock.hwnd,&settled);
            expect(EqualRect(&initial,&settled)&&dock.dockEnterAt==0,"Entrance completion moved or resized the Dock HWND");
            expect(dock.visual.Scale()==base&&dock.dockYieldApplied==outset&&
                dock.PresentedDockPose(0,NativeInteractionMotion::DockHoverNow()).offset==first.offset&&
                dock.PresentedDockPose(2,NativeInteractionMotion::DockHoverNow()).offset==last.offset,
                "Entrance completion snapped the body or shifted an edge icon");
            dock.DockPointerLeft(true);
            for(int step=0;step<100;++step)dock.AdvanceDockHover(1.f/120);
            expect(dock.dockYieldApplied==0&&dock.visual.Scale()==float3{1,1,1},"Leaving did not return to the original stable body");
        }
        dock.Close();
    }
    app.model.preferences.Remove(L"dockHoverPercent");app.model.preferences.Remove(L"dockHoverYields");

    // Deliberately leave the owned renderer without a peer while clicking.
    // Down/up must already show the new color before any provider can respond.
    {
        app.shell=std::make_unique<NativeShell>(app,false);
        auto &shell=*app.shell;
        auto &bar=shell.bars[L"pin-owned:dock"];
        bar=std::make_unique<NativeBar>(app,shell,L"pin-owned",true);
        auto &dock=*bar;
        dock.dpi=96;dock.width=56;dock.height=56;dock.iconSize=40;dock.padding=8;dock.gap=8;dock.contentLength=56;
        dock.full={-30000,-30000,-29944,-29944};
        dock.settings=JsonObject::Parse(LR"({"position":"Bottom","hideMode":"Never"})");
        dock.data=JsonObject::Parse(LR"({"focused":{},"dark":false,"dock":{"left":[{"key":"pin","id":"pin","nativeModule":"magic.dock-pin","type":"Plugin","dockPinned":false}],"center":[],"right":[]}})");
        dock.Create();dock.Layout();dock.Draw();
        expect(!IsWindowVisible(dock.hwnd),"Dock pin fixture must remain hidden");
        expect(!dock.rows.empty()&&dock.rows.front().id==L"pin","Dock pin did not get the first input slot");
        auto point=MAKELPARAM(28,28);
        auto paintPin=[&](wchar_t const *name){
            AppearancePng(app.graphics,output+L"/"+name+L".png",56,56,192,[&](auto dc){
                dc->SetTransform(D2D1::Matrix3x2F::Translation(8,8));
                dock.PaintDockItem(dc,0);
            });
        };
        auto click=[&](UINT message,LPARAM pt){ownedInput(dock,message,message==WM_LBUTTONDOWN?MK_LBUTTON:0,pt);};
        const auto &visual=dock.toolbarVisuals.at(L"pin");
        auto releasedKey=visual.rasterKey;
        auto pixels=visual.surface;
        auto paints=dock.itemRedraws;
        paintPin(L"dock-pin-idle");
        click(WM_LBUTTONDOWN,point);
        expect(dock.PresentedDockPin(0)&&!shell.pendingDockPin&&visual.rasterKey!=releasedKey&&
            dock.itemRedraws==paints+1&&visual.surface==pixels,"Dock pin color was not updated on the initial press");
        paintPin(L"dock-pin-pressed");
        auto pressedKey=visual.rasterKey;
        click(WM_LBUTTONUP,point);
        expect(shell.pendingDockPin&&dock.PresentedDockPin(0)&&visual.rasterKey==pressedKey&&dock.itemRedraws==paints+1,
            "Dock pin redrew in its old color while the saved state was pending");
        paintPin(L"dock-pin-released-before-save");
        auto firstToken=shell.pendingDockPin->token;
        auto expectCommand=[&](uint64_t token,bool target){
            bool found=false;
            for(auto it=app.pipe.outgoing.rbegin();it!=app.pipe.outgoing.rend();++it){
                auto request=JsonObject::Parse(to_hstring(*it));
                if(Str(request,L"op")!=L"shell-command")continue;
                auto command=request.GetNamedObject(L"command");
                if(Num(command,L"dockPinToken")!=static_cast<double>(token))continue;
                found=command.HasKey(L"dockPinTarget")&&Bool(command,L"dockPinTarget")==target;
                break;
            }
            expect(found,"Dock pin did not dispatch the color shown at release");
        };
        expectCommand(firstToken,true);
        click(WM_LBUTTONDOWN,point);
        expect(!dock.PresentedDockPin(0),"A second press did not preview unpinning while the first save was pending");
        click(WM_LBUTTONUP,point);
        expect(shell.pendingDockPin&&shell.pendingDockPin->token!=firstToken&&!shell.pendingDockPin->pinned,
            "Rapid Dock pin clicks lost their latest target");
        auto latest=shell.pendingDockPin->token;
        expectCommand(latest,false);
        shell.DockPinResult(firstToken,10);
        expect(shell.pendingDockPin&&shell.pendingDockPin->token==latest,"An earlier save receipt replaced the latest pin color");
        shell.DockPinResult(latest);
        expect(!shell.pendingDockPin&&!dock.PresentedDockPin(0),"Dock pin did not restore the saved color after rejection");
        click(WM_LBUTTONDOWN,point);
        click(WM_CAPTURECHANGED,0);
        click(WM_LBUTTONUP,point);
        expect(!dock.PresentedDockPin(0)&&shell.dockPinSequence==latest,"Lost capture committed a Dock pin");
        click(WM_LBUTTONDOWN,point);
        click(WM_LBUTTONUP,MAKELPARAM(4,4));
        expect(!dock.PresentedDockPin(0)&&shell.dockPinSequence==latest,"Release outside committed a Dock pin");
        click(WM_LBUTTONDOWN,point);
        click(WM_LBUTTONUP,point);
        expect(shell.pendingDockPin&&dock.PresentedDockPin(0),"A normal click did not recover after cancelled input");
        shell.DockPinResult(shell.pendingDockPin->token);
        expect(!shell.pendingDockPin&&!dock.PresentedDockPin(0)&&visual.rasterKey==releasedKey,
            "Rejected pinning kept the pressed glyph color");
        click(WM_LBUTTONDOWN,point);
        click(WM_LBUTTONUP,point);
        expect(shell.pendingDockPin&&shell.pendingDockPin->pinned,"Retry did not keep the new pin target");
        shell.DockPinResult(shell.pendingDockPin->token,11);
        expect(shell.pendingDockPin&&dock.PresentedDockPin(0),"An early save receipt reverted the color before publication");
        auto retainedSurface=get_abi(dock.surface);
        dock.visible=true; // Exercise hide with an owned offscreen host.
        shell.SetWindowsTaskbarVisibility(true);
        expect(retainedSurface&&retainedSurface==get_abi(dock.surface)&&!dock.visible&&!IsWindowVisible(dock.hwnd),
            "Temporary taskbar released the Dock composition surface");
        shell.SetWindowsTaskbarVisibility(false);
        dock.Close();
        shell.Update(JsonObject::Parse(LR"({"configurationRevision":11,"monitors":[]})"));
        expect(!shell.pendingDockPin,"Published Dock pin state retained optimistic feedback");
        app.shell.reset();
    }

    // Exercise the six module slots at the same scale and width used by live Dock items.
    for(float dpi:{96.f,120.f,144.f,192.f})for(float size:{24.f,40.f,64.f})for(bool vertical:{false,true}){
        NativeShell shell(app,false);NativeBar dock(app,shell,L"status-owned",true);
        dock.dpi=dpi;dock.iconSize=size;dock.gap=8;dock.padding=8;
        dock.settings=JsonObject::Parse(LR"({"position":"Bottom","mode":"MinContent"})");
        if(vertical)Put(dock.settings,L"position",std::wstring(L"Left"));
        dock.data=JsonObject::Parse(LR"({
          "dock":{"left":[
           {"key":"cpu","nativeModule":"magic.cpu","type":"Plugin","content":[{"kind":"icon","value":"LuCpu"},{"kind":"text","value":"100%"}]},
           {"key":"gpu","nativeModule":"magic.gpu","type":"Plugin","content":[{"kind":"icon","value":"LuCpu"},{"kind":"text","value":"63%"}]},
           {"key":"title","nativeModule":"magic.focused-title","type":"Plugin","content":[{"kind":"icon","value":"IoDesktopOutline"},{"kind":"text","value":"很长的窗口标题 · a long browser title for the Dock"}]},
           {"key":"storage","nativeModule":"magic.storage","type":"Plugin","content":[{"kind":"icon","value":"BsDeviceHdd"},{"kind":"text","value":"98%"}]},
           {"key":"app","nativeModule":"magic.focused-app","type":"Plugin","content":[{"kind":"icon","value":"IoDesktopOutline"},{"kind":"text","value":"LongApplicationName"}]},
           {"key":"memory","nativeModule":"magic.memory","type":"Plugin","content":[{"kind":"icon","value":"FaMemory"},{"kind":"text","value":"10%"}]}
          ],"center":[],"right":[]},"focused":{}
        })");
        auto axis=dock.DockGroupWidth(L"left")+2*dock.padding;
        dock.width=vertical?size+2*dock.padding:axis;
        dock.height=vertical?axis:size+2*dock.padding;
        dock.contentLength=axis;dock.Layout();
        int modules=0;
        for(size_t i=0;i<dock.rows.size();++i){
            auto &row=dock.rows[i];auto module=Str(dock.entries[i],L"nativeModule");
            if(!NativeDockStatusModule(module))continue;
            ++modules;
            float w=row.rect.right-row.rect.left,h=row.rect.bottom-row.rect.top;
            expect(std::abs((vertical?h:w)-(size*2+dock.gap))<.01f,"Status module did not reserve two Dock slots");
            auto layout=NativeDockStatusLayout::Fit(w,h,vertical);
            expect(layout.text.left>=0&&layout.text.top>=0&&layout.text.right<=w&&layout.text.bottom<=h&&
                (vertical?layout.glyph.bottom<=layout.text.top:layout.glyph.right<=layout.text.left),
                "Status text escaped its slot or overlapped the glyph");
            if(!vertical){
                float maximum=layout.text.right-layout.text.left;
                for(float used:{maximum,maximum*.55f}){
                    auto aligned=layout;aligned.CenterValue(used);
                    expect(std::abs(aligned.glyph.left-(w-aligned.text.left-used))<.01f,
                        "The Dock glyph and value did not leave equal side margins");
                }
            }
        }
        expect(modules==6,"Status module layout missed a requested component");
        if(dpi==144&&size==40)for(bool dark:{false,true}){
            dock.dark=dark;Put(app.model.preferences,L"iconScheme",std::wstring(dark?L"honor-translucent":L"honor-white"));
            auto file=output+L"/dock-status-"+(vertical?std::wstring(L"vertical"):std::wstring(L"horizontal"))+(dark?L"-dark.png":L"-light.png");
            AppearancePng(app.graphics,file,dock.width,dock.height,dpi,[&](auto dc){
                dc->Clear(D2D1::ColorF(dark?0x283946:0xb9dcf2));
                for(size_t i=0;i<dock.rows.size();++i){
                    if(!NativeDockStatusModule(Str(dock.entries[i],L"nativeModule")))continue;
                    auto const &row=dock.rows[i];
                    dc->SetTransform(D2D1::Matrix3x2F::Translation(row.rect.left,row.rect.top));
                    dock.PaintDockItem(dc,static_cast<int>(i));
                }
                dc->SetTransform(D2D1::Matrix3x2F::Identity());
            });
        }
    }
    app.model.preferences=JsonObject{};

    // Drive only the real retained Dock visuals. Synthetic HWND values are
    // identities in the snapshot and are never activated.
    for (auto side : {L"Bottom", L"Top", L"Left", L"Right"}) for (float dpi : {96.f, 144.f, 192.f}) {
        NativeShell shell(app);
        NativeBar dock(app, shell, L"markers-owned", true);
        const bool vertical = std::wstring_view(side) == L"Left" || std::wstring_view(side) == L"Right";
        dock.width = vertical ? 56 : 220;
        dock.height = vertical ? 220 : 56;
        dock.iconSize = 40;
        dock.padding = 8;
        dock.dpi = dpi;
        dock.full = {-30000, -30000, -30000 + static_cast<LONG>(dock.width * dpi / 96),
                     -30000 + static_cast<LONG>(dock.height * dpi / 96)};
        dock.settings = JsonObject::Parse(LR"({"position":"Bottom","hideMode":"Never"})");
        Put(dock.settings, L"position", std::wstring(side));
        dock.data = JsonObject::Parse(LR"({"focused":{},"dark":false})");
        dock.Create();
        for (int i = 0; i < 3; ++i) {
            PopupRow row;
            row.id = row.key = L"mark-app-" + std::to_wstring(i);
            float start = 16.f + i * 64.f;
            row.rect = vertical ? D2D1::RectF(8, start, 48, start+40) : D2D1::RectF(start, 8, start+40, 48);
            row.enabled = true;
            dock.rows.push_back(row);
            JsonObject entry = JsonObject::Parse(LR"({"type":"AppOrFile","windows":[]})");
            Put(entry, L"key", row.id);
            JsonObject window;
            Put(window, L"hwnd", 10. + i);
            entry.GetNamedArray(L"windows").Append(window);
            dock.entries.push_back(entry);
        }
        auto setFocus = [&](double token) {
            Put(dock.data.GetNamedObject(L"focused"), L"hwnd", token);
            dock.Draw();
        };
        auto &mark = dock.dockForeground;
        auto &a = dock.rows[0].id;
        auto &b = dock.rows[1].id;
        auto &d = dock.rows[2].id;
        auto dot = [&](std::wstring const &id) -> NativeDockMarkers::Mark & {
            return dock.toolbarVisuals.at(id).runningDot;
        };
        setFocus(0);
        expect(!IsWindowVisible(dock.hwnd) && !mark.line.visual && dot(a).style.opacity == 1,
               "An idle Dock needs only background dots");
        auto &icon=dock.toolbarVisuals.at(a);
        auto iconPixels=icon.surface;auto painted=dock.itemRedraws;
        bool allowed=NativeMotion(app.model);
        dock.downId=a;dock.Draw();
        expect(icon.pressLayer.Parent()==icon.hoverLayer&&
            icon.pressOffset==NativeInteractionMotion::DockPressTravel*dpi/96&&icon.surface==iconPixels&&dock.itemRedraws==painted,
            "Press rerasterized the Dock icon or altered its hover transform");
        expect(static_cast<bool>(icon.pressLayer.TryGetAnimationController(L"Offset"))==allowed,
            "Press transition does not follow the system animation setting");
        dock.downId.clear();dock.Draw();
        expect(icon.pressOffset==0&&static_cast<bool>(icon.pressLayer.TryGetAnimationController(L"Offset"))==allowed,
            "Fast release did not retarget the press animation");
        app.model.saverActive=true;dock.Draw();
        auto saverPixels=icon.surface;
        dock.downId=a;dock.Draw();
        expect(!icon.pressLayer.TryGetAnimationController(L"Offset")&&icon.pressLayer.Offset().y==NativeInteractionMotion::DockPressTravel*dpi/96,
            "Energy Saver did not use the instantaneous press state");
        dock.downId.clear();dock.Draw();
        expect(icon.pressLayer.Offset().y==0&&icon.surface==saverPixels,"Press feedback remained after release");
        app.model.saverActive=false;
        setFocus(10);
        expect(mark.owner == a && mark.line.visual && dot(a).style.opacity == 0 && dot(b).style.opacity == 1,
               "First active slot did not take ownership from its dot");
        auto line = mark.line.visual;
        auto first = mark.point;
        auto itemPaints = dock.itemRedraws;
        const bool animated = NativeMotion(app.model);
        if (animated) {
            expect(line.TryGetAnimationController(L"Size") != nullptr, "Gray dot did not morph to a line");
            dock.Draw();
            expect(line.TryGetAnimationController(L"Size") != nullptr, "An unchanged snapshot cancelled dot morph");
        }
        setFocus(11);
        expect(mark.owner == b && mark.line.visual == line && dot(a).style.opacity == 1 && dot(b).style.opacity == 0,
               "Foreground switch replaced its mark or left the wrong dots");
        expect(std::abs((vertical ? mark.point.y-first.y : mark.point.x-first.x) - 64*dpi/96) < .01f,
               "Moving mark did not track the destination on its Dock axis");
        if (animated) expect(line.TryGetAnimationController(L"Offset") != nullptr, "Foreground mark jumped slots");
        setFocus(12);
        expect(mark.owner == d && mark.line.visual == line && dot(b).style.opacity == 1 && dot(d).style.opacity == 0,
               "Rapid foreground switch lost its destination or created a second mark");
        expect(dock.itemRedraws == itemPaints, "Focus switch rebuilt icon raster surfaces");
        setFocus(600);
        expect(mark.owner.empty() && mark.line.style.opacity == 0 && dot(d).style.opacity == 1,
               "An external foreground window left the running app highlighted");
        if (animated) expect(line.TryGetAnimationController(L"Size") != nullptr, "Foreground line did not shrink");
        app.model.saverActive = true;
        setFocus(11);
        expect(mark.owner == b && line.Offset() == mark.point && !line.TryGetAnimationController(L"Offset") &&
               !line.TryGetAnimationController(L"Size") && dot(b).visual.Opacity() == 0,
               "Reduced motion did not settle foreground and background indicators");
        dock.entries[1].Insert(L"windows", JsonArray{});
        setFocus(11);
        expect(mark.owner.empty() && mark.line.visual.Opacity() == 0 && dot(b).visual.Opacity() == 0,
               "Closed application retained a running indicator");
        dock.Close();
        expect(!dock.dockForeground.line.visual, "Close retained the foreground composition visual");
        app.model.saverActive = false;
    }
    // Exercise product activation and mouse dispatch on an already-open,
    // owned preview. The fixture stays offscreen and does not acquire focus.
    {NativeShell shell(app);NativeBar dock(app,shell,L"click-preview-owned",true);dock.width=320;dock.height=56;dock.iconSize=40;dock.padding=8;dock.dpi=96;dock.full={-30000,-30000,-29680,-29944};
        dock.settings=JsonObject::Parse(LR"({"position":"Bottom","hideMode":"Never"})");dock.data=JsonObject::Parse(LR"({"dock":{"left":[],"center":[],"right":[]},"focused":{},"dark":false})");dock.Create();
        for(int i=0;i<3;++i){PopupRow row;row.id=row.key=L"app"+std::to_wstring(i);float x=i==0?100.f:i==1?160.f:280.f;row.rect={x,8,x+40,48};row.enabled=true;dock.rows.push_back(row);auto entry=JsonObject::Parse(LR"({"type":"AppOrFile","windows":[{"hwnd":0,"title":"Owned 1"},{"hwnd":0,"title":"Owned 2"}]})");Put(entry,L"key",row.id);dock.entries.push_back(entry);}dock.Draw();dock.dockHasShown=true;
        shell.preview=std::make_unique<NativePreview>(shell);auto &p=*shell.preview;p.kind=L"@magic/dock-preview";p.width=536;p.height=207;p.dpi=96;p.visible=true;p.owner=&dock;p.itemId=dock.rows[0].id;p.shows=1;dock.menuOpen=true;
        p.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP|WS_EX_TOOLWINDOW,L"STATIC",L"Owned preview hold",WS_POPUP,-30148,-30239,536,207,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);p.popupRoot=c.CreateContainerVisual();p.visual=c.CreateSpriteVisual();p.popupRoot.Children().InsertAtTop(p.visual);p.packet=JsonObject::Parse(LR"({"data":{"windows":[]},"payload":{"alignY":"End"}})");
        expect(shell.PreviewFor(dock,0),"Open preview owner was not recognized");shell.ShowPreview(dock,0);expect(p.shows==1&&!p.dismissing,"Ensuring an open preview replayed entry");
        ownedInput(dock,WM_MOUSEMOVE,0,MAKELPARAM(180,12));expect(p.owner==&dock&&!p.dismissing,"Crossing a neighbour inside corridor dismissed preview");
        p.openedByClick=true;
        ownedInput(dock,WM_MOUSEMOVE,0,MAKELPARAM(300,40));
        expect(shell.PreviewFor(dock,0)&&dock.menuOpen,"Pointer travel outside the old corridor dismissed a click-open preview");
        dock.Activate(0);
        expect(!p.owner&&!dock.menuOpen&&!shell.PreviewFor(dock,0)&&p.shows==1,
               "Second activation failed to dismiss the click-open preview");
        p.FinishHide();p.visible=true;p.closing=p.dismissing=false;p.owner=&dock;dock.menuOpen=true;dock.focus=-1;
        ownedInput(dock,WM_MOUSEMOVE,0,MAKELPARAM(300,40));
        expect(!p.owner&&!dock.menuOpen&&!shell.PreviewFor(dock,0),"Pointer-only preview no longer dismissed outside its corridor");
        p.FinishHide();
        if(NativeMotion(app.model)){
            dock.ClearDockHover();
            dock.DockPointer(120,28);
            for(int frame=0;frame<30;++frame)dock.AdvanceDockHover(.016f);
            auto &musicIcon=dock.toolbarVisuals.at(dock.rows[0].id);
            float enlarged=musicIcon.hoverLayer.Scale().x;
            expect(enlarged>1.1f,"Music close fixture did not magnify the source icon");

            p.packet=JsonObject::Parse(LR"({"data":{"dockMedia":{"playing":false},"windows":[]},"payload":{"alignY":"End"}})");
            p.visible=true;p.owner=&dock;p.openedByClick=false;p.previewSide=L"Bottom";dock.menuOpen=true;
            dock.DockPointerLeft(true);
            expect(shell.HoverPreviewOpen(&dock)&&dock.DockHoverTracking(),"Moving from the Dock into the music card lost its hover");
            DWORD foregroundPid=0;
            GetWindowThreadProcessId(GetForegroundWindow(),&foregroundPid);
            Put(dock.data,L"hostPid",static_cast<double>(foregroundPid));
            // Use the real pointer-departure branch against an owned hidden Dock.
            app.model.synthetic=false;
            p.Hide(false);
            app.model.synthetic=true;
            expect(!p.owner&&!dock.menuOpen&&p.popupRoot.TryGetAnimationController(L"Opacity")&&
                musicIcon.hoverLayer.Scale().x==enlarged,"Closing music artwork cut immediately to the original icon size");
            for(int frame=0;frame<5;++frame)dock.AdvanceDockHover(.016f);
            float shrinking=musicIcon.hoverLayer.Scale().x;
            expect(shrinking>1&&shrinking<enlarged,"Closing music artwork skipped the middle of the Dock shrink");
            for(int frame=0;frame<65;++frame)dock.AdvanceDockHover(.016f);
            expect(musicIcon.hoverLayer.Scale().x==1&&!dock.AdvanceDockHover(0),"Music close left the Dock zoom active");
            expect(!IsWindowVisible(dock.hwnd)&&!IsWindowVisible(p.hwnd),"Music fixture showed a live window");
        }
        p.FinishHide();shell.preview.reset();dock.Close();
    }
    int hoverSamples=0,maxHoverRegionChanges=0;
    for(float dpi:{96.f,144.f,192.f})for(bool vertical:{false,true}){
        NativeShell shell(app);NativeBar dock(app,shell,L"hover-input-owned",true);
        dock.dpi=dpi;dock.iconSize=40;dock.padding=8;
        constexpr int slots=16;
        constexpr float span=16+(slots-1)*48+40;
        dock.width=vertical?56:span;dock.height=vertical?span:56;
        dock.full={-30000,-30000,-30000+static_cast<LONG>(std::ceil(dock.width*dpi/96)),
            -30000+static_cast<LONG>(std::ceil(dock.height*dpi/96))};
        dock.settings=JsonObject::Parse(LR"({"position":"Bottom","hideMode":"Never"})");
        if(vertical)Put(dock.settings,L"position",std::wstring(L"Left"));
        dock.data=JsonObject::Parse(LR"({"focused":{},"dark":false})");
        for(int i=0;i<slots;++i){
            PopupRow row;row.id=row.key=L"hover:"+std::to_wstring(i);
            float start=8.f+48*i;
            row.rect=vertical?D2D1_RECT_F{8,start,48,start+40}:D2D1_RECT_F{start,8,start+40,48};
            row.enabled=true;dock.rows.push_back(row);
            JsonObject entry;Put(entry,L"key",row.id);Put(entry,L"type",std::wstring(L"AppOrFile"));
            if(i%2==0)Put(entry,L"iconExecutable",std::wstring(L"msedge.exe"));
            dock.entries.push_back(entry);
        }
        dock.Create();dock.Draw();
        auto itemPaints=dock.itemRedraws,bodyPaints=dock.paints;
        bool motion=NativeMotion(app.model);
        if(motion){
            dock.DockPointer(vertical?40:76,vertical?76:40);
            dock.AdvanceDockHover(.045f);
            auto left=dock.toolbarVisuals.at(dock.rows[0].id).hoverGain.target;
            auto center=dock.toolbarVisuals.at(dock.rows[1].id).hoverGain.target;
            auto right=dock.toolbarVisuals.at(dock.rows[2].id).hoverGain.target;
            expect(left>0&&right>0&&center>left&&std::abs(left-right)<.0001f,
                "Both neighbors must grow during the same classic Dock frame");
            dock.ClearDockHover();
        }
        for(int i=0;i<slots;++i){
            int axis=static_cast<int>(std::lround((28+48*i)*dpi/96));
            int cross=static_cast<int>(std::lround(40*dpi/96));
            ownedInput(dock,WM_MOUSEMOVE,0,MAKELPARAM(vertical?cross:axis,vertical?axis:cross));
            KillTimer(dock.hwnd,100);
            expect(dock.focus==i,"Dock cursor sweep lost the hovered slot");
            dock.AdvanceDockHover(1.f/165);
            ++hoverSamples;
        }
        expect(dock.itemRedraws==itemPaints&&dock.paints==bodyPaints,"Dock cursor movement repainted cached surfaces");
        if(motion){
            auto const &tail=dock.toolbarVisuals.at(dock.rows[slots-4].id).hoverGain;
            expect(tail.target>0,"A passed Dock icon had no trailing return");
        }
        NativeBar::Proc(dock.hwnd,WM_MOUSELEAVE,0,0);
        expect(dock.focus==-1&&dock.dockHoverAxis==-FLT_MAX&&!IsWindowVisible(dock.hwnd),"Dock leave retained hover or showed the fixture");
        if(motion){
            for(int frame=0;frame<100;++frame)dock.AdvanceDockHover(1.f/165);
            auto const &track=dock.toolbarVisuals.at(dock.rows.back().id).hoverGain;
            expect(track.target==0&&!dock.AdvanceDockHover(0),"The Dock did not finish its finite return");
        }
        dock.ClearDockHover();
        dock.visible=true;
        dock.dockPointerClockRetryAt=MAXULONGLONG;
        auto point=[&](int axis){
            LONG along=static_cast<LONG>(std::lround(axis*dpi/96));
            LONG across=static_cast<LONG>(std::lround(40*dpi/96));
            return vertical?POINT{across,along}:POINT{along,across};
        };
        auto moves=dock.dockPointerMoves,updates=dock.dockPointerUpdates;
        dock.QueueDockPointer(point(28));
        for(int i=0;i<1000;++i)dock.QueueDockPointer(point(28+48*(i%slots)));
        expect(dock.dockPointerTimer&&dock.dockPointerUpdates==updates+1,"Dock processed raw pointer packets between frames");
        dock.TickDockPointer();
        expect(dock.dockPointerMoves==moves+1001&&dock.dockPointerUpdates==updates+2&&dock.focus==999%slots,
            "Dock frame did not present the last pointer in a burst");
        for(int i=0;i<100&&(dock.dockPointerTimer||dock.dockPointerFrames);++i){
            if(dock.dockWaveFrame!=NativePreviewMotion::ResizeClock::time_point{})
                dock.dockWaveFrame-=std::chrono::milliseconds(16);
            dock.TickDockPointer();
        }
        expect(!dock.dockPointerTimer&&!dock.dockPointerFrames,"Stationary Dock retained a pointer clock");
        dock.ClearDockHover();
        dock.visible=false;
        dock.dockYieldRoom=32*96/dpi;
        auto region=CreateRectRgn(0,0,0,0);
        auto previous=CreateRectRgn(0,0,0,0);
        int changes=0;
        GetWindowRgn(dock.hwnd,previous);
        for(int pixels=1;pixels<=30;++pixels){
            dock.dockYieldApplied=pixels*96/dpi;
            dock.UpdateDockRegion();
            RECT bounds{};
            expect(GetWindowRgn(dock.hwnd,region)!=ERROR&&GetRgnBox(region,&bounds)!=ERROR&&
                (vertical?bounds.top:bounds.left)<=-pixels,"Rounded region clipped a yielded Dock");
            if(!EqualRgn(region,previous)){++changes;std::swap(region,previous);}
        }
        DeleteObject(region);DeleteObject(previous);
        expect(changes<=4,"A one-pixel yield step repeatedly changed the Win32 region");
        maxHoverRegionChanges=std::max(maxHoverRegionChanges,changes);
        dock.Close();
    }
    std::ofstream report{std::filesystem::path(output+L"/checks.json")};report<<"{\"allPass\":true,\"checks\":"<<checks<<",\"mediaTransitions\":"<<transitions<<",\"peakMediaRasterBytes\":"<<peakMediaBytes<<",\"hoverSamples\":"<<hoverSamples<<",\"maxHoverRegionChangesPer30Steps\":"<<maxHoverRegionChanges<<",\"formalDesktopLoaded\":false,\"realMediaPlayback\":false,\"realPointerMoved\":false}";return 0;
}
