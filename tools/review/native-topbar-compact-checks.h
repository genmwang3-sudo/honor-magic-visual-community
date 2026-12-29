#pragma once
// Owned data and hidden HWNDs exercise the product layouts, authenticated row
// identities and retained resize graph. No live device commands are dispatched.
inline JsonObject CompactBluetoothPacket(int count=7){
    JsonObject packet,data;JsonArray rows;
    auto add=[&](std::wstring id,std::wstring label,std::wstring detail=L"",std::wstring control=L"button"){
        JsonObject r;Put(r,L"id",id);Put(r,L"label",label);Put(r,L"detail",detail);Put(r,L"control",control);rows.Append(r);return r;
    };
    auto radio=add(L"bluetooth",L"蓝牙",L"",L"toggle");Put(radio,L"value",1.);
    for(int i=0;i<count;++i){auto id=std::to_wstring(i);auto row=add(L"device:"+id,i==0?L"Furina Endless Solo of Solitude":i==1?L"Honor Mouse CRL-M":i==2?L"HUAWEI FreeBuds Pro 2":L"HUAWEI MatePad Paper",i<2?L"已连接":L"已配对");
        Put(row,L"deviceIcon",i==1?L"BsMouse":i>2?L"FaComputer":L"IoHeadset");if(i==1)Put(row,L"batteryPercent",100.);
        add(L"forget:"+id,L"删除设备");add((i<2?L"disconnect:":L"connect:")+id,i<2?L"断开连接":L"连接");
    }
    add(L"bt-discover",L"刷新设备");add(L"bt-find",L"查找新设备");add(L"bt-settings",L"蓝牙设置");data.Insert(L"rows",rows);Put(data,L"title",L"蓝牙");packet.Insert(L"data",data);Put(packet,L"token",L"owned-compact");return packet;
}
inline JsonObject CompactSoundPacket(){
    auto packet=JsonObject::Parse(LR"JSON({"data":{"title":"声音","rows":[{"id":"volume:one","label":"音量","control":"range","value":0.55},{"id":"mute:one","label":"静音","control":"toggle"},{"id":"default:one","label":"扬声器 (Realtek(R) Audio)","active":true},{"id":"default:two","label":"扬声器 (Steam Streaming Speakers)"},{"id":"default:three","label":"TYPE-C (HD Audio Driver for Display Audio)"},{"id":"volume:microphone","label":"麦克风音量","control":"range","value":0.25},{"id":"mute:microphone","label":"麦克风静音","control":"toggle"},{"id":"session:owned","label":"自有应用","control":"range","value":0.75},{"id":"mute:session:owned","label":"静音","control":"toggle"},{"id":"audio-settings","label":"声音设置"}]},"token":"owned-compact"})JSON");return packet;
}
inline JsonObject CompactWifiPacket(){return JsonObject::Parse(LR"JSON({"data":{"rows":[{"id":"radio:one","label":"Wi-Fi","control":"toggle","value":1},{"id":"adapter:one","label":"Adapter name must be hidden"},{"id":"scan:one","label":"刷新网络"},{"id":"wifi-group:aa","label":"Test Wi-Fi","networkGroup":"wifi-group:aa","connected":true},{"id":"network:one","label":"断开连接","networkGroup":"wifi-group:aa"},{"id":"forget-network:one","label":"忘记此网络","networkGroup":"wifi-group:aa"},{"id":"network-settings","label":"网络设置"}]},"token":"owned-compact"})JSON");}
inline int CheckTopbarCompact(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;
    int checks=0,adaptiveDisclosures=0,notificationResizes=0;size_t peak=0;
    auto expect=[&](bool ok,char const *why){if(!ok){std::ofstream fail{std::filesystem::path(output+L"/failure.txt")};fail<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    auto index=[&](NativePopup const &p,std::wstring const &id){for(int i=0;i<static_cast<int>(p.rows.size());++i)if(p.rows[i].id==id)return i;throw std::runtime_error("Missing offered row");};
    auto row=[&](NativePopup const &p,std::wstring const &id)->PopupRow const &{return p.rows[index(p,id)];};
    for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f})for(float w:{280.f,360.f}){
        NativePopup bt(app);bt.kind=L"@magic/bluetooth-popup";bt.generic=true;bt.width=w;bt.height=600;bt.dpi=dpi;bt.dark=dark;bt.packet=CompactBluetoothPacket();bt.BuildRows();
        expect(bt.functionalSections.empty()&&row(bt,L"bt-settings").rect.bottom==582&&row(bt,L"device:0").rect.top==94,"Bluetooth is not one compact list with pinned preferences below it");
        expect(row(bt,L"device:1").rect.top-row(bt,L"device:0").rect.top==40&&row(bt,L"device:0").rect.bottom-row(bt,L"device:0").rect.top==38.5f,"Bluetooth retained oversized two-line cards");
        expect(row(bt,L"forget:0").offscreen&&!row(bt,L"forget:0").enabled&&row(bt,L"disconnect:0").offscreen,"Bluetooth actions leaked before disclosure");
        auto count=bt.rows.size();auto sequence=app.nextId;auto collapsed=bt.functionalExtent;bt.Activate(index(bt,L"device:0"));
        expect(bt.rows.size()==count&&app.nextId==sequence&&bt.bluetoothExpanded==L"device:0"&&bt.functionalExtent==collapsed+36,"Device disclosure lost rows, issued a command or failed to change height");
        expect(!row(bt,L"forget:0").offscreen&&row(bt,L"forget:0").rect.top==row(bt,L"disconnect:0").rect.top&&row(bt,L"forget:0").rect.right<row(bt,L"disconnect:0").rect.left,"Delete and disconnect no longer share a distinct two-button row");
        expect(row(bt,L"forget:1").offscreen&&row(bt,L"connect:2").offscreen,"An unrelated device action was revealed");
        auto action=row(bt,L"disconnect:0").rect;expect(bt.Hit((action.left+action.right)/2,(action.top+action.bottom)/2)==index(bt,L"disconnect:0"),"Device row swallowed the disconnect button");
        bt.Activate(index(bt,L"device:0"));expect(bt.functionalExtent==collapsed&&row(bt,L"disconnect:0").offscreen,"Device did not collapse to its original size");
        NativePopup sound(app);sound.kind=L"@magic/media-popup";sound.generic=true;sound.width=w;sound.height=600;sound.dpi=dpi;sound.dark=dark;sound.packet=CompactSoundPacket();sound.BuildRows();
        expect(row(sound,L"volume:one").rect.top==58&&row(sound,L"volume:one").rect.bottom==98&&row(sound,L"volume:microphone").offscreen&&row(sound,L"session:owned").offscreen,"Secondary volume controls leaked into the initial sound view");
        auto track=sound.RangeTrack(row(sound,L"volume:one")),mute=row(sound,L"mute:one").rect;
        expect(track.left-10>mute.right&&track.right+10<=row(sound,L"volume:one").rect.right&&track.bottom-track.top>=20,"Thick master slider overlaps mute or exceeds its row");
        for(auto id:{L"default:one",L"default:two",L"default:three"}){auto r=row(sound,id).rect;expect(r.left==24&&r.right==w-24&&r.bottom-r.top>=36,"Output device name does not use the full flat-panel content width");}
        auto compactExtent=sound.functionalExtent;sound.Activate(index(sound,L"@layout:audio-advanced"));
        expect(app.nextId==sequence&&sound.audioAdvanced&&sound.functionalExtent>compactExtent&&!row(sound,L"volume:microphone").offscreen&&!row(sound,L"session:owned").offscreen,"System sound disclosure lost microphone or application controls");
        expect(sound.AdjustableRange(row(sound,L"volume:microphone"))&&sound.AdjustableRange(row(sound,L"session:owned")),"Secondary controls bypass continuous authenticated range input");
        track=sound.RangeTrack(row(sound,L"session:owned"));mute=row(sound,L"mute:session:owned").rect;expect(track.left-10>mute.right&&track.bottom-track.top>=20,"Thick application slider overlaps mute");
        expect(sound.functionalPinned.contains(L"audio-settings")&&row(sound,L"audio-settings").rect.bottom==582,"Sound preferences footer moved into scrolling content");
        sound.Activate(index(sound,L"@layout:audio-advanced"));expect(!sound.audioAdvanced&&sound.functionalExtent==compactExtent,"System sound did not collapse");
    }
    for(auto kind:{L"@magic/user-menu",L"@magic/calendar-popup",L"@magic/keyboard-selector",L"@magic/bluetooth-popup",L"@magic/network-popup",L"@magic/media-popup",L"@magic/system-tray",L"@magic/quick-settings",L"@magic/notifications",L"@magic/power-menu",L"@magic/flyouts"})for(bool saver:{false,true}){
        NativePopup panel(app);panel.kind=kind;panel.materialPreview=true;app.model.saverActive=saver;
        expect(panel.MaterialTier()==NativeMaterial::Menu&&panel.Glass()==!saver,"Topbar panel differs from the context-menu material or ignores Energy Saver");
        for(bool dark:{false,true}){auto solid=Preview70Theme{dark}.Material(panel.MaterialTier(),false);expect(solid.a==1&&std::abs(solid.r-solid.b)<.001&&std::abs(solid.r-solid.g)<.001,"Reduced rendering is not opaque neutral light/dark");}
    }app.model.saverActive=false;
    for(float dpi:{96.f,144.f,192.f,288.f}){
        NativePopup wifi(app);wifi.kind=L"@magic/network-popup";wifi.width=360;wifi.height=500;wifi.dpi=dpi;wifi.caption=L"网络";wifi.materialPreview=true;
        wifi.packet=CompactWifiPacket();wifi.BuildRows();
        expect(row(wifi,L"adapter:one").offscreen&&row(wifi,L"scan:one").rect.right-row(wifi,L"scan:one").rect.left==24,"Adapter or oversized scan remains visible");
        expect(row(wifi,L"network-settings").rect.bottom==482&&row(wifi,L"network:one").offscreen,"Wi-Fi settings/disclosure layout differs from Bluetooth");
        auto before=app.nextId;wifi.Activate(index(wifi,L"wifi-group:aa"));expect(app.nextId==before&&!row(wifi,L"network:one").offscreen&&!row(wifi,L"forget-network:one").offscreen,"Wi-Fi disclosure issued a command or lost target actions");
        wifi.Activate(index(wifi,L"wifi-group:aa"));expect(row(wifi,L"network:one").offscreen,"Wi-Fi action did not collapse");
        if(dpi==192)for(bool dark:{false,true}){wifi.dark=dark;wifi.networkExpanded=L"wifi-group:aa";wifi.BuildRows();wifi.height=wifi.FunctionalHeight({0,0,1920,2160},2);wifi.BuildRows();AppearancePng(app.graphics,output+(dark?L"/wifi-dark.png":L"/wifi-light.png"),360,wifi.height,192,[&](ID2D1DeviceContext *c){NativePaint p(c,app.graphics,dark);p.Fill({0,0,360,wifi.height},D2D1::ColorF(dark?0x3b3439:0xc9b9ad),0);wifi.PaintPreview70(c);});}
    }
    {std::vector<BYTE> mask{255,255,255,255,0,0,0,255,0,100,200,255};HonorTransparentPixels(mask,false);expect(mask[3]==0&&mask[11]==255,"Reviewed folder conversion destroyed colored artwork");
     expect(HonorWhitePlateFallback(L"library/DockIcon-白底/ChatGPT.png")&&!HonorWhitePlateFallback(L"custom.png"),"Unreviewed/custom icon entered conversion");
     app.honor.Scheme(L"honor-translucent");AppearancePng(app.graphics,output+L"/transparent-icons.png",240,90,192,[&](ID2D1DeviceContext *c){NativePaint p(c,app.graphics,false);p.Fill({0,0,240,90},D2D1::ColorF(0x8c939e),0);expect(app.honor.Draw(app.graphics,c,L"library/DockIcon-白底/ChatGPT.png",{10,10,80,80}),"ChatGPT conversion failed");expect(app.honor.Draw(app.graphics,c,L"library/DockIcon-白底/资源管理器.png",{90,10,160,80}),"Explorer conversion failed");JsonObject item;Put(item,L"plugin",L"@default/weg-start-menu");expect(app.honor.Draw(app.graphics,c,HonorDockFile(item,L"honor-translucent"),{180,20,230,70}),"Start icon failed");});}
    // Both expansion and contraction go through the production resize graph.
    constexpr float2 tallPanel{1080,1320};constexpr size_t reserved=5702400;
    float detail=NativePopupResize::ForegroundScale(tallPanel,tallPanel,reserved,3,true);
    expect(detail>=1.f/3&&detail<1&&
           reserved+2*NativePopupResize::RasterBytes(tallPanel,detail)<=NativePopupResize::RasterBudget,
           "High-DPI disclosure lost its bounded foreground animation");
    expect(NativePopupResize::ForegroundScale(tallPanel,tallPanel,reserved,3,false)==0,
           "Unrelated resize paths should keep their full-resolution raster policy");
    app.relay=CreateWindowExW(0,L"STATIC",L"Magic compact relay",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    for(float dpi:{96.f,144.f,192.f,288.f})for(int panel:{0,1,2}){bool audio=panel==1,network=panel==2;
        NativePopup p(app);p.kind=network?L"@magic/network-popup":audio?L"@magic/media-popup":L"@magic/bluetooth-popup";p.generic=true;p.width=300;p.height=500;p.dpi=dpi;p.visible=true;p.materialPreview=true;p.token=L"owned-compact";p.packet=network?CompactWifiPacket():audio?CompactSoundPacket():CompactBluetoothPacket(2);
        p.popupScene=app.graphics.compositor.CreateContainerVisual();p.popupRoot=app.graphics.compositor.CreateContainerVisual();p.popupScene.Children().InsertAtTop(p.popupRoot);p.visual=app.graphics.compositor.CreateSpriteVisual();p.popupRoot.Children().InsertAtTop(p.visual);
        float unit=dpi/96;p.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Magic hidden compact panel",WS_POPUP,20,30,static_cast<int>(300*unit),500,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);SetWindowLongPtrW(p.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&p));
        expect(p.hwnd&&!IsWindowVisible(p.hwnd),"Compact check created a visible window");MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(p.hwnd,MONITOR_DEFAULTTONEAREST),&monitor);p.BuildRows();p.height=p.FunctionalHeight(monitor.rcWork,unit);SetWindowPos(p.hwnd,nullptr,20,30,static_cast<int>(300*unit),static_cast<int>(std::ceil(p.height*unit)),SWP_NOZORDER|SWP_NOACTIVATE);p.BuildRows();p.Draw();
        float initial=p.height;auto sequence=app.nextId;
        auto toggle=[&](){p.Activate(index(p,network?L"wifi-group:aa":audio?L"@layout:audio-advanced":L"device:0"));};
        auto switchAt=[&](ContainerVisual const &parent,float inset){
            if(audio)return;
            auto id=network?L"radio:one":L"bluetooth";auto expected=row(p,id).rect;
            expect(p.toggleVisuals.size()==1&&p.toggleVisuals.contains(id),"Disclosure duplicated or removed the radio switch");
            auto visual=p.toggleVisuals.at(id).root;auto offset=visual.Offset();
            expect(visual.Parent()==parent&&std::abs(offset.x-(expected.left+p.contentX)*unit+inset)<.01f&&
                   std::abs(offset.y-(expected.top+p.contentY)*unit+inset)<.01f,"Radio switch shifted between its panel and the morph");
        };
        if(NativeMotion(app.model)){
            {NativeRenderScope drawing(app.relay);toggle();
                expect(p.resizePendingDisclosure&&p.resizePending&&!p.resizeMotion&&p.height==initial,
                       "Click during another render did not retain the complete current panel");}
            p.FinishResize();
            expect(p.resizeMotion&&!p.resizePending,"Deferred disclosure did not animate after the render");
            switchAt(p.resizeMotion->frame.content,10*unit);p.FinishResize();switchAt(p.popupRoot,0);
            toggle();p.FinishResize();
        }
        auto bytesAt=[](float width,float height,float scale){return static_cast<size_t>(std::ceil(width*scale))*static_cast<size_t>(std::ceil(height*scale))*4;};
        for(int repeat=0;repeat<4;++repeat){
            auto old=p.surface;auto oldFull=p.surfaceBytes;auto oldLogical=bytesAt(p.width,p.height,1);toggle();
            auto finalFull=bytesAt(p.width,p.height,unit),reserve=std::max(oldFull,finalFull);
            bool fitsFull=NativePopupResize::Fits(p,oldFull,finalFull,reserve);
            bool fitsLogical=NativePopupResize::Fits(p,oldLogical,bytesAt(p.width,p.height,1),reserve);
            expect(bool(p.resizeMotion)==(NativeMotion(app.model)&&(fitsFull||fitsLogical)),
                   "Disclosure skipped the shared animation or raster-budget policy");
            if(p.resizeMotion){
                expect(p.surface!=old&&p.resizeMotion->previous.Scale().y==1&&p.resizeMotion->next.Scale().y==1,"Disclosure overwrote the old foreground or stretched text");
                auto held=p.ResizeBytes()+p.surfaceBytes;expect(held+reserve<=NativePopupResize::RasterBudget&&p.resizeInputsBlocked,"Disclosure exceeded its retained resource bound");
                if(!fitsFull){expect(p.surfaceBytes<finalFull,"High-DPI disclosure kept an oversized foreground");++adaptiveDisclosures;}
                peak=std::max(peak,held+reserve);switchAt(p.resizeMotion->frame.content,10*unit);
            }
            p.FinishResize();switchAt(p.popupRoot,0);
            expect(p.surfaceBytes==finalFull&&!p.ResizeBytes()&&!p.resizeInputsBlocked&&p.popupRoot.Children().Count()<=2+p.toggleVisuals.size(),"Disclosure lost full-resolution content or retained animation resources after settling");
        }
        expect(p.height==initial&&app.nextId==sequence,"Expand/collapse did not return to the original size or dispatched a command");
        toggle();p.Update(p.packet);expect(!p.resizeMotion||p.resizePending,"Provider refresh bypassed resize coalescing");p.FinishResize();
        app.model.saverActive=true;p.FinishResize();toggle();expect(!p.resizeMotion&&!p.Glass(),"Energy Saver retained disclosure animation or glass");app.model.saverActive=false;
        p.FinishHide(false);SetWindowLongPtrW(p.hwnd,GWLP_USERDATA,0);DestroyWindow(p.hwnd);p.hwnd=nullptr;expect(!p.surface&&!p.ResizeBytes(),"Hidden compact panel retained rasters");
    }
    for(float dpi:{96.f,192.f,288.f}){
        NativePopup p(app);p.kind=L"@magic/notifications";p.generic=true;p.width=330;p.height=500;p.dpi=dpi;p.visible=true;p.token=L"owned-compact";
        auto empty=JsonObject::Parse(LR"JSON({"token":"owned-compact","data":{"rows":[{"id":"notification-settings","label":"Notification settings"}]}})JSON");
        auto full=JsonObject::Parse(empty.Stringify());auto notices=full.GetNamedObject(L"data").GetNamedArray(L"rows");
        std::wstring detail=L"Long notification";
        for(int i=0;i<32;++i)detail+=L"\nThe full notification must remain readable as the panel shrinks.";
        JsonObject notice,dismiss;Put(notice,L"id",std::wstring(L"notification:owned"));Put(notice,L"label",std::wstring(L"Fixture"));Put(notice,L"detail",detail);
        Put(dismiss,L"id",std::wstring(L"dismiss:owned"));notices.Append(notice);notices.Append(dismiss);p.packet=full;
        auto c=app.graphics.compositor;
        p.popupScene=c.CreateContainerVisual();p.popupRoot=c.CreateContainerVisual();p.popupScene.Children().InsertAtTop(p.popupRoot);p.visual=c.CreateSpriteVisual();p.popupRoot.Children().InsertAtTop(p.visual);
        float unit=dpi/96;int width=static_cast<int>(p.width*unit);
        p.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Magic hidden long notification",WS_POPUP,20,30,width,500,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        expect(p.hwnd&&!IsWindowVisible(p.hwnd),"Notification check created a visible window");
        MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(p.hwnd,MONITOR_DEFAULTTONEAREST),&monitor);
        p.BuildRows();p.height=p.FunctionalHeight(monitor.rcWork,unit);
        SetWindowPos(p.hwnd,nullptr,20,30,width,static_cast<int>(std::ceil(p.height*unit)),SWP_NOZORDER|SWP_NOACTIVATE);
        p.BuildRows();p.Draw();auto beforeBytes=p.surfaceBytes;float before=p.height;
        p.Update(empty);
        float2 previous{static_cast<float>(width),std::ceil(before*unit)},next{static_cast<float>(width),std::ceil(p.height*unit)};
        auto fullBytes=NativePopupResize::RasterBytes(next,1),reserve=std::max(beforeBytes,fullBytes);
        bool fits=NativePopupResize::Fits(p,NativePopupResize::RasterBytes(previous,1/unit),
            NativePopupResize::RasterBytes(next,1/unit),reserve);
        expect(p.height<before&&bool(p.resizeMotion)==(fits&&NativeMotion(app.model)),
            "Long notification deletion skipped the bounded collapse");
        if(p.resizeMotion){
            expect(p.ResizeBytes()+p.surfaceBytes+reserve<=NativePopupResize::RasterBudget&&p.resizeInputsBlocked,
                "Notification collapse exceeded the shared raster budget");
            if(p.surfaceBytes<fullBytes)++notificationResizes;
            p.Update(empty);p.FinishResize(true,true,true);
        }
        expect(!p.resizeMotion&&!p.resizePending&&p.surfaceBytes==fullBytes&&p.rows.size()==1,
            "Duplicate notification update repeated the collapse or skipped the complete final frame");
        p.FinishHide(false);DestroyWindow(p.hwnd);p.hwnd=nullptr;
    }
    {
        NativePopup display(app);display.kind=L"@magic/quick-settings";display.generic=true;display.width=360;display.height=420;display.visible=true;
        display.popupRoot=app.graphics.compositor.CreateContainerVisual();
        display.packet=JsonObject::Parse(LR"JSON({"data":{"nativeDisplayView":true,"rows":[{"id":"brightness:owned","label":"Brightness","control":"range","value":0.75}]}})JSON");
        display.BuildRows();auto at=index(display,L"brightness:owned");auto bounds=display.rows[at].rect;
        display.interactionPoint={bounds.left+5,bounds.top+6};display.SyncInteraction(at);
        expect(display.DisplayView()&&display.DividerPanel()&&display.interactionVisual.lastMenu&&
            display.interactionVisual.geometry.CornerRadius().x==0&&display.AdjustableRange(display.rows[at]),
            "Display brightness did not use common hover feedback or lost slider input");
        display.interactionVisual.Release(display.popupRoot);
    }
    DestroyWindow(app.relay);app.relay=nullptr;
    // Layout/material samples use live D2D painters over an owned flat backdrop;
    // they do not claim to capture DWM blur or physical-device operation.
    for(bool dark:{false,true})for(auto mode:{L"bluetooth",L"bluetooth-expanded",L"sound",L"sound-expanded",L"sliders"}){
        auto name=std::wstring(mode);NativePopup p(app);p.kind=name.starts_with(L"bluetooth")?L"@magic/bluetooth-popup":name==L"sliders"?L"@magic/quick-settings":L"@magic/media-popup";p.generic=true;p.width=360;p.height=650;p.dark=dark;p.materialPreview=true;p.caption=name.starts_with(L"bluetooth")?L"蓝牙":L"声音";
        p.packet=name.starts_with(L"bluetooth")?CompactBluetoothPacket():CompactSoundPacket();
        if(name==L"sliders")p.packet=JsonObject::Parse(LR"JSON({"data":{"rows":[{"id":"brightness:one","label":"亮度-主屏幕","control":"range","value":0.84},{"id":"volume:one","label":"音量","control":"range","value":0.55},{"id":"mute:one","label":"静音","control":"toggle"},{"id":"quick-settings","label":"系统设置"}]}})JSON");
        if(name==L"bluetooth-expanded")p.bluetoothExpanded=L"device:0";if(name==L"sound-expanded")p.audioAdvanced=true;p.BuildRows();p.height=p.FunctionalHeight({0,0,1920,2160},2);p.BuildRows();
        AppearancePng(app.graphics,output+L"/"+name+(dark?L"-dark.png":L"-light.png"),p.width,p.height,192,[&](ID2D1DeviceContext *c){NativePaint paint(c,app.graphics,dark);paint.Fill({0,0,p.width,p.height},D2D1::ColorF(dark?0x3b3439:0xc9b9ad),0);p.PaintPreview70(c);});
    }
    for(bool dark:{false,true})for(auto state:{L"selected",L"hovered",L"focused"}){
        AppearancePng(app.graphics,output+L"/interaction-"+state+(dark?L"-dark.png":L"-light.png"),160,70,192,[&](ID2D1DeviceContext *c){
            NativePaint p(c,app.graphics,dark);p.Fill({0,0,160,70},D2D1::ColorF(dark?0x202020:0xd8d4d0),0);p.Interaction(NativeRegion({10,15,150,55},{0,0,160,70},8),std::wstring(state)==L"selected",std::wstring(state)==L"hovered",std::wstring(state)==L"focused");
        });
    }
    std::ofstream report{std::filesystem::path(output+L"/checks.json")};report<<"{\"allPass\":true,\"checks\":"<<checks<<",\"peakResizeRasterBytes\":"<<peak<<",\"adaptiveDisclosures\":"<<adaptiveDisclosures<<",\"adaptiveNotificationResizes\":"<<notificationResizes<<",\"resizeDurationMs\":240,\"visibleWindowsCreated\":false,\"deviceActionsExecuted\":false,\"formalDesktopLoaded\":false}";return 0;
}
