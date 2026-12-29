#pragma once
// Real painters and layout/state paths with disposable data and hidden HWNDs.
// No desktop takeover, user preference writes, device commands or Shell verbs.
inline int CheckV052UiFeedback(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.saverKnown=true;app.model.saverActive=false;app.model.preferences=JsonObject{};
    int checks=0,images=0;auto expect=[&](bool ok,char const *why){if(!ok){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    auto row=[](NativePopup &p,std::wstring const &id)->PopupRow&{for(auto &r:p.rows)if(r.id==id)return r;throw std::runtime_error("Missing fixture row");};
    auto measure=[&](std::wstring const &text,float size){com_ptr<IDWriteTextLayout> layout;check_hresult(app.graphics.text->CreateTextLayout(text.c_str(),static_cast<UINT32>(text.size()),app.graphics.Format(size,false,400),4096,100,layout.put()));DWRITE_TEXT_METRICS m{};check_hresult(layout->GetMetrics(&m));return m.widthIncludingTrailingWhitespace;};
    for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f}){
        NativePopup menu(app);menu.kind=L"@magic/context-menu";menu.dpi=dpi;menu.dark=dark;menu.materialPreview=true;menu.packet=JsonObject::Parse(LR"({"data":{"menuStyle":"toolbar","rows":[{"id":"clear","label":"清空回收站","detail":"trash"},{"id":"separator","control":"separator"},{"id":"edit","label":"编辑图标","detail":"pencil"},{"id":"separator2","control":"separator"},{"id":"remove","label":"移除模块","detail":"package-minus"}]},"payload":{}})");
        menu.LayoutContext(1200,1200,menu.ContextPreferredWidth());menu.BuildRows();
        expect(menu.width<260,"Short menus retain an oversized fixed width");
        expect(std::abs(menu.rows.front().rect.top-(menu.height-menu.rows.back().rect.bottom))<.01f,"Menu top and bottom content margins differ");
        auto values=menu.Data().GetNamedArray(L"rows");values.Clear();JsonObject item;Put(item,L"id",L"native");Put(item,L"label",L"Windows 原生菜单（测试）\tShift+F10");Put(item,L"detail",L"more");values.Append(item);
        menu.LayoutContext(1200,1200,menu.ContextPreferredWidth());menu.BuildRows();auto r=menu.rows.front().rect;
        float shortcut=measure(L"Shift+F10",NativePanelType::Caption),available=r.right-10-shortcut-8-(r.left+38);
        expect(measure(L"Windows 原生菜单（测试）",NativePanelType::Body)<=available+.1f,"Menu label collides with the shortcut");
        if(dpi==192){AppearancePng(app.graphics,output+(dark?L"/menu-dark.png":L"/menu-light.png"),menu.width,menu.height,dpi,[&](auto c){c->Clear(D2D1::ColorF(dark?0x30343d:0xaacfee));menu.PaintContext(c);});++images;}
        NativePopup bt(app);bt.kind=L"@magic/bluetooth-popup";bt.width=360;bt.height=600;bt.packet=CompactBluetoothPacket(6);bt.dark=dark;bt.dpi=dpi;bt.materialPreview=true;bt.BuildRows();bt.height=bt.FunctionalHeight({0,0,4000,4000},dpi/96);bt.BuildRows();
        expect(std::count_if(bt.rows.begin(),bt.rows.end(),[](auto const&r){return !r.offscreen&&r.label==L"查找新设备";})==1,"Bluetooth discovery is duplicated");
        expect(row(bt,L"bt-discover").rect.bottom<=94&&row(bt,L"bt-find").rect.top>=bt.functionalBottom,"Refresh and discover are not separated");
        expect(row(bt,L"bt-discover").rect.right-row(bt,L"bt-discover").rect.left==24,"Bluetooth refresh consumes a list row");
        NativePopup notice(app);notice.kind=L"@magic/notifications";notice.width=330;notice.height=400;notice.dark=dark;notice.dpi=dpi;notice.materialPreview=true;notice.packet=JsonObject::Parse(LR"({"data":{"rows":[{"id":"focus","label":"免打扰-magic视界"},{"id":"clear","label":"清除全部"},{"id":"notification-settings","label":"通知设置"}]}})");notice.BuildRows();notice.height=notice.FunctionalHeight({0,0,4000,4000},dpi/96);notice.BuildRows();
        auto focus=row(notice,L"focus").rect,clear=row(notice,L"clear").rect;
        expect(focus.right+7.9f<=clear.left&&focus.left>=22,"Notification actions overlap each other");
        expect(focus.right-focus.left-12>=measure(L"免打扰-magic视界",NativePanelType::Body),"Do-not-disturb label is clipped");
        expect(focus.top>=48||focus.left>=24+measure(L"通知中心",NativePanelType::Title)+8,"Notification actions overlap the title");
        NativePopup power(app);power.kind=L"@magic/quick-settings";power.packet=JsonObject::Parse(LR"({"data":{"rows":[{"id":"power-status","label":"100%","batteryPercent":100,"acConnected":true},{"id":"honor-manager","label":"荣耀电脑管家"}]}})");
        power.BuildRows();expect((power.HostStyle()&WS_EX_NOREDIRECTIONBITMAP)!=0,"Battery panel retains the opaque GDI redirection buffer");
        NativePopup input(app);input.kind=L"@magic/network-popup";input.packet=CompactWifiPacket();expect((input.HostStyle()&WS_EX_NOREDIRECTIONBITMAP)==0,"Network password input lost its redirection host");
        for(bool list:{false,true}){
            NativePopup tray(app);tray.kind=L"@magic/system-tray";tray.trayList=list;tray.width=NativePanelLayout::TrayWidth(list);tray.height=600;tray.dark=dark;tray.dpi=dpi;tray.materialPreview=true;tray.packet=JsonObject::Parse(LR"({"data":{"rows":[]}})");
            for(int i=0;i<11;++i){JsonObject v;Put(v,L"id",L"tray:"+std::to_wstring(i));Put(v,L"label",i==0?L"截屏快捷键: F1\n贴图快捷键: F3":L"应用 / App "+std::to_wstring(i));Put(v,L"control",L"tray");tray.Data().GetNamedArray(L"rows").Append(v);}
            tray.BuildRows();tray.height=tray.FunctionalHeight({0,0,4000,4000},dpi/96);tray.BuildRows();auto first=tray.rows.front().rect,icon=NativePanelLayout::TrayIcon(first,list),pin=NativePanelLayout::TrayPin(first,list);
            expect(icon.right-icon.left>=24&&pin.right-pin.left<=(icon.right-icon.left)/2,"Tray app icon and pin proportions are inverted");
            expect(pin.left>=icon.right||pin.top>=icon.bottom,"Tray app image and pin overlap");
            if(list){auto next=tray.rows[1].rect;expect(next.top-first.top>=36&&first.bottom-first.top>=32,"Tray list is too dense for images and two-line labels");}
            if(dpi==192){AppearancePng(app.graphics,output+(list?L"/tray-list":L"/tray-grid")+(dark?L"-dark.png":L"-light.png"),tray.width,tray.height,dpi,[&](auto c){c->Clear(D2D1::ColorF(dark?0x30343d:0x9dcbec));tray.PaintPreview70(c);});++images;}
        }
        if(dpi==192){for(auto *p:{&bt,&notice}){auto file=output+(p==&bt?L"/bluetooth":L"/notifications")+(dark?L"-dark.png":L"-light.png");AppearancePng(app.graphics,file,p->width,p->height,dpi,[&](auto c){c->Clear(D2D1::ColorF(dark?0x30343d:0x9dcbec));p->PaintPreview70(c);});++images;}}
    }
    // One-row folders reserve their caption and exterior shadow within one cell.
    for(float x:{72.f,96.f,165.5f})for(float y:{80.f,96.f,160.f}){
        Board b;b.id=L"geometry";b.stepX=x;b.stepY=y;app.model.boards={b};auto *board=app.model.Find(b.id);Tile folder;folder.key=L"folder";folder.folder=L"owned";folder.name=L"不常用";board->tiles={folder};Window w(app,b.id);
        board->positions={{folder.key,{0,0,2,2}}};auto square=w.RootSurfaceBounds(folder.key);
        board->positions[folder.key]={0,0,2,1};auto allocated=w.RootBounds(folder.key);auto cover=w.CoverLayout(folder,allocated);
        expect(std::abs((cover.bounds.right-cover.bounds.left)-(square.right-square.left))<.01f,"Horizontal folder is wider than a two-column square folder");
        expect(cover.bounds.top>allocated.top&&cover.caption.bottom<=allocated.bottom+.01f,"Horizontal folder caption or body leaves its retained one-row footprint");
        for(int i=0;i<3;++i){auto icon=cover.Cell(i);expect(icon.top>=cover.bounds.top&&icon.bottom<=cover.bounds.bottom&&icon.left>=cover.bounds.left&&icon.right<=cover.bounds.right,"Horizontal preview icon leaves the folder body");}
    }
    // Font floor is measured after all card-local transforms, in desktop DIPs.
    for(float dpi:{96.f,144.f,192.f,288.f})AppearancePng(app.graphics,output+L"/text-"+std::to_wstring(static_cast<int>(dpi))+L".png",300,130,dpi,[&](auto c){
        c->Clear(D2D1::ColorF(0xe6f2fc));NativePaint p(c,app.graphics,false);p.textFloor=12;int i=0;
        for(float scale:{.45f,.85f,1.6f}){c->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale)*D2D1::Matrix3x2F::Translation(8,8+i*36.f));float size=p.FontSize(9);expect(size*scale>=11.99f,"Card text shrinks below desktop filename size");p.Text(L"中文文件名称 · Native 0123",{0,0,280/scale,28/scale},9,p.theme.Ink());++i;}c->SetTransform(D2D1::Matrix3x2F::Identity());});
    {
        Board board;board.id=L"music-raster";board.stepX=board.stepY=96;Tile media;media.key=L"media";media.card=JsonObject::Parse(LR"({"type":"system.media","columns":4,"rows":2,"settings":{}})");board.tiles={media};board.positions={{media.key,{0,0,4,2}}};app.model.boards={board};
        app.model.mediaData=JsonObject::Parse(LR"({"available":true,"hasSession":true,"status":4,"id":"owned","trackId":"owned-track"})");Put(app.model.mediaData,L"title",std::wstring(32,L'W'));
        Window w(app,board.id);w.pageLayer=app.graphics.compositor.CreateContainerVisual();
        for(float dpi:{192.f,288.f,384.f}){w.dpi=dpi;w.SyncMediaTitles();if(NativeMotion(app.model)){
            if(dpi<=288)expect(w.mediaTitles.contains(media.key),"Normal high-DPI music title lost its retained scrolling path");
            if(auto found=w.mediaTitles.find(media.key);found!=w.mediaTitles.end()){auto &v=found->second;auto size=v.pixels.Size();expect(v.visual.Size().x==size.Width&&v.visual.Size().y==size.Height,"Music title stretches a lower-resolution raster");expect(v.bytes<=1024*1024&&v.bytes>256*1024,"Music title is still capped by downsampling instead of native density");}
        }}
        Put(app.model.mediaData,L"title",std::wstring(512,L'W'));w.SyncMediaTitles();expect(w.mediaTitles.empty(),"Over-budget music title retained a blurred raster");w.ClearMediaTitles();
    }
    expect(NativePopupResize::TrayDuration<=250,"Tray layout transition exceeds the direct-manipulation duration");
    auto light=Preview70Theme{false}.Material(NativeMaterial::Dock,true),dark=Preview70Theme{true}.Material(NativeMaterial::Dock,true);expect(dark.r<light.r*.3f&&std::abs(dark.a-.48f)<.001f,"Dark Dock lost the approved translucent tint");
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<"{\"allPass\":true,\"checks\":"<<checks<<",\"images\":"<<images+4<<",\"formalDesktopLoaded\":false,\"userSettingsChanged\":false}";return 0;
}
