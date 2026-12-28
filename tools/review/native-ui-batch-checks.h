#pragma once
#include "native-r3-notification-layout-checks.h"
// UI-01..09: owned fixtures and hidden render hosts. No actual desktop lease,
// radio commands, user windows, files, configuration or real display changes.
inline int CheckUiBatch(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;
    int checks=0;auto expect=[&](bool ok,char const *why){if(!ok){std::ofstream f{std::filesystem::path(output+L"/failure.txt")};f<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    {
        App stalled;
        auto send=[&](wchar_t const *op,std::function<void(JsonObject const &)> done={}){
            JsonObject request;Put(request,L"op",std::wstring(op));return stalled.Request(request,std::move(done));
        };
        for(int i=0;i<96;++i)expect(send(L"telemetry"),"The background burst was not accepted up to its cap");
        int rejected=0;
        expect(!send(L"shell-icons",[&](auto const &reply){
            if(!Bool(reply,L"ok")&&Bool(reply,L"background"))++rejected;
        })&&rejected==1,"A rejected background read lost its callback or was shown as an error");
        for(int i=96;i<120;++i)expect(send(L"open"),"Background work crowded out a user action");
        expect(!send(L"open",[&](auto const &reply){if(!Bool(reply,L"ok"))++rejected;})&&rejected==2&&stalled.callbacks.empty(),
            "A saturated connection did not release the rejected action");
        expect(send(L"finishOutbound"),"A saturated action queue lost its reserved completion slot");
        for(int i=121;i<128;++i)expect(send(L"popup-result"),"Protocol capacity was not reserved");
        expect(!send(L"popup-result")&&stalled.pipe.outgoing.size()==128,"The hard IPC bound must reject without throwing");
        stalled.pipe.outgoing.clear();
        expect(send(L"open")&&stalled.pipe.outgoing.size()==1,"A formerly busy connection did not accept new actions");
    }
    auto c=app.graphics.compositor;
    auto init=[&](NativePopup &p,float dpi=96.f){p.dpi=dpi;p.visible=true;p.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP|WS_EX_TOOLWINDOW,L"STATIC",L"Owned UI batch host",WS_POPUP,-30000,-30000,static_cast<int>(p.width*dpi/96),static_cast<int>(p.height*dpi/96),nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        expect(p.hwnd&&!IsWindowVisible(p.hwnd),"Fixture created a visible host");
        auto& shared=app.graphics.previews;
        p.CreateVisualTree(p.DockWindowPreview()&&shared.Initialize(app.graphics.d2d.get())?&shared:nullptr);
        p.popupRoot.Size({p.width*dpi/96,p.height*dpi/96});};
    {
        std::array<BYTE,64> glyph{};
        for(int i=0;i<8;++i)for(int c=0;c<4;++c)
            glyph[i*4+c]=i%2==0?255:96; // premultiplied white with antialiased edges
        expect(NeutralTrayGlyph(glyph),"An antialiased white tray glyph was treated as ordinary artwork");
        auto withBadge=glyph;
        withBadge[0]=0;withBadge[1]=60;withBadge[2]=200;
        expect(!NeutralTrayGlyph(withBadge),"A saturated tray status badge was recolored");
        auto twoTones=glyph;
        twoTones[0]=twoTones[1]=twoTones[2]=0;
        expect(!NeutralTrayGlyph(twoTones),"A two-tone tray icon lost its contrast");
        std::fill(glyph.begin(),glyph.end(),255);
        expect(!NeutralTrayGlyph(glyph),"Opaque tray artwork was classified as a mask");
    }
    for(bool user:{false,true}){
        NativePopup power(app);
        auto packet=JsonObject::Parse(LR"({"token":"owned-countdown","data":{"measurement":true,"powerTimers":{"shutdown":{}}},"payload":{"desiredPosition":{"x":440,"y":380},"alignX":"Center","alignY":"Start"},"account":{"name":"Countdown fixture"}})");
        Put(packet,L"kind",std::wstring(user?L"@magic/user-menu":L"@magic/power-menu"));
        auto data=packet.GetNamedObject(L"data");
        if(!user)data.Insert(L"rows",JsonArray::Parse(LR"([{"id":"shutdown","label":"Shutdown"}])"));
        auto state=data.GetNamedObject(L"powerTimers").GetNamedObject(L"shutdown");
        auto now=NativePowerMenu::AwakeMilliseconds();
        Put(state,L"deadline",static_cast<double>(now+5000));
        Put(state,L"minutes",1);
        power.Show(packet);
        expect(power.visible&&power.powerTimerSelection.empty()&&power.powerTimerPaintAt>now,
            "A visible, collapsed countdown did not arm its repaint");
        auto redraws=power.redraws;
        SendMessageW(power.hwnd,WM_TIMER,NativePopup::PowerTimerPaint,0);
        expect(power.redraws==redraws+1&&power.powerTimerPaintAt>0,"The countdown message did not paint its visible badge");
        Put(state,L"deadline",static_cast<double>(now-1));
        SendMessageW(power.hwnd,WM_TIMER,NativePopup::PowerTimerPaint,0);
        expect(power.redraws==redraws+2&&!power.powerTimerPaintAt,"An expired countdown left a paint timer running");
        Put(state,L"deadline",static_cast<double>(now+5000));
        power.Draw();
        power.FinishHide();
        redraws=power.redraws;
        SendMessageW(power.hwnd,WM_TIMER,NativePopup::PowerTimerPaint,0);
        expect(power.redraws==redraws&&!power.powerTimerPaintAt&&!KillTimer(power.hwnd,NativePopup::PowerTimerPaint),
            "A hidden power panel kept refreshing the countdown");
    }
    for(bool saver:{false,true}){
        auto ink=NativeDesktopPlacement::GuideBorder(saver);
        expect(ink.R==255&&ink.G==255&&ink.B==255&&ink.A==(saver?255:199),"Drop marker lost the prototype tint or the solid saver edge");
    }
    app.model.saverActive=false;
    for(float scale:{1.f,1.5f,2.f})for(auto side:{L"Bottom",L"Top",L"Left",L"Right"}){
        RECT panel{static_cast<LONG>(-900*scale),static_cast<LONG>(100*scale),static_cast<LONG>(-100*scale),static_cast<LONG>(300*scale)};
        RECT icon=side==std::wstring(L"Top")?RECT{-520,20,-480,60}:side==std::wstring(L"Left")?RECT{-980,180,-940,220}:side==std::wstring(L"Right")?RECT{-60,180,-20,220}:RECT{-520,340,-480,380};
        // Scale both physical rectangles, using a negative-origin monitor.
        panel={static_cast<LONG>(-900*scale),static_cast<LONG>(100*scale),static_cast<LONG>(-100*scale),static_cast<LONG>(300*scale)};icon={static_cast<LONG>(icon.left*scale),static_cast<LONG>(icon.top*scale),static_cast<LONG>(icon.right*scale),static_cast<LONG>(icon.bottom*scale)};
        POINT middle=side==std::wstring(L"Top")?POINT{static_cast<LONG>(-500*scale),static_cast<LONG>(80*scale)}:side==std::wstring(L"Left")?POINT{static_cast<LONG>(-920*scale),static_cast<LONG>(200*scale)}:side==std::wstring(L"Right")?POINT{static_cast<LONG>(-80*scale),static_cast<LONG>(200*scale)}:POINT{static_cast<LONG>(-500*scale),static_cast<LONG>(320*scale)};
        expect(NativePreviewMotion::Bridge(middle,icon,panel,side),"Preview corridor lost straight travel at a DPI/edge");
        POINT outside{static_cast<LONG>(-890*scale),static_cast<LONG>(338*scale)};if(side==std::wstring(L"Bottom"))expect(!NativePreviewMotion::Bridge(outside,icon,panel,side),"Preview corridor retained a diagonal departure");
    }
    for(float dpi:{96.f,144.f,192.f}){
        NativeShell shell(app);NativeBar dock(app,shell,L"owned",true);dock.dpi=dpi;dock.width=160;dock.height=56;dock.iconSize=40;dock.gap=8;dock.padding=8;dock.settings=JsonObject::Parse(LR"({"position":"Bottom"})");
        dock.toolbarRoot=c.CreateContainerVisual();dock.toolbarLayer=c.CreateContainerVisual();dock.toolbarRoot.Children().InsertAtTop(dock.toolbarLayer);dock.data=JsonObject::Parse(LR"({"dock":{"left":[],"center":[],"right":[]},"focused":{}})");
        auto media=JsonObject::Parse(LR"({"type":"Media","id":"media","key":"media","label":"媒体","hasPlayer":false})");auto ordinary=JsonObject::Parse(LR"({"type":"AppOrFile","key":"app"})");expect(dock.ItemWidth(media)==dock.ItemWidth(ordinary),"Idle media retained expanded width");
        media.Insert(L"hasPlayer",JsonValue::CreateBooleanValue(true));expect(dock.ItemWidth(media)>dock.ItemWidth(ordinary),"Existing media content failed to expand");
        for(auto side:{L"Bottom",L"Top",L"Left",L"Right"}){Put(dock.settings,L"position",std::wstring(side));dock.SyncToolbarVisuals();auto clip=dock.toolbarLayer.Clip().as<InsetClip>();expect(clip!=nullptr,"Dock viewport starts unclipped");if(dock.Vertical())expect(clip.TopInset()==0&&clip.BottomInset()==0,"Vertical Dock leaks along its scrolling axis");else expect(clip.LeftInset()==0&&clip.RightInset()==0,"Horizontal Dock leaks along its scrolling axis");}
    }
    for(bool saver:{false,true})for(auto type:{L"@magic/network-popup",L"@magic/bluetooth-popup"}){
        app.model.saverActive=saver;NativePopup p(app);p.kind=type;p.width=360;p.height=500;p.packet=std::wstring(type)==L"@magic/network-popup"?CompactWifiPacket():CompactBluetoothPacket(2);p.token=Str(p.packet,L"token");p.BuildRows();init(p,192);p.Draw();
        auto r=std::find_if(p.rows.begin(),p.rows.end(),[](auto const &r){return r.id==L"bt-discover"||r.id.starts_with(L"scan:");});expect(r!=p.rows.end(),"Fixture refresh row missing");
        auto row=*r;expect(p.StartRefreshFeedback(row)&&!p.StartRefreshFeedback(row),"Repeated clicks bypass refresh gate");
        if(NativeFeedbackMotion(app.model))expect(p.refreshVisual&&p.refreshBytes<=64*1024&&p.refreshVisual.TryGetAnimationController(L"RotationAngleInDegrees"),"Refresh feedback failed in normal/saver mode");
        auto bytes=p.refreshBytes;auto deadline=p.refreshUntil;p.BuildRows();p.Draw();expect(p.refreshBytes==bytes,"Provider redraw restarted/reallocated refresh feedback");
        auto update=JsonObject::Parse(p.packet.Stringify());auto extra=JsonObject::Parse(LR"({"id":"device:extra","label":"New device","detail":"已配对"})");update.GetNamedObject(L"data").GetNamedArray(L"rows").Append(extra);p.Update(update);p.FinishResize(true,false);expect(p.refreshUntil==deadline&&p.refreshBytes==bytes&&!p.StartRefreshFeedback(row),"Fast provider result cut off the three rotations");p.StopRefreshFeedback();expect(!p.refreshVisual&&!p.refreshSurface&&!p.refreshBytes&&p.refreshId.empty(),"Refresh left animation resources after completion");p.DestroyHost();p.visible=false;
    }
    app.model.saverActive=false;
    {NativePopup p(app);p.kind=L"@magic/media-popup";p.width=360;p.height=650;p.packet=CompactSoundPacket();auto rows=p.packet.GetNamedObject(L"data").GetNamedArray(L"rows");JsonObject track;Put(track,L"id",std::wstring(L"track:owned"));Put(track,L"label",std::wstring(L"这是一个需要平滑滚动显示的很长很长媒体标题 / Long media title beyond the visible viewport"));Put(track,L"detail",std::wstring(L"示例艺术家"));rows.Append(track);p.BuildRows();init(p);p.Draw();
        expect(p.textMarquees.contains(L"track:owned")&&p.marqueeBytes>0&&p.marqueeBytes<=2*1024*1024,"Long title failed to create bounded retained text");auto pixels=p.textMarquees.at(L"track:owned").surface;p.Draw();expect(p.textMarquees.at(L"track:owned").surface==pixels,"Unchanged title rerasterized on every paint");
        AppearancePng(app.graphics,output+L"/media-long-light.png",360,650,96,[&](ID2D1DeviceContext *ctx){NativePaint bg(ctx,app.graphics,false);bg.Fill({0,0,360,650},D2D1::ColorF(0xc8bbae));p.materialPreview=true;bg.Material({10,10,350,640},p.MaterialTier(),p.Glass(),NativeMetrics::FloatingRadius);p.resizePainting=true;p.PaintFunctionalPanel(ctx);p.resizePainting=false;});
        Put(track,L"label",std::wstring(L"短标题"));p.BuildRows();p.Draw();expect(p.textMarquees.empty()&&p.marqueeBytes==0,"Short title retained a scrolling loop");
        Put(track,L"label",std::wstring(L"恢复成长媒体标题，必须在下一次播放时从开头重新滚动 / Very long title"));p.BuildRows();p.Draw();expect(!p.textMarquees.empty(),"Track replacement failed to restart marquee");p.FinishHide();expect(!p.marqueeBytes&&p.textMarquees.empty(),"Hidden panel retained marquee resources");p.DestroyHost();}
    {
        // Use real EDIT controls and notifications. Row-only tests cannot observe
        // EN_CHANGE when the user switches away from a stopped timer.
        NativePopup p(app);p.kind=L"@magic/calendar-popup";p.token=L"owned-clock";
        p.width=330;p.height=490;p.year=p.selectedYear=2026;p.month=p.selectedMonth=12;p.selectedDay=12;
        p.packet=JsonObject::Parse(LR"({"token":"owned-clock","payload":{"desiredPosition":{"x":60,"y":50},"alignY":"Start"},"data":{"clockTools":{"view":"countdown","countdownMs":1500000}}})");
        init(p);
        SetWindowLongPtrW(p.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&p));
        SetWindowLongPtrW(p.hwnd,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&NativePopup::Proc));
        p.BuildRows();
        auto select=[&](wchar_t const *id){
            for(int i=0;i<static_cast<int>(p.rows.size());++i)if(p.rows[i].id==id&&p.rows[i].enabled){p.Activate(i);return;}
            expect(false,"Clock tab missing or locked during input");
        };
        auto acknowledge=[&](wchar_t const *view,wchar_t const *error=L""){
            auto update=JsonObject::Parse(p.packet.Stringify());
            auto data=update.GetNamedObject(L"data");
            Put(data.GetNamedObject(L"clockTools"),L"view",std::wstring(view));Put(data,L"clockError",std::wstring(error));
            p.Update(update);
        };
        for(int i=0;i<4;++i){
            expect(p.edits.size()==2&&!p.calendarDirty,"Reopened timer has a phantom draft");
            select(L"clock:stopwatch");auto first=app.nextId;
            select(L"clock:countdown");select(L"clock:calendar");
            expect(app.nextId==first&&p.calendarQueuedTab==L"clock:calendar","Rapid tabs lost the final click or duplicated a command");
            acknowledge(L"stopwatch");
            expect(p.edits.empty()&&!p.calendarDirty&&p.calendarPendingUntil,"Timer teardown submitted empty fields or lost the next tab");
            auto next=JsonObject::Parse(to_hstring(app.pipe.outgoing.back())).GetNamedObject(L"result");
            expect(Str(next,L"id")==L"clock:calendar"&&!Bool(next,L"clockEdited"),"Hidden fields leaked into clock navigation");
            acknowledge(L"calendar");select(L"clock:countdown");acknowledge(L"countdown");
            expect(!p.calendarPendingUntil&&!p.calendarTimedOut&&p.CalendarView()==L"countdown","Clock did not recover after tab sequence");
        }
        SetWindowTextW(p.edits.at(L"clock:cd-minutes"),L"");
        expect(p.calendarDirty,"Real timer edit did not reach EN_CHANGE");
        select(L"clock:cd-toggle");acknowledge(L"countdown",L"invalid minutes");
        expect(!p.calendarPendingUntil&&p.calendarDirty,"Rejected timer draft left the panel pending");
        select(L"clock:calendar");acknowledge(L"calendar");
        expect(!p.calendarDirty&&p.edits.empty()&&!p.calendarPendingUntil,"Invalid timer draft trapped Today");
        p.FinishHide();p.DestroyHost();
    }
    {
        NativePopup p(app);
        p.kind=L"@magic/calendar-popup";p.width=320;p.year=p.selectedYear=2026;
        p.month=p.selectedMonth=11;p.selectedDay=20;p.firstWeekday=1;p.materialPreview=true;
        p.packet=JsonObject::Parse(LR"({"data":{},"payload":{}})");
        p.BuildRows();
        auto index=[&](std::wstring_view key){
            auto row=std::find_if(p.rows.begin(),p.rows.end(),[&](auto const &r){return r.key==key;});
            expect(row!=p.rows.end(),"Calendar test target is missing");
            return static_cast<int>(row-p.rows.begin());
        };
        auto heading=[&]() -> PopupRow const & {return p.rows[index(L"heading")];};
        auto previous=p.rows[index(L"previous")].rect,next=p.rows[index(L"next")].rect;
        expect(heading().label==L"2026年11月20日 星期五"&&p.rows[index(L"day:2026-11-20")].active,
            "Selected date and weekday are missing from the calendar heading");
        expect(heading().rect.top==previous.top&&heading().rect.top==next.top&&previous.right<=heading().rect.left&&heading().rect.right<=next.left&&
            p.rows[index(L"day:2026-11-1")].rect.top>=heading().rect.bottom,
            "Calendar heading and navigation arrows must share one non-overlapping line");
        AppearancePng(app.graphics,output+L"/calendar-date-192.png",p.width,p.height,192,[&](auto ctx){p.PaintPreview70(ctx);});
        p.Activate(index(L"next"));
        expect(heading().label==L"2026年12月"&&p.selectedMonth==11&&p.selectedDay==20,"Browsing changed the selected date");
        p.Activate(index(L"day:2026-12-1"));
        expect(heading().label==L"2026年12月1日 星期二","Choosing a date did not update the heading");
        p.english=true;p.BuildRows();
        expect(heading().label==L"Tuesday, Dec 1, 2026","English calendar heading missed the localized weekday");
        p.year=p.selectedYear=2026;p.month=p.selectedMonth=9;p.selectedDay=30;p.BuildRows();
        expect(NativeContextStyle::TextWidth(app.graphics,heading().label,NativePanelType::Title,600)<=heading().rect.right-heading().rect.left,
            "A long English calendar heading does not fit beside the arrows");
        p.Activate(index(L"heading"));
        expect(p.yearMode&&heading().label==L"2026"&&p.rows[index(L"month:1")].rect.top>=heading().rect.bottom,"Year picker overlaps its title");
        p.Activate(index(L"clock:calendar"));
        SYSTEMTIME now{};GetLocalTime(&now);
        expect(!p.yearMode&&p.selectedYear==now.wYear&&p.selectedMonth==now.wMonth&&p.selectedDay==now.wDay,
            "Today failed to restore the selected date");
    }
    for(float dpi:{96.f,192.f}){
        NativePopup p(app);p.kind=L"@magic/system-tray";p.trayList=true;
        p.width=NativePanelLayout::TrayWidth(true);p.height=250;
        p.packet=JsonObject::Parse(LR"({"data":{"rows":[
            {"id":"tray:qq","control":"tray","label":"QQ"},
            {"id":"tray:status","control":"tray","label":"  系统代理: off\r\n  TUN: off  "},
            {"id":"tray:long","control":"tray","label":"天空岛的注视 Gaze Of Celestia · 正在播放的音乐状态要完整保留"}
        ]}})");
        p.BuildRows();init(p,dpi);p.Draw();
        expect(p.rows[1].label==L"系统代理: off · TUN: off"&&p.rows[2].label.find(L'\n')==std::wstring::npos,
            "Tray list changed the status order or retained newlines");
        if(NativeMotion(app.model)){
            auto it=p.textMarquees.find(L"tray:long");
            expect(it!=p.textMarquees.end()&&it->second.text.TryGetAnimationController(L"Offset")&&
                !p.textMarquees.contains(L"tray:qq")&&p.marqueeBytes<=2*1024*1024,
                "Only overflowing tray labels should scroll on a bounded surface");
            auto const label=NativePanelLayout::TrayLabel(p.rows[2].rect);
            auto clip=it->second.clip;
            expect(clip.Size().x==(label.right-label.left)*dpi/96&&label.right<NativePanelLayout::TrayPin(p.rows[2].rect,true).left,
                "Tray scroll clip covered its pin");
            auto old=it->second.surface;p.Draw();
            expect(p.textMarquees.at(L"tray:long").surface==old,"Unchanged tray status restarted the scroll");
        }
        p.trayList=false;p.BuildRows();p.Draw();
        expect(p.textMarquees.empty()&&!p.marqueeBytes,"Grid tray retained list scrolling");
        p.trayList=true;p.BuildRows();p.Draw();
        app.model.saverActive=true;p.Draw();
        expect(p.textMarquees.empty()&&!p.marqueeBytes,"Energy saver retained tray text motion");
        app.model.saverActive=false;p.Draw();p.FinishHide();
        expect(p.textMarquees.empty()&&!p.marqueeBytes,"Hidden tray retained scrolling surfaces");
        p.DestroyHost();
    }
    for(bool saver:{false,true}){app.model.saverActive=saver;NativeRecovery panel(app);panel.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned recovery motion",WS_POPUP,-30000,-30000,400,300,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);panel.root=c.CreateContainerVisual();panel.root.Size({400,300});panel.visual=c.CreateSpriteVisual();panel.root.Children().InsertAtTop(panel.visual);panel.BeginOpening();
        if(NativeFeedbackMotion(app.model))expect(panel.opening&&panel.root.TryGetAnimationController(saver?L"Opacity":L"Scale"),"Recovery entry missing in normal/saver mode");panel.FinishOpening();panel.Close(false);
        if(NativeFeedbackMotion(app.model))expect(panel.closing&&panel.hwnd&&panel.root.TryGetAnimationController(L"Opacity"),"Recovery close still hard-cuts");panel.Close(false,true);expect(!panel.hwnd&&!panel.root&&!panel.surfaceBytes,"Recovery close failed to release resources");}
    app.model.saverActive=false;
    // Each DComp thumbnail originates in an owned offscreen window.
    expect(app.graphics.previews.Initialize(app.graphics.d2d.get()),"Win11 preview compositor unavailable");
    std::array<HWND,3> thumbnailSources{};
    constexpr std::array<SIZE,3> sourceSizes{{{720,450},{490,700},{1120,420}}};
    for(size_t i=0;i<thumbnailSources.size();++i){
        auto &source=thumbnailSources[i];
        auto size=sourceSizes[i];
        source=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Owned thumbnail source",WS_POPUP,
                               -32000,-32000,size.cx,size.cy,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        expect(source!=nullptr,"Could not create an owned thumbnail source");
        ShowWindow(source,SW_SHOWNOACTIVATE);
    }
    DwmFlush();
    // The first Dock render must mount a source that is already minimized.
    ShowWindow(thumbnailSources[1],SW_SHOWMINNOACTIVE);
    expect(IsIconic(thumbnailSources[1])!=FALSE,"Could not minimize the owned Dock thumbnail source");
    ShowWindow(thumbnailSources.back(),SW_SHOWMINNOACTIVE);
    expect(IsIconic(thumbnailSources.back()),"The owned DWM source was not minimized before its first preview");
    DwmFlush();
    for(float dpi:{96.f,144.f,192.f}){
        NativeShell shell(app,false);
        NativeBar dock(app,shell,L"owned-preview-trigger",true);
        dock.dpi=dpi;dock.width=64;dock.height=56;
        dock.settings=JsonObject::Parse(LR"({"position":"Bottom","hideMode":"Never"})");
        dock.data=JsonObject{};
        DWORD foregroundPid=0;GetWindowThreadProcessId(GetForegroundWindow(),&foregroundPid);
        Put(dock.data,L"hostPid",static_cast<double>(foregroundPid));
        float unit=dpi/96;
        dock.full={-28740,-28980,-28740+static_cast<LONG>(dock.width*unit),-28980+static_cast<LONG>(dock.height*unit)};
        dock.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"Owned Dock trigger",WS_POPUP,dock.full.left,dock.full.top,
                                 dock.full.right-dock.full.left,dock.full.bottom-dock.full.top,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        SetWindowLongPtrW(dock.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&dock));
        PopupRow icon;icon.id=L"explorer";icon.rect={8,8,56,48};dock.rows.push_back(icon);
        JsonArray windows;
        for(size_t i=0;i<thumbnailSources.size();++i){
            JsonObject row;Put(row,L"hwnd",static_cast<double>(reinterpret_cast<UINT_PTR>(thumbnailSources[i])));
            constexpr wchar_t const *titles[]{L"横向窗口",L"竖向窗口",L"超宽窗口"};
            Put(row,L"title",std::wstring(titles[i]));windows.Append(row);
        }
        JsonObject entry;entry.Insert(L"windows",windows);dock.entries.push_back(entry);
        shell.preview=std::make_unique<NativePreview>(shell);
        auto &p=*shell.preview;
        p.owner=&dock;p.openedByClick=true;p.itemId=icon.id;dock.menuOpen=true;
        p.kind=L"@magic/dock-preview";
        expect((p.HostStyle()&WS_EX_NOREDIRECTIONBITMAP)!=0,"Dock preview still gets a redirected GDI backdrop");
        p.packet=JsonObject::Parse(LR"({"data":{"windows":[]},"payload":{"desiredPosition":{"x":-28700,"y":-29000},"alignX":"Center","alignY":"End"}})");
        p.Data().Insert(L"windows",windows);
        auto payload=p.packet.GetNamedObject(L"payload");
        auto work=RECT{-30300,-30700,-27100,-27200};
        p.dpi=dpi;
        p.previewLayout=p.DockPreviewLayout(payload,work,windows);
        auto narrow=p.DockPreviewLayout(payload,{-30000,-30500,-30000+static_cast<LONG>(340*unit),-30500+static_cast<LONG>(480*unit)},windows);
        auto capped=NativePreviewMotion::ImageBounds(narrow.cards[2].rect);
        expect(narrow.cards[0].rect.top<narrow.cards[1].rect.top&&
            narrow.cards[1].rect.top<narrow.cards[2].rect.top&&
            narrow.VerticalNeighbor(0,1)==1&&narrow.VerticalNeighbor(1,-1)==0&&
            narrow.contentHeight>(narrow.bounds.bottom-narrow.bounds.top)/unit&&
            narrow.cards[2].rect.bottom-narrow.cards[2].rect.top<NativePreviewMotion::CardHeight&&
            std::abs((capped.right-capped.left)/(capped.bottom-capped.top)-sourceSizes[2].cx/static_cast<float>(sourceSizes[2].cy))<.01f,
            "Narrow layout left padding around the capped image or lost keyboard navigation");
        p.width=(p.previewLayout.bounds.right-p.previewLayout.bounds.left)/unit;
        p.height=(p.previewLayout.bounds.bottom-p.previewLayout.bounds.top)/unit;
        p.previewOrigin={-25,p.height};
        init(p,dpi);
        p.PositionDockPreview(p.previewLayout.bounds);
        SetWindowLongPtrW(p.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&p));
        auto popup=p.hwnd;
        p.popupRoot.Opacity(0);
        p.BuildRows();
        p.Draw();
        expect(p.previewThumbnails.LiveCount()==3&&p.previewThumbnails.Live(thumbnailSources[1]),"The opening frame lost a live or minimized thumbnail");
        auto retained=p.previewThumbnails.items.at(thumbnailSources[1]).shared.id;
        bool motion=NativeMotion(app.model);
        if(motion){
            auto preparedRaster=p.surface;
            p.AnimatePanel(false);
            expect(p.opening&&p.popupRoot.CenterPoint().x==-25*unit&&p.surfaceBytes>0&&
                   p.popupRoot.TryGetAnimationController(L"Opacity")&&p.previewThumbnails.LiveCount()==3,
                   "Dock chrome and thumbnails did not start under the same motion root");
            NativePopup::Proc(p.hwnd,WM_TIMER,89,0);
            expect(!p.opening&&p.surface==preparedRaster&&p.previewThumbnails.items.at(thumbnailSources[1]).shared.id==retained,
                   "Preview completion repainted pixels or reregistered a live source");
            expect(!KillTimer(p.hwnd,89),"Preview completion left its temporary timer active");
        }
        using namespace NativePreviewMotion;
        expect(!p.materialVisual&&!p.glassSheet.root,"Window preview painted a rounded background behind its cards");
        for(size_t i=0;i<thumbnailSources.size();++i){
            auto rect=p.rows[2*i].rect,image=ImageBounds(rect);
            auto source=sourceSizes[i];
            auto const &mount=p.previewThumbnails.items.at(thumbnailSources[i]);
            auto destination=mount.destination;
            float aspect=source.cx/static_cast<float>(source.cy);
            expect(std::abs(rect.bottom-rect.top-CardHeight)<.01f&&
                std::abs((image.right-image.left)/(image.bottom-image.top)-aspect)<.01f&&
                std::abs((destination.right-destination.left)/static_cast<float>(destination.bottom-destination.top)-aspect)<.015f,
                "Landscape, portrait, or ultrawide thumbnails are stretched or use different heights");
            expect(p.rows[2*i+1].rect.top>=image.bottom,"Close action covers the thumbnail rather than staying beside the title");
            expect(mount.shared.visual&&mount.frame.Children().Count()==1&&
                mount.frame.Children().First().Current()==mount.image&&
                mount.frame.Parent()==p.previewCards.Parent(thumbnailSources[i])&&p.previewCards.viewport.Parent()==p.popupRoot&&
                p.previewCards.Parent(thumbnailSources[i]).Children().Count()==2&&p.previewCards.Parent(thumbnailSources[i]).Clip().try_as<CompositionGeometricClip>()&&
                mount.frame.Clip().try_as<CompositionGeometricClip>()&&
                std::abs(mount.contour.CornerRadius().x-CardRadius*unit)<.01f&&
                mount.contour.Size().x==mount.card.right-mount.card.left,
                "Live image escaped the shared rounded card contour or the animated root");
        }
        auto first=p.rows[0].rect,second=p.rows[2].rect;
        auto hoverSurface=p.surface;
        auto redraws=p.redraws;
        auto mountPosition=p.previewThumbnails.items.at(thumbnailSources[1]).destination;
        auto hoverCard=[&](D2D1_RECT_F rect){
            auto x=std::lround((p.contentX+(rect.left+rect.right)/2)*unit);
            auto y=std::lround((p.contentY+(rect.top+rect.bottom)/2)*unit);
            NativePopup::Proc(popup,WM_MOUSEMOVE,0,MAKELPARAM(x,y));
        };
        hoverCard(first);
        expect(p.hover==0&&p.previewCards.items.at(thumbnailSources[0]).raised&&p.previewCards.items.at(thumbnailSources[0]).root.TryGetAnimationController(L"Scale"),"The first window preview did not show parent-pose feedback");
        hoverCard(second);
        auto const &mount=p.previewThumbnails.items.at(thumbnailSources[1]);
        expect(p.hover==2&&p.previewCards.items.at(thumbnailSources[1]).raised&&p.previewCards.items.at(thumbnailSources[1]).root.TryGetAnimationController(L"Scale")&&p.surface==hoverSurface&&p.redraws==redraws&&
            mount.shared.id==retained&&EqualRect(&mount.destination,&mountPosition),
            "Crossing window previews repainted the rail or moved its live thumbnail");
        NativePopup::Proc(popup,WM_MOUSELEAVE,0,0);
        expect(p.hover==-1&&!(p.previewCards.items.at(thumbnailSources[1]).state&1)&&p.redraws==redraws,
            "Leaving a window preview repainted the rail or retained hover feedback");
        auto hitScreen=[&](float x,float y){
            POINT point{std::lround(x*unit),std::lround(y*unit)};
            ClientToScreen(p.hwnd,&point);
            return NativePopup::Proc(p.hwnd,WM_NCHITTEST,0,MAKELPARAM(point.x,point.y));
        };
        expect(hitScreen((first.left+first.right)/2,(first.top+first.bottom)/2)==HTCLIENT&&
               hitScreen((first.right+second.left)/2,(first.top+first.bottom)/2)==HTTRANSPARENT&&
               hitScreen(first.left+1,first.top+1)==HTTRANSPARENT,
               "The gaps or rounded corners caught a click");
        if(dpi==144){
            for(bool dark:{false,true}){
                p.dark=dark;
                AppearancePng(app.graphics,output+(dark?L"/window-preview-dark.png":L"/window-preview-light.png"),p.width,p.height,dpi,
                    [&](auto dc){dc->Clear(D2D1::ColorF(dark?0x29384b:0x8db9dc));p.PaintDockPreview(dc);});
            }
            p.dark=false;
        }
        auto raster=p.surface;
        float openWidth=p.width;
        RECT oldBounds{};GetWindowRect(popup,&oldBounds);

        JsonArray two;two.Append(windows.GetAt(0));two.Append(windows.GetAt(1));
        dock.entries[0].Insert(L"windows",two);
        auto twoBounds=p.DockPreviewLayout(payload,work,two).bounds;
        float twoWidth=(twoBounds.right-twoBounds.left)/unit;
        p.UpdateDockPreviewList(two,payload,work);
        expect(p.hwnd==popup&&p.rows.size()==4&&p.visible&&dock.menuOpen&&p.previewThumbnails.LiveCount()==2,
               "Closing the rightmost window recreated or dismissed the preview");
        expect(p.previewThumbnails.items.at(thumbnailSources[1]).shared.id==retained,"Close re-registered a surviving thumbnail");
        if(motion){
            expect(p.previewResize.Active()&&p.width==openWidth,"First close snapped to its narrower width");
            p.TickDockPreviewResize(p.previewResize.started+NativePreviewMotion::ResizeDuration/2);
            RECT host{};GetWindowRect(p.hwnd,&host);
            expect(EqualRect(&host,&oldBounds)&&p.ContentScreenRect().left>host.left,
                   "Live reflow resized the HWND instead of retaining its fixed envelope");
            expect(p.width<openWidth&&p.width>twoWidth&&p.surface==raster,"Closing width did not interpolate on the retained raster");
        }

        auto beforeSecondClose=p.width;
        float survivingSlot=p.rows[2].rect.left;
        JsonArray one;one.Append(windows.GetAt(1));
        dock.entries[0].Insert(L"windows",one);
        p.UpdateDockPreviewList(one,payload,work);
        expect(p.rows.size()==2&&p.hwnd==popup&&p.visible&&dock.menuOpen,"Dropping to one window dismissed the clicked preview");
        expect(p.previewThumbnails.items.at(thumbnailSources[1]).shared.id==retained,"Retargeting lost the live thumbnail");
        if(motion){
            expect(p.width==beforeSecondClose&&p.rows[0].rect.left==survivingSlot,"Retargeting jumped to the final card slot");
            auto imageLeft=[&]{auto const &thumb=p.previewThumbnails.items.at(thumbnailSources[1]);return thumb.frame.Parent().Offset().x+thumb.destination.left;};
            auto beforeImage=imageLeft();
            p.TickDockPreviewResize(p.previewResize.started+NativePreviewMotion::ResizeDuration/2);
            auto image=imageLeft();
            expect(p.rows[0].rect.left<survivingSlot&&p.rows[0].rect.left>8&&image<beforeImage&&
                std::abs(image-(p.contentX+p.rows[0].rect.left)*unit)<=1&&p.surface==raster,
                   "The card and its DWM image did not move together");
            p.TickDockPreviewResize(p.previewResize.started+NativePreviewMotion::ResizeDuration);
            expect(!p.previewResize.Active()&&!p.previewResize.frames&&p.surface!=raster&&!KillTimer(popup,NativePopup::DockPreviewResizeTimer),
                   "Settled close retained its large raster or timer");
        }
        RECT current{};GetWindowRect(popup,&current);
        float single=std::ceil((2*Gap+(CardHeight-TitleHeight)*sourceSizes[1].cx/sourceSizes[1].cy)*unit)/unit;
        expect(std::abs(p.width-single)<.01f&&p.rows[0].rect.left==Gap&&
            std::abs(current.left+current.right-oldBounds.left-oldBounds.right)<=1&&current.bottom==oldBounds.bottom,
            "The final portrait preview lost its own width or Dock anchor");

        NativeBar::Proc(dock.hwnd,WM_MOUSELEAVE,0,0);
        NativeBar::Proc(dock.hwnd,WM_TIMER,NativeBar::DockPreviewTimer,0);
        NativePopup::Proc(popup,WM_MOUSELEAVE,0,0);
        expect(p.visible&&dock.menuOpen&&shell.ClickPreviewOpen(&dock)&&!KillTimer(dock.hwnd,NativeBar::DockPreviewTimer),
               "Pointer leave or an old timer dismissed the clicked preview");
        POINT iconPoint{dock.full.left+static_cast<LONG>(32*unit),dock.full.top+static_cast<LONG>(28*unit)};
        POINT inside{(current.left+current.right)/2,(current.top+current.bottom)/2};
        POINT gap{iconPoint.x,(current.bottom+dock.full.top)/2};
        p.outsidePointer.receiver=popup;p.outsidePointer.message=NativePopup::OutsidePointerMessage;
        p.outsidePointer.contains=[&](POINT point){return p.ContainsPoint(point);};
        p.outsidePointer.Pointer(inside);p.outsidePointer.Pointer(iconPoint);
        expect(!p.outsidePointer.queued,"Click inside the preview or its Dock icon queued dismissal");
        if(dpi==96){
            dock.Activate(0);
            expect(!shell.ClickPreviewOpen()&&!dock.menuOpen,"Same-icon click failed after the group shrank to one window");
        }else{
            p.outsidePointer.Pointer(gap);
            expect(p.outsidePointer.queued,"A deliberate click in the old hover corridor cannot dismiss the preview");
            NativePopup::Proc(popup,NativePopup::OutsidePointerMessage,static_cast<WPARAM>(p.outsidePointer.generation),0);
            expect(!shell.ClickPreviewOpen()&&!dock.menuOpen,"Outside click did not release the latched preview");
        }
        if(motion){
            expect(p.dismissing&&p.previewCompletion.batch&&p.previewThumbnails.LiveCount()==1&&
                   p.previewThumbnails.items.at(thumbnailSources[1]).shared.id==retained&&
                   p.popupRoot.TryGetAnimationController(L"Opacity"),
                   "The first exit frame dropped its shared thumbnail");
            auto completion=p.previewCompletion.generation;
            NativePopup::Proc(popup,NativePopup::DockPreviewFinishedMessage,completion-1,0);
            expect(p.dismissing&&p.previewThumbnails.LiveCount()==1,"A stale completion released the current preview");
            NativePopup::Proc(popup,NativePopup::DockPreviewFinishedMessage,completion,0);
        }
        expect(!p.visible&&!p.outsidePointer.receiver&&p.previewThumbnails.items.empty()&&!p.taskPreviewBytes&&!p.surfaceBytes,
               "Closing preview retained its watcher or DWM resources");
        p.DestroyHost();
    }
    {
        NativeStageStrip stage(app);
        stage.screen={-28000,-28000,-27000,-27000};
        stage.lane={-28000,-27940,-27000,-27800};
        for(size_t i=0;i<thumbnailSources.size();++i){
            auto source=thumbnailSources[i];
            auto x=270+static_cast<LONG>(i)*160;
            stage.entries.push_back({NativeStageStrip::Identity::Read(source),L"Owned Stage window",{},L"stage"});
            stage.cards.push_back({source,{x,8,x+140,134}});
        }
        stage.EnsureWindows();
        stage.PresentRail(true);
        expect(stage.shown&&stage.cardVisuals.bytes&&stage.thumbnails.LiveCount()==3&&
               stage.cardVisuals.viewport.Parent()==stage.railRoot&&stage.thumbnails.items.at(thumbnailSources.front()).frame.Parent()==stage.cardVisuals.Parent(thumbnailSources.front()),
               "Stage chrome and live contents were not staged in one tree");
        stage.FinishRailMotion();
        expect(stage.At({340,stage.RailTop()+64})==thumbnailSources[0]&&!stage.At({415,stage.RailTop()+64}),
            "Stage gaps are clickable or its composition position diverged from input");
        auto protectedWindow=thumbnailSources[1];
        expect(SetWindowDisplayAffinity(protectedWindow,WDA_EXCLUDEFROMCAPTURE)!=FALSE,
            "Could not protect the owned thumbnail source");
        stage.PresentRail(false);
        expect(stage.shown&&stage.cardVisuals.bytes&&!stage.thumbnails.Live(protectedWindow)&&stage.thumbnails.LiveCount()==2,
            "A capture-excluded window was attached to the Stage compositor");
        expect(SetWindowDisplayAffinity(protectedWindow,WDA_NONE)!=FALSE,"Could not reset the owned source");
        stage.SlideRail(true);
        expect(stage.RailHiding()&&stage.thumbnails.LiveCount()==2&&stage.railRoot.TryGetAnimationController(L"Opacity"),
            "Stage released live content at the start of retraction");
        // The lost-Composition-callback guard is 750ms in SlideRail. Observe
        // its real WM_TIMER too, rather than failing before that guard can run.
        auto retractionStarted=GetTickCount64();auto through=retractionStarted+1250;int completionMessages=0,fallbackTimers=0;
        while(stage.shown&&GetTickCount64()<through){
            MSG message{};
            while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){
                if(message.hwnd==stage.rail){if(message.message==stage.RailMotionDoneMessage)++completionMessages;
                    if(message.message==WM_TIMER&&message.wParam==stage.RailTimer)++fallbackTimers;}
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if(stage.shown)Sleep(5);
        }
        std::ofstream(std::filesystem::path(output)/L"stage-retraction-observation.json")
            <<"{\"elapsedMs\":"<<(GetTickCount64()-retractionStarted)<<",\"completionMessages\":"<<completionMessages
            <<",\"fallbackTimers\":"<<fallbackTimers<<",\"shown\":"<<(stage.shown?"true":"false")
            <<",\"thumbnailItems\":"<<stage.thumbnails.items.size()<<",\"retainedBytes\":"<<stage.cardVisuals.bytes<<"}";
        expect(!stage.shown&&stage.thumbnails.items.empty()&&!stage.cardVisuals.bytes,"Stage retraction retained preview resources");

        // Simulate the backend being absent or rejected by a future OS.
        auto& shared=app.graphics.previews;
        shared.ready=false;
        stage.PresentRail(true);
        expect(stage.shown&&stage.cardVisuals.bytes&&stage.thumbnails.items.empty()&&
               stage.railRoot.Compositor()==app.graphics.compositor,
               "Stage did not retain its normal rounded chrome without shared thumbnails");
        stage.Disable();
        shared.ready=true;
    }
    {
        NativePopup fallback(app);
        fallback.kind=L"@magic/dock-preview";
        fallback.packet=JsonObject::Parse(LR"({"data":{"windows":[]},"payload":{"desiredPosition":{"x":-28700,"y":-28900},"alignX":"Center","alignY":"End"}})");
        JsonObject source;
        Put(source,L"hwnd",static_cast<double>(reinterpret_cast<UINT_PTR>(thumbnailSources[0])));
        Put(source,L"title",std::wstring(L"Owned fallback title"));
        JsonArray windows;
        windows.Append(source);
        fallback.Data().Insert(L"windows",windows);
        fallback.previewLayout=fallback.DockPreviewLayout(fallback.packet.GetNamedObject(L"payload"),
            {-30300,-30700,-27100,-27200},windows);
        fallback.width=static_cast<float>(fallback.previewLayout.bounds.right-fallback.previewLayout.bounds.left);
        fallback.height=static_cast<float>(fallback.previewLayout.bounds.bottom-fallback.previewLayout.bounds.top);
        auto& shared=app.graphics.previews;
        shared.ready=false;
        init(fallback);
        fallback.BuildRows();
        fallback.Draw();
        expect(fallback.surface&&fallback.previewGraphics==nullptr&&fallback.previewThumbnails.LiveCount()==0,
            "The unavailable backend prevented Dock from displaying its rounded fallback card");
        fallback.FinishHide();
        shared.ready=true;
    }
    for(auto source:thumbnailSources)DestroyWindow(source);
    for(float dpi:{96.f,192.f}){
        NativePopup playback(app);
        playback.kind=L"@magic/dock-preview";
        playback.packet=JsonObject::Parse(LR"({"data":{"windows":[],"dockMedia":{"id":"qq","trackId":"first","title":"Owned track","artist":"Fixture","playing":true,"canPause":true,"canPlay":true,"canPrevious":false,"canNext":true}},"payload":{"desiredPosition":{"x":-28700,"y":-28900},"alignX":"Center","alignY":"End"}})");
        playback.dpi=dpi;
        auto work=RECT{-30300,-30700,-27100,-27200};
        playback.previewLayout=playback.DockPreviewLayout(playback.packet.GetNamedObject(L"payload"),work,JsonArray{});
        playback.width=(playback.previewLayout.bounds.right-playback.previewLayout.bounds.left)*96/dpi;
        playback.height=(playback.previewLayout.bounds.bottom-playback.previewLayout.bounds.top)*96/dpi;
        init(playback,dpi);
        playback.BuildRows();
        playback.Draw();
        auto hit=[&](size_t i){auto bounds=playback.rows[i].rect;return playback.Hit((bounds.left+bounds.right)/2,(bounds.top+bounds.bottom)/2);};
        expect(playback.rows.size()==3&&playback.rows[1].detail==L"pause"&&hit(0)==-1&&hit(1)==1&&hit(2)==2,
            "Music preview controls do not follow the media capabilities");
        expect(playback.width==NativePreviewMotion::MediaWidth&&playback.previewThumbnails.items.empty()&&playback.surfaceBytes>0,
            "Music previews acquired a window thumbnail or incorrect bounds");
        com_ptr<ID2D1DeviceContext> art;
        check_hresult(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,art.put()));
        std::array<uint32_t,16> cover;
        cover.fill(0xff387ab8);
        auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
        check_hresult(art->CreateBitmap({4,4},cover.data(),16,&props,playback.dockMediaCover.put()));
        playback.dockMediaCoverBytes=sizeof(cover);
        playback.Draw();
        expect(!playback.materialVisual&&!playback.glassSheet.root&&playback.surfaceBytes>0,
            "A full-bleed music artwork unnecessarily retained the panel blur");
        auto media=playback.Data().GetNamedObject(L"dockMedia");
        auto previousButton=playback.rows[1].id;
        Put(media,L"trackId",L"second");
        media.Insert(L"playing",JsonValue::CreateBooleanValue(false));
        playback.BuildRows();
        expect(playback.rows[1].id!=previousButton&&playback.rows[1].detail==L"play",
            "Music preview allowed a press from the prior track to apply to the new one");
        playback.FinishHide();
        expect(!playback.surfaceBytes&&!playback.dockMediaCoverBytes&&!playback.dockMediaCover,
            "Music preview retained resources after it was closed");
        playback.DestroyHost();
    }
    for(bool saver:{false,true}){
        app.model.saverActive=saver;NativeShell shell(app);NativeBar bar(app,shell,L"owned",false);bar.width=480;bar.height=32;bar.iconSize=16;bar.padding=8;bar.full={-30000,-30000,-29520,-29968};bar.settings=JsonObject::Parse(LR"({"position":"Top","hideMode":"Never"})");bar.data=JsonObject::Parse(LR"({"toolbar":{"left":[],"center":[],"right":[]},"focused":{}})");bar.Create();bar.Layout();bar.Draw();for(int repeat=0;repeat<10;repeat++){bar.SetToolbarOccluded(true,false);
        if(NativeFeedbackMotion(app.model))expect(bar.occlusionAnimating&&bar.visible,"Toolbar occlusion hard-cut before cleanup");bar.SetToolbarOccluded(false);expect(!bar.toolbarOccluded,"Toolbar restoration failed to interrupt close");bar.FinishToolbarOcclusion();expect(!bar.occlusionAnimating&&!bar.dockDissolve.Active(),"Toolbar restore retained the dissolve mask/layer");}bar.Close();
    }
    {
        app.model.saverActive=false;NativeShell shell(app,false);NativeBar bar(app,shell,L"owned-network",false);
        bar.width=160;bar.height=32;bar.dpi=96;bar.iconSize=16;bar.padding=8;bar.full={-30000,-30000,-29840,-29968};
        bar.settings=JsonObject::Parse(LR"({"position":"Top","hideMode":"Never"})");
        bar.data=JsonObject::Parse(LR"({"toolbar":{"left":[],"center":[],"right":[]},"focused":{}})");bar.Create();
        auto item=JsonObject::Parse(LR"({"id":"owned-network","key":"owned-network","nativeModule":"magic.network","type":"Plugin","networkMedium":"ethernet","networkStateKnown":true,"dockOnline":true,"dockWifi":false,"content":[{"kind":"icon","value":"FaWifi"}]})");
        expect(HonorModuleGlyph(item)==L"network.ethernet"&&NativeLucideAssets::Aliases.at(L"network.ethernet")==L"cable"&&NativeLucideAssets::Svg.contains(L"cable"),"Selected Ethernet did not resolve supplied cable artwork");
        PopupRow row;row.id=row.key=L"owned-network";row.rect={0,0,40,32};bar.entries={item};bar.rows={row};bar.SyncToolbarVisuals();
        expect(bar.toolbarVisuals.contains(row.id)&&bar.toolbarVisuals.at(row.id).bytes>0,"Network raster fixture did not draw real retained visual");
        auto signature=bar.toolbarVisuals.at(row.id).rasterKey;auto redraws=bar.itemRedraws;
        Put(item,L"networkMedium",std::wstring(L"other"));bar.SyncToolbarVisuals();
        expect(HonorModuleGlyph(item)==L"network"&&bar.toolbarVisuals.at(row.id).rasterKey!=signature&&bar.itemRedraws==redraws+1,"Network medium-only change did not refresh glyph raster");
        bar.SyncToolbarVisuals();expect(bar.itemRedraws==redraws+1,"Unchanged network snapshot repeated raster work");
        // Keep the same retained item. A link can lose Internet without changing medium or signal.
        auto transition=[&](std::wstring medium,bool known,bool online,std::wstring glyph,std::wstring asset){
            auto previous=bar.toolbarVisuals.at(row.id).rasterKey;
            auto before=bar.itemRedraws;
            Put(item,L"networkMedium",medium);
            item.Insert(L"networkStateKnown",JsonValue::CreateBooleanValue(known));
            item.Insert(L"dockOnline",JsonValue::CreateBooleanValue(online));
            item.Insert(L"dockWifi",JsonValue::CreateBooleanValue(medium==L"wifi"));
            bar.SyncToolbarVisuals();
            expect(HonorModuleGlyph(item)==glyph&&NativeLucide::Key(glyph)==asset&&NativeLucideAssets::Svg.contains(asset),
                "Network state resolved the wrong glyph or missing artwork");
            auto const &visual=bar.toolbarVisuals.at(row.id);
            expect(visual.bytes>0&&visual.rasterKey!=previous&&bar.itemRedraws==before+1&&bar.toolbarSvg.documents.contains(L"lucide:"+asset),
                "Network transition did not rasterize the expected SVG exactly once");
            bar.SyncToolbarVisuals();
            expect(bar.itemRedraws==before+1,"Steady network state repeated raster work");
        };
        transition(L"ethernet",true,true,L"network.ethernet",L"cable");
        transition(L"ethernet",true,false,L"unplug",L"unplug");
        transition(L"ethernet",false,false,L"circle-help",L"circle-help");
        transition(L"ethernet",true,false,L"unplug",L"unplug");
        transition(L"ethernet",true,true,L"network.ethernet",L"cable");
        transition(L"wifi",true,true,L"Honor:WiFi4",L"wifi");
        transition(L"wifi",true,false,L"Honor:WiFiOff",L"wifi-off");
        transition(L"none",true,false,L"unplug",L"unplug");
        transition(L"wifi",true,true,L"Honor:WiFi4",L"wifi");
        transition(L"ethernet",false,true,L"circle-help",L"circle-help"); // Stale online flag must not win.
        bar.Close();
    }
    auto noticeLayout=NativeR3NotificationChecks::Run(app,output+L"/r3-icons",[&]{app.pipe.outgoing.clear();});expect(noticeLayout.failures==0,"Application notification icon layout failed");checks+=noticeLayout.checks;
    std::ofstream report{std::filesystem::path(output+L"/checks.json")};report<<"{\"allPass\":true,\"checks\":"<<checks<<",\"formalDesktopLoaded\":false,\"deviceActionsExecuted\":false,\"realHotplugPerformed\":false}";return 0;
}
