#pragma once
// Owned offscreen windows and synthetic packets only. No game, audio,
// notification store, Explorer tray or actual monitor settings are changed.
inline int CheckPreview18Features(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};app.model.cardData=JsonObject{};int count=0;
    auto expect=[&](bool value,char const *reason){if(!value){std::ofstream failure{std::filesystem::path(output+L"/failure.txt")};failure<<count<<" "<<reason;throw std::runtime_error(reason);}++count;};
    try{
    for(RECT monitor:{RECT{0,0,1920,1080},RECT{-1920,-200,0,880},RECT{0,0,3840,2160}}){
        expect(NativeTrueFullscreen(monitor,monitor,false),"Borderless fullscreen not detected");
        expect(!NativeTrueFullscreen(monitor,monitor,true),"Ordinary framed maximization blocked Dock");
        auto client=monitor;client.top+=30;expect(!NativeTrueFullscreen(client,monitor,false),"Work-area/client inset incorrectly treated as fullscreen");
        client=monitor;client.right-=100;expect(!NativeTrueFullscreen(client,monitor,false),"Partial screen window treated as fullscreen");
        client=monitor;client.left-=2;client.right+=2;expect(NativeTrueFullscreen(client,monitor,false),"Fullscreen border tolerance lost");
    }
    expect(!NativeTrueFullscreen({0,0,1920,1080},{1920,0,3840,1080},false),"Other-monitor Dock incorrectly blocked");
    expect(NativeTrueFullscreen({0,0,3840,1080},{1920,0,3840,1080},false),"Spanning fullscreen failed to block its covered display");
    for(bool quiet:{false,true}){JsonObject state;state.Insert(L"magicNotificationQuiet",JsonValue::CreateBooleanValue(quiet));
        expect(NativeNotificationMuted(state,L"@magic/notifications",-1)==quiet,"Community quiet state does not gate notification popups");
        expect(!NativeNotificationMuted(state,L"",.5)&&!NativeNotificationMuted(state,L"@magic/media-popup",-1),"Quiet mode suppressed volume/brightness/media feedback");
    }
    expect(std::size(NativeBarSettingsEntries)==2,"Settings menu has missing or blank rows");
    expect(std::wstring(NativeBarSettingsEntries[0].verb)==L"windows-settings"&&std::wstring(NativeBarSettingsEntries[1].verb)==L"settings","Windows and community settings share a route");
    for(auto const &entry:NativeBarSettingsEntries){
        expect(wcslen(entry.label)>0&&wcslen(entry.verb)>0,"Blank settings menu item");
        expect(std::any_of(std::begin(ToolbarSvgAssets),std::end(ToolbarSvgAssets),[&](auto const &asset){return !wcscmp(asset.name,entry.icon);}),"Settings row has an unavailable icon");
    }
    for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f})for(float width:{280.f,320.f,360.f,420.f})for(bool quiet:{false,true}){
        NativePopup panel(app);panel.kind=L"@magic/notifications";panel.width=width;panel.height=360;panel.dark=dark;panel.dpi=dpi;
        panel.packet=JsonObject::Parse(LR"({"data":{"rows":[{"id":"focus","label":"免打扰-magic视界","enabled":true},{"id":"clear","label":"清除全部","enabled":true},{"id":"notification:one","label":"示例应用","detail":"通知标题\n正文保留在通知中心。"},{"id":"dismiss:one","label":"关闭"},{"id":"notification-settings","label":"通知设置","enabled":true}]}})");
        auto offered=panel.packet.GetNamedObject(L"data").GetNamedArray(L"rows").GetAt(0).GetObject();Put(offered,L"label",std::wstring(quiet?L"免打扰-开":L"免打扰-magic视界"));offered.Insert(L"active",JsonValue::CreateBooleanValue(quiet));
        panel.BuildRows();auto focus=panel.rows[0].rect,clear=panel.rows[1].rect,notice=panel.rows[2].rect;
        expect(focus.right+7<clear.left&&focus.top==clear.top,"Quiet and clear buttons overlap or no longer sit side by side");
        expect(focus.left>=24&&clear.right<=width-10&&focus.bottom<=notice.top,"Header escaped the panel or overlaps notices");
        com_ptr<IDWriteTextLayout> titleText;check_hresult(app.graphics.text->CreateTextLayout(L"通知中心",4,app.graphics.Format(NativePanelType::Title,false,600),1000,100,titleText.put()));DWRITE_TEXT_METRICS titleMetrics{};check_hresult(titleText->GetMetrics(&titleMetrics));
        expect(focus.top>=52||focus.left>=24+titleMetrics.widthIncludingTrailingWhitespace+8,"Title has insufficient room beside header actions");
        expect(panel.functionalPinned.contains(L"focus")&&panel.functionalPinned.contains(L"clear"),"Header buttons scroll with notification body");
        com_ptr<IDWriteTextLayout> text;auto format=app.graphics.Format(10.5f,false,500);auto label=Str(offered,L"label");check_hresult(app.graphics.text->CreateTextLayout(label.c_str(),static_cast<UINT32>(label.size()),format,focus.right-focus.left-12,28,text.put()));DWRITE_TEXT_METRICS metrics{};check_hresult(text->GetMetrics(&metrics));
        expect(metrics.widthIncludingTrailingWhitespace<=focus.right-focus.left-12&&metrics.lineCount==1,"Quiet label wraps or clips");
        if(dpi==192&&(width==280||width==360))AppearancePng(app.graphics,output+L"/notifications-"+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(width))+(quiet?L"-quiet.png":L"-normal.png"),width,360,dpi,[&](ID2D1DeviceContext *c){panel.PaintCenterPanel(c);});
    }
    for(auto work:{RECT{0,0,1920,1080},RECT{-1920,-200,0,880}})for(float scale:{1.f,1.5f,2.f,3.f})for(bool end:{false,true}){
        int w=static_cast<int>(300*scale),h=std::min(static_cast<int>(340*scale),static_cast<int>(work.bottom-work.top)-20);POINT point{end?work.right-5:work.left+5,end?work.bottom-5:work.top+5};
        auto placed=NativeContextMotion::Place(point,work,w,h,scale,false,false,point.y);
        expect(placed.x>=work.left&&placed.y>=work.top&&placed.x+w<=work.right&&placed.y+h<=work.bottom,"Expanded settings menu escaped monitor work area");
    }
    WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=DefWindowProcW;cls.lpszClassName=L"MagicCompositionPopupWindow";bool registered=RegisterClassW(&cls)!=0;expect(registered,"Owned overlay fixture class is unexpectedly in use");
    HWND folder=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Owned folder layer",WS_POPUP,-30000,-30000,100,100,nullptr,nullptr,cls.hInstance,nullptr);
    HWND dock=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Owned Dock layer",WS_POPUP,-30000,-30000,100,100,nullptr,nullptr,cls.hInstance,nullptr);
    HWND menu=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,cls.lpszClassName,L"Owned settings menu layer",WS_POPUP,-30000,-30000,100,100,nullptr,nullptr,cls.hInstance,nullptr);
    expect(folder&&dock&&menu,"Owned layer windows could not be created");
    NativeLayerPosition(folder,-30000,-30000,100,100,SWP_NOACTIVATE|SWP_SHOWWINDOW);NativeLayerPosition(menu,-30000,-30000,100,100,SWP_NOACTIVATE|SWP_SHOWWINDOW);NativeLayerPosition(dock,-30000,-30000,100,100,SWP_NOACTIVATE|SWP_SHOWWINDOW);
    int menuIndex=-1,dockIndex=-1,folderIndex=-1,index=0;for(HWND window=GetTopWindow(nullptr);window;window=GetWindow(window,GW_HWNDNEXT),++index){if(window==menu)menuIndex=index;if(window==dock)dockIndex=index;if(window==folder)folderIndex=index;}
    expect(menuIndex>=0&&menuIndex<dockIndex&&menuIndex<folderIndex,"Settings menu is covered by Dock/folder layers");
    DestroyWindow(menu);DestroyWindow(dock);DestroyWindow(folder);UnregisterClassW(cls.lpszClassName,cls.hInstance);
    // Original EncoDeck controls use fixed semantic slots and actual source indices.
    auto enco=JsonObject::Parse(LR"({"available":true,"deviceConnected":true,"controlReady":true,"canSetNoise":true,"noiseMode":"NoiseCancellation","modes":[{"mode":"Off","enabled":true},{"mode":"NoiseCancellation","enabled":true},{"mode":"Transparency","enabled":false}],"levels":[{"index":3,"enabled":true},{"index":8,"enabled":false}]})");
    expect(EncoAction(enco,50,134)==std::pair<std::wstring,int>{L"encodeck-mode",1},"Mode slot lost original control index");
    expect(EncoAction(enco,320,134)==std::pair<std::wstring,int>{L"encodeck-mode",0},"Off slot moved into source-order position");
    expect(EncoAction(enco,145,134).first.empty()&&EncoAction(enco,230,134).first.empty(),"Missing/disabled original mode became clickable");
    expect(EncoAction(enco,50,166)==std::pair<std::wstring,int>{L"encodeck-level",3},"Original non-contiguous level identity lost");
    expect(EncoAction(enco,250,166).first.empty(),"Disabled strength became clickable");
    enco.Insert(L"controlReady",JsonValue::CreateBooleanValue(false));expect(EncoAction(enco,50,134).first.empty(),"Disconnected card can change device mode");
    expect(EncoAction(enco,350,22).first==L"encodeck-open","Header open action overlaps ANC controls");
    enco=JsonObject::Parse(LR"({"available":true,"controlReady":true,"canSetNoise":true,"deviceConnected":true,"noiseMode":"NoiseCancellation","left":{"level":92,"stale":false},"right":{"level":97,"stale":false},"case":{"level":35,"stale":true},"modes":[{"mode":"NoiseCancellation","label":"降噪","enabled":true},{"mode":"Adaptive","label":"自适应","enabled":true},{"mode":"Transparency","label":"通透","enabled":true},{"mode":"Off","label":"关闭","enabled":true}],"levels":[{"index":0,"label":"舒适","enabled":true},{"index":1,"label":"均衡","enabled":true},{"index":2,"label":"深度","selected":true,"enabled":true}]})");
    Window card(app,L"fixture");Tile tile;tile.card=JsonObject::Parse(LR"({"type":"system.encodeck","columns":4,"rows":2})");
    for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f})for(bool ready:{false,true}){
        enco.Insert(L"controlReady",JsonValue::CreateBooleanValue(ready));enco.Insert(L"deviceConnected",JsonValue::CreateBooleanValue(ready));enco.Insert(L"deviceName",JsonValue::CreateStringValue(L"HUAWEI FreeBuds Pro 2"));app.model.encodeckData=enco;
        auto previous=Preview70Theme::systemDark;Preview70Theme::systemDark=dark;AppearancePng(app.graphics,output+L"/encodeck-"+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi))+(ready?L"-connected.png":L"-offline.png"),376,184,dpi,[&](ID2D1DeviceContext *c){card.PaintCard(c,tile,{0,0,376,184});});Preview70Theme::systemDark=previous;expect(true,"EncoDeck view draw");
    }
    NativeShell mediaShell(app);NativeBar mediaBar(app,mediaShell,L"fixture",true);mediaBar.dpi=192;mediaBar.dark=false;mediaBar.width=180;mediaBar.height=48;mediaBar.iconSize=40;mediaBar.settings=JsonObject{};mediaBar.data=JsonObject{};
    auto media=JsonObject::Parse(LR"({"type":"Media","hasPlayer":true,"playing":true,"label":"A long owned media title for scrolling and release regression","key":"owned-media"})");mediaBar.entries={media};PopupRow mediaRow;mediaRow.id=L"owned-media";mediaRow.label=Str(media,L"label");mediaRow.rect={0,0,160,40};mediaBar.rows={mediaRow};
    mediaBar.toolbarLayer=app.graphics.compositor.CreateContainerVisual();
    for(int cycle=0;cycle<120;cycle++){
        NativeToolbarVisual visual;visual.group=app.graphics.compositor.CreateContainerVisual();visual.hoverLayer=app.graphics.compositor.CreateContainerVisual();visual.group.Children().InsertAtTop(visual.hoverLayer);mediaBar.toolbarVisuals[L"owned-media"]=visual;
        auto &v=mediaBar.toolbarVisuals[L"owned-media"];mediaBar.SyncMediaTitle(v,0,8);expect(v.mediaSurface&&v.mediaBytes>0&&v.mediaBytes<=270336,"Media title exceeded raster budget or failed to allocate");
        auto same=v.mediaSurface;mediaBar.SyncMediaTitle(v,0,8);expect(v.mediaSurface==same,"Unchanged title needlessly rerasterized");
        mediaBar.entries[0].Insert(L"hasPlayer",JsonValue::CreateBooleanValue(false));mediaBar.SyncMediaTitle(v,0,8);expect(!v.mediaSurface&&!v.mediaClip&&v.mediaBytes==0,"Removed media session retained title textures");mediaBar.entries[0].Insert(L"hasPlayer",JsonValue::CreateBooleanValue(true));mediaBar.toolbarVisuals.clear();
    }
    auto mediaKeys=JsonArray{};mediaShell.stopping=true;mediaBar.Release();expect(mediaBar.toolbarVisuals.empty(),"Bar release retained media visuals");
    // Tray and Apps use composition-only hosts; Apps owns a separate input host.
    // Switching between those two must preserve the host, while native EDIT
    // users need the compatible redirected surface.
    {NativePopup popup(app);popup.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Owned popup host reuse",WS_POPUP,-30000,-30000,400,300,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);expect(popup.hwnd&&!IsWindowVisible(popup.hwnd),"Host fixture became visible");
        RECT before{};GetWindowRect(popup.hwnd,&before);
        for(int cycle=0;cycle<12;cycle++)for(auto kind:{L"@magic/system-tray",L"@magic/apps-menu",L"@magic/network-popup",L"@magic/notifications"}){
            popup.kind=kind;bool compositionOnly=popup.kind==L"@magic/system-tray"||popup.kind==L"@magic/apps-menu",replace=bool(GetWindowLongPtrW(popup.hwnd,GWL_EXSTYLE)&WS_EX_NOREDIRECTIONBITMAP)!=compositionOnly;
            popup.ResetIncompatibleHost();expect((popup.hwnd==nullptr)==replace,"Host recreated outside a composition/input transition");
            if(!popup.hwnd)popup.hwnd=CreateWindowExW(popup.HostStyle()|WS_EX_NOACTIVATE,L"STATIC",L"Owned popup host reuse",WS_POPUP,before.left,before.top,before.right-before.left,before.bottom-before.top,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            auto style=GetWindowLongPtrW(popup.hwnd,GWL_EXSTYLE);
            expect(bool(style&WS_EX_NOREDIRECTIONBITMAP)==compositionOnly,"Shared host lost composition-only redirection policy");
            RECT after{};GetWindowRect(popup.hwnd,&after);expect(EqualRect(&before,&after)&&!IsWindowVisible(popup.hwnd),"Redirection switch moved or showed the popup");
            expect(bool(style&WS_EX_NOACTIVATE),"Redirection switch changed unrelated host flags");
            if(!compositionOnly){HWND edit=CreateWindowExW(0,L"EDIT",L"owned",WS_CHILD,1,1,40,20,popup.hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);expect(edit!=nullptr,"Native EDIT compatibility lost");DestroyWindow(edit);}
        }
        DestroyWindow(popup.hwnd);popup.hwnd=nullptr;}
    std::ofstream report{std::filesystem::path(output+L"/checks.json")};report<<"{\"allPass\":true,\"checks\":"<<count<<",\"realSettingsChanged\":false,\"formalDesktopLoaded\":false}";return 0;
    }catch(winrt::hresult_error const &error){std::ofstream failure{std::filesystem::path(output+L"/failure.txt")};failure<<count<<" HRESULT "<<std::hex<<static_cast<unsigned>(error.code())<<" "<<winrt::to_string(error.message());throw;}
}
