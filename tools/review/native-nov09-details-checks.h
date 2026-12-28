#pragma once
inline int CheckNov09Details(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};
    static std::wstring faultPath;faultPath=output+L"/fault.txt";
    SetUnhandledExceptionFilter(+[](EXCEPTION_POINTERS *error)->LONG {
        std::ofstream file{std::filesystem::path(faultPath)};auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        file<<std::hex<<error->ExceptionRecord->ExceptionCode<<" at "<<(reinterpret_cast<uintptr_t>(error->ExceptionRecord->ExceptionAddress)-base)<<"\n";
        void *frames[48]{};auto count=CaptureStackBackTrace(0,48,frames,nullptr);for(USHORT i=0;i<count;i++)file<<(reinterpret_cast<uintptr_t>(frames[i])-base)<<"\n";
        return EXCEPTION_EXECUTE_HANDLER;
    });
    auto phase=[&](char const *name){std::ofstream file{std::filesystem::path(output+L"/phase.txt")};file<<name;};
    int checks=0;auto check=[&](bool pass,char const *name){if(!pass){std::ofstream file(std::filesystem::path(output)/L"failure.txt");file<<name;throw std::runtime_error(name);}++checks;};
    check(NativeLucide::Key(L"volume-x")==L"volume-x","muted flyout glyph must not resolve to the unmuted speaker");
    check(NativeLucide::Key(NativePanelIcons::Key(L"SpeakerMute"))==L"volume-x","sound panel must retain the muted glyph through both lookups");
    for(auto anchor:{L"top-left",L"top-center",L"top-right",L"bottom-left",L"bottom-center",L"bottom-right"})for(UINT dpi:{96u,144u,192u})for(bool secondary:{false,true}){
        NativeHintPlacement::Monitor screen;screen.id=L"owned";screen.dpi=dpi;screen.work=secondary?RECT{-1440,-500,0,2060}:RECT{0,40,2560,1400};
        JsonObject settings,saved,value;Put(value,L"anchor",std::wstring(anchor));saved.Insert(L"owned",value);settings.Insert(L"monitors",saved);
        auto packet=NativeHintPlacement::Position(settings,screen);int width=380*dpi/96,height=180*dpi/96;
        auto pose=NativeHintPlacement::Motion(packet,380,180);bool bottom=std::wstring(anchor).starts_with(L"bottom-");
        check(bottom?pose.y==180&&pose.enterY>0&&pose.exitY>0:pose.y==0&&pose.enterY<0&&pose.exitY<0,"hint motion enters from wrong edge");
        check(pose.x==(std::wstring(anchor).ends_with(L"-left")?0:std::wstring(anchor).ends_with(L"-right")?380:190),"hint motion ignores horizontal anchor");
        auto pos=NativeHintPlacement::Origin(packet,screen.work,width,height);
        check(pos.x>=screen.work.left&&pos.x+width<=screen.work.right&&pos.y>=screen.work.top&&pos.y+height<=screen.work.bottom,"anchor outside monitor");
        auto expanded=NativeHintPlacement::Origin(packet,screen.work,width,height+200);
        check(std::wstring(anchor).starts_with(L"bottom-")?expanded.y+height+200==pos.y+height:expanded.y==pos.y,"expand moved anchored edge");
        Put(packet,L"hintOffsetX",90000.);Put(packet,L"hintOffsetY",-90000.);pos=NativeHintPlacement::Origin(packet,screen.work,width,height);
        check(pos.x+width<=screen.work.right&&pos.y>=screen.work.top,"fine adjustment escaped work area");
    }
    std::vector<NativeHintPlacement::Monitor> screens(2);screens[0].id=L"main";screens[0].primary=true;screens[0].handle=reinterpret_cast<HMONITOR>(1);screens[1].id=L"side";screens[1].handle=reinterpret_cast<HMONITOR>(2);
    JsonObject settings;check(NativeHintPlacement::Select(screens,settings,screens[1].handle)==1,"auto did not follow foreground");settings.Insert(L"autoSwitch",JsonValue::CreateBooleanValue(false));Put(settings,L"fixedMonitor",std::wstring(L"SIDE"));check(NativeHintPlacement::Select(screens,settings,screens[0].handle)==1,"fixed monitor lost identity");auto offline=screens;offline.pop_back();check(NativeHintPlacement::Select(offline,settings,nullptr)==0,"unplugged secondary did not fall back");check(NativeHintPlacement::Select(screens,settings,nullptr)==1,"reconnected secondary not restored");
    check(NativeHintPlacement::Reuse(false,true,true,screens[0].handle,screens[0].handle),"same-screen level update not coalesced");
    check(!NativeHintPlacement::Reuse(false,true,true,screens[0].handle,screens[1].handle),"level hint stayed on previous interactive screen");
    check(!NativeHintPlacement::Reuse(false,false,false,screens[0].handle,screens[0].handle),"new saved position ignored");
    check(NativeHintPlacement::Reuse(true,true,false,screens[0].handle,screens[1].handle),"active slider gesture moved away");
    check(NativeHintPlacement::Reuse(false,false,true,screens[0].handle,screens[1].handle),"fixed screen followed foreground unexpectedly");
    auto source=JsonObject::Parse(LR"({"left":[{"id":"p1","type":"AppOrFile","pinned":true},{"id":"u1","type":"AppOrFile","windows":[{"monitor":"main"}]},{"id":"manual","type":"Separator"}],"center":[{"id":"media","type":"Media"},{"id":"u2","type":"AppOrFile","windows":[{"monitor":"main"}]},{"id":"p2","type":"AppOrFile","pinned":true}],"right":[{"id":"tray","type":"Plugin"}]})");
    for(auto name:{L"left",L"center",L"right"})for(auto const &v:source.GetNamedArray(name)){auto item=v.GetObject();Put(item,L"key",Str(item,L"id"));}
    auto original=source.Stringify();JsonObject dockSettings;
    for(bool line:{false,true}){
        auto groups=NativeDockGroups::Project(source,dockSettings,L"main",true,line);std::vector<std::wstring> order;int marker=0;bool sawRunning=false;
        for(auto name:{L"left",L"center",L"right"})for(auto const &v:groups.GetNamedArray(name)){auto item=v.GetObject();order.push_back(Str(item,L"id"));if(Str(item,L"type")==L"AppOrFile"){if(Bool(item,L"pinned"))check(!sawRunning,"pinned follows running");else sawRunning=true;}if(Bool(item,L"automaticRunningSeparator")){marker++;check(Bool(item,L"separatorVisible")==line,"separator visibility ignored");}}
        check(order==std::vector<std::wstring>{L"p1",L"manual",L"media",L"p2",NativeDockGroups::Separator,L"u1",L"u2",L"tray"},"module/user separator order changed");check(marker==1,"automatic separator duplicated");check(source.Stringify()==original,"projection mutated saved source");check(NativeDockGroups::Project(groups,dockSettings,L"main",true,line).Stringify()==groups.Stringify(),"grouping is not idempotent");
    }
    auto tail=JsonObject::Parse(LR"({"left":[{"id":"p1","type":"AppOrFile","pinned":true}],"center":[{"id":"music","type":"AppOrFile","pinned":true,"windows":[{}]},{"id":"running","type":"AppOrFile","windows":[{}]}],"right":[{"id":"bin","type":"Plugin","nativeModule":"magic.recycle"},{"id":"tray","type":"Plugin","nativeModule":"magic.tray"},{"id":"pin","type":"Plugin","nativeModule":"magic.dock-pin"}]})");
    for(bool pinned:{false,true}){
        tail.GetNamedArray(L"center").GetAt(0).GetObject().Insert(L"pinned",JsonValue::CreateBooleanValue(pinned));
        auto group=NativeDockGroups::Project(tail,dockSettings,L"main",true,true).GetNamedArray(L"right");
        auto end=group.Size();
        check(end==(pinned?5u:6u)&&Str(group.GetAt(end-4).GetObject(),L"id")==L"running"&&
            Str(group.GetAt(end-3).GetObject(),L"id")==L"bin"&&Str(group.GetAt(end-2).GetObject(),L"id")==L"tray"&&
            Str(group.GetAt(end-1).GetObject(),L"id")==L"pin","Pinning moved the trailing Dock controls across running windows");
    }
    auto mixed=JsonObject::Parse(LR"({"left":[],"center":[{"id":"bin","type":"Plugin","nativeModule":"magic.recycle"},{"id":"tray","type":"Plugin","nativeModule":"magic.tray"},{"id":"music","type":"AppOrFile","windows":[{}]},{"id":"running","type":"AppOrFile","windows":[{}]}],"right":[{"id":"pin","type":"Plugin","nativeModule":"magic.dock-pin"}]})");
    for(bool pinned:{false,true}){
        mixed.GetNamedArray(L"center").GetAt(2).GetObject().Insert(L"pinned",JsonValue::CreateBooleanValue(pinned));
        auto groups=NativeDockGroups::Project(mixed,dockSettings,L"main",true,true);
        auto group=groups.GetNamedArray(L"center");auto end=group.Size();
        check(end==(pinned?5u:4u)&&Str(group.GetAt(0).GetObject(),L"id")==L"music"&&
            Str(group.GetAt(end-3).GetObject(),L"id")==L"running"&&Str(group.GetAt(end-2).GetObject(),L"id")==L"bin"&&
            Str(group.GetAt(end-1).GetObject(),L"id")==L"tray"&&
            Str(groups.GetNamedArray(L"right").GetAt(0).GetObject(),L"id")==L"pin",
            "Migrated Dock order moves built-in controls across the app group when pinning");
    }
    Put(dockSettings,L"temporalItemsVisibility",std::wstring(L"OnMonitor"));auto secondary=NativeDockGroups::Project(source,dockSettings,L"side",false,true);
    for(auto name:{L"left",L"center",L"right"})for(auto const &v:secondary.GetNamedArray(name))check(!Bool(v.GetObject(),L"automaticRunningSeparator"),"empty running group has marker");
    phase("dock reorder");checks+=CheckDockReorder(app);phase("separator retained paint");
    // Exercise retained icon paint, not just the grouping model: hiding the
    // automatic separator must invalidate its raster while keeping manual ones.
    {
        NativeShell shell(app,false);NativeBar dock(app,shell,L"group-owned",true);dock.primary=true;dock.monitor=L"main";dock.width=600;dock.height=56;dock.dpi=96;dock.iconSize=40;dock.padding=dock.gap=8;
        dock.full={-30000,-30000,-29400,-29944};dock.settings=dockSettings;Put(dock.settings,L"position",std::wstring(L"Bottom"));
        dock.data=JsonObject::Parse(LR"({"focused":{},"dark":false})");dock.data.Insert(L"dock",source);dock.Create();dock.Layout();dock.Draw();
        auto paints=dock.itemRedraws;check(dock.toolbarVisuals.contains(NativeDockGroups::Separator),"automatic separator was not rendered");
        app.model.preferences.Insert(L"dockRunningSeparator",JsonValue::CreateBooleanValue(false));dock.Layout();dock.Draw();
        check(dock.itemRedraws==paints+1,"separator preference did not invalidate only its own raster");
        auto row=std::find_if(dock.rows.begin(),dock.rows.end(),[](auto const &r){return r.id==NativeDockGroups::Separator;});
        check(row!=dock.rows.end()&&!row->enabled,"automatic separator became actionable");
        check(dock.toolbarVisuals.contains(L"manual"),"manual separator lost during automatic toggle");
        dock.Close();app.model.preferences=JsonObject{};
    }
    phase("flyout");std::wstring text=L"这是可直接点击的通知正文。";for(int i=0;i<8;i++)text+=L"长消息保留展开入口，点击正文直接打开来源。";
    for(bool dark:{false,true})for(bool expanded:{false,true}){
        NativePopup popup(app);popup.kind=L"@magic/flyouts";popup.width=380;popup.dpi=192;popup.dark=dark;popup.flyoutExpanded=expanded;
        JsonObject data,packet;Put(data,L"title",std::wstring(L"通知来源"));Put(data,L"text",text);Put(data,L"value",-1.);data.Insert(L"openSource",JsonValue::CreateBooleanValue(true));data.Insert(L"canOpen",JsonValue::CreateBooleanValue(true));packet.Insert(L"data",data);popup.packet=packet;popup.BuildFlyout();
        int direct=0,close=0,fold=0;for(auto const &r:popup.rows){if(r.control==L"notification-body")direct++;if(r.id==L"flyout-close")close++;if(r.id==L"flyout-fold")fold++;check(r.id!=L"flyout-open","notification retains unnecessary open-panel step");}
        check(direct==2&&close==1&&fold==1,"notification hit regions missing");
        int hit=popup.Hit(35,32);check(hit>=0&&popup.rows[hit].id==L"flyout-source-title","title not directly clickable");hit=popup.Hit(popup.width-35,30);check(hit>=0&&popup.rows[hit].id==L"flyout-close","close overlaps source action");
        AppearancePng(app.graphics,output+L"/notification-"+(dark?L"dark":L"light")+(expanded?L"-expanded.png":L"-collapsed.png"),popup.width,popup.height,popup.dpi,[&](auto c){popup.PaintFlyout(c);});
    }
    for(bool dark:{false,true})AppearancePng(app.graphics,output+L"/pc-manager-"+(dark?L"dark.png":L"light.png"),96,64,192,[&](auto c){NativePaint paint(c,app.graphics,dark);NativeToolbarSvg svg;check(svg.Draw(c,L"MagicPcManager",{24,8,72,56},paint.theme.Ink()),"PC Manager SVG missing");});
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"checks",checks);report.Insert(L"realApplicationActions",JsonValue::CreateBooleanValue(false));report.Insert(L"visibleWindowsCreated",JsonValue::CreateBooleanValue(false));std::ofstream file(std::filesystem::path(output)/L"checks.json");file<<to_string(report.Stringify());return 0;
}
