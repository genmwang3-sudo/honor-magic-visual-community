#pragma once
inline int CheckSettingsUi(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;
    int checks=0;auto expect=[&](bool pass,char const *name){if(!pass)throw std::runtime_error(name);++checks;};
    auto settings=JsonObject::Parse(LR"({"type":"AppOrFile","path":"C:/Windows/System32/ApplicationFrameHost.exe","umid":"Windows.ImmersiveControlPanel_cw5n1h2txyewy!Microsoft.Windows.ImmersiveControlPanel","icon":"native:application"})");
    const auto settingsIcon=HonorAppFile(settings,L"honor-white");
    expect(settingsIcon.ends_with(L"/微软设置.png"),"Settings AUMID did not select its white artwork");
    expect(HonorAppFile(settings,L"honor-translucent").empty(),
        "Translucent mode reused a white Settings tile instead of the system icon");
    app.honor.Scheme(L"honor-white");
    AppearancePng(app.graphics,output+L"/settings-icon-honor-white.png",128,128,192,[&](auto c){
        c->Clear(D2D1::ColorF(.68f,.62f,.60f));
        expect(app.honor.Draw(app.graphics,c,settingsIcon,{24,24,104,104}),"Settings artwork did not decode");
    });
    Put(settings,L"icon",std::wstring(L"C:/Owned/custom.png"));expect(HonorApplication(settings)==nullptr,"Custom icon priority lost");
    Put(settings,L"icon",std::wstring(L"native:application"));Put(settings,L"umid",std::wstring(L"owned.other!app"));expect(!HonorApplication(settings),"Unrelated hosted application received Settings artwork");
    NativeShell shell(app,false);NativeBar bar(app,shell,L"owned",false);bar.width=320;bar.height=32;PopupRow row;row.id=L"owned";bar.rows={row};
    {
        std::wstring token=L"abcdef0123456789abcdef0123456789";
        winrt::handle ack{CreateEventW(nullptr,TRUE,FALSE,(L"Local\\Magic.SnipDock."+token).c_str())};
        expect(bool(ack)&&GetLastError()!=ERROR_ALREADY_EXISTS,"Snip fixture event collision");
        for(auto id:{L"left",L"right"}){
            auto &d=shell.bars[id];d=std::make_unique<NativeBar>(app,shell,id,true);
            d->hwnd=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",id,WS_POPUP,-30000,-30000,320,32,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            expect(d->hwnd!=nullptr,"Dock fixture creation failed");
            d->visible=true;ShowWindow(d->hwnd,SW_SHOWNOACTIVATE);
            SetWindowLongPtrW(d->hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(d.get()));
        }
        shell.SnipDock(token,true);
        expect(WaitForSingleObject(ack.get(),0)==WAIT_OBJECT_0,"No dock barrier");
        for(auto &[_,d]:shell.bars){
            d->Reveal();
            expect(!IsWindowVisible(d->hwnd)&&d->SuppressFullscreen(true),"Dock revealed during capture");
            expect(NativeBar::Proc(d->hwnd,WM_NCHITTEST,0,0)==HTTRANSPARENT,"Dock edge captured pointer");
        }
        shell.SetWindowsTaskbarVisibility(true);shell.SetWindowsTaskbarVisibility(false);
        shell.SnipDock(std::wstring(32,L'b'),false);
        expect(shell.DockBlocked(),"Stale release or taskbar transition dropped capture");
        shell.SetWindowsTaskbarVisibility(true);shell.SnipDock(token,false);
        expect(shell.DockBlocked(),"Lost pre-existing taskbar suppression");
        shell.SetWindowsTaskbarVisibility(false);
        expect(!shell.DockBlocked(),"Dock remained blocked");
        for(auto &[_,d]:shell.bars){
            expect(!d->taskbarSuppressed&&!IsWindowVisible(d->hwnd),"Restoration forced visibility");
            DestroyWindow(d->hwnd);d->hwnd=nullptr;
        }
        shell.bars.clear();
    }
    bar.hwnd=CreateWindowExW(0,L"STATIC",L"Owned toolbar policy check",WS_POPUP,-30000,-30000,320,32,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);bar.visible=true;ShowWindow(bar.hwnd,SW_SHOWNOACTIVATE);
    for(bool dark:{false,true})for(bool transparent:{false,true}){
        bar.dark=dark;
        const bool defaultWhite=transparent||dark;
        app.model.preferences.Insert(L"transparentToolbar",JsonValue::CreateBooleanValue(transparent));
        app.model.preferences.Insert(L"toolbarAdaptiveText",JsonValue::CreateBooleanValue(true));
        expect(bar.ToolbarItemDark(0)==defaultWhite,"An unsampled bar used the wrong default foreground");
        bar.toolbarInk[row.id]=!defaultWhite;
        expect(bar.ToolbarItemDark(0)==!defaultWhite,"Sampled foreground ignored on transparent or glass toolbar");
        if(transparent){
            bar.nextToolbarInk=GetTickCount64()+1000;
            bar.ArmToolbarSampling();bar.ScheduleToolbarContrast();
            expect(bar.toolbarSampleTimer&&bar.nextToolbarInk&&!bar.toolbarInk.at(row.id)&&!bar.nextToolbarColor,
                "Transparent toolbar must sample foreground without starting adjacent application tint");
        }
        app.model.preferences.Insert(L"toolbarAdaptiveText",JsonValue::CreateBooleanValue(false));
        expect(bar.ToolbarItemDark(0)==defaultWhite,"Disabled color did not return to the correct material default");
        bar.nextToolbarInk=GetTickCount64()+1000;bar.ArmToolbarSampling();bar.ScheduleToolbarContrast();
        expect(!bar.toolbarSampleTimer&&!bar.nextToolbarInk&&bar.toolbarInk.empty()&&!bar.contrastWork,
            "Disabled sampling retained timer or stale ink");
    }
    app.model.preferences.Insert(L"transparentToolbarMask",JsonValue::CreateBooleanValue(true));
    app.model.preferences.Insert(L"transparentToolbar",JsonValue::CreateBooleanValue(true));
    bar.data=JsonObject{};
    for(bool dark:{false,true}){
        bar.dark=dark;
        bar.data.Insert(L"dark",JsonValue::CreateBooleanValue(dark));
        auto file=output+(dark?L"/transparent-bar-mask-dark.png":L"/transparent-bar-mask-light.png");
        AppearancePng(app.graphics,file,bar.width,bar.height,96,[&](auto c){bar.PaintPreview70(c);});
        com_ptr<IWICBitmapDecoder> decoder;com_ptr<IWICBitmapFrameDecode> frame;com_ptr<IWICFormatConverter> convert;
        check_hresult(app.graphics.wic->CreateDecoderFromFilename(file.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,decoder.put()));
        check_hresult(decoder->GetFrame(0,frame.put()));check_hresult(app.graphics.wic->CreateFormatConverter(convert.put()));
        check_hresult(convert->Initialize(frame.get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
        WICRect point{30,1,1,1};BYTE top[4]{};
        check_hresult(convert->CopyPixels(&point,4,4,top));
        Preview70Theme ink{dark};ink.whiteInk=true;
        expect(top[0]==0&&top[1]==0&&top[2]==0&&top[3]>0&&ink.Ink().r==1&&ink.Ink().g==1&&ink.Ink().b==1,
            "Transparent toolbar mask or white ink depends on theme");
    }
    {
        // Exercise both real painters against controlled pixels, never the user's wallpaper.
        struct OwnedPixels {
            HDC dc=CreateCompatibleDC(nullptr);
            HBITMAP image{};
            HGDIOBJ previous{};
            void *bits{};
            ~OwnedPixels(){
                if(previous)SelectObject(dc,previous);
                if(image)DeleteObject(image);
                if(dc)DeleteDC(dc);
            }
        } pixels;
        BITMAPINFO info{};
        info.bmiHeader={sizeof(BITMAPINFOHEADER),768,-80,1,32,BI_RGB};
        pixels.image=CreateDIBSection(pixels.dc,&info,DIB_RGB_COLORS,&pixels.bits,nullptr,0);
        expect(pixels.dc&&pixels.image&&pixels.bits,"Owned toolbar bitmap unavailable");
        pixels.previous=SelectObject(pixels.dc,pixels.image);
        expect(pixels.previous&&pixels.previous!=HGDI_ERROR,"Cannot select toolbar bitmap");
        NativeToolbarBackground::Capture strip;
        NativeToolbarContrast sample;
        auto read=[&](unsigned color,float dpi){
            int w=int(376*dpi/96),h=int(32*dpi/96);
            auto data=static_cast<unsigned*>(pixels.bits);
            GdiFlush();
            std::fill_n(data,768*80,0xff00ffu);
            for(int y=5;y<5+h;++y)std::fill_n(data+y*768+8,w,color);
            strip.Read({8,12,8+w,16},pixels.dc);
            expect(strip.available&&std::all_of(strip.colors.begin(),strip.colors.end(),
                [color](auto entry){return entry==color;}),"Owned application strip mismatch");
            expect(sample.SamplePixels(pixels.dc,{0,0,w,h},{8,5},dpi),"Owned toolbar scanlines unavailable");
            auto luminance=NativeContrastPolicy::Luminance(color>>16,(color>>8)&255,color&255);
            expect(std::all_of(sample.luminance.begin(),sample.luminance.end(),
                [luminance](double value){return std::abs(value-luminance)<1e-6;}),"Toolbar sampled outside its own pixels");
        };
        read(0,96);
        auto handles=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
        for(int i=0;i<20;++i){read(0xffffff,192);read(0,96);}
        expect(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)==handles,"GDI sample handles grew");
        Window clock(app,L"owned-clock");clock.hwnd=bar.hwnd;clock.materialPreview=false;
        auto &bg=clock.labelBackground;bg.valid=bg.available=true;
        Tile tile;tile.key=L"card:clock";tile.card=JsonObject::Parse(LR"({"type":"system.clock","columns":4,"rows":2,"settings":{}})");
        bar.iconSize=18;bar.padding=8;bar.settings=JsonObject{};
        bar.entries={JsonObject::Parse(LR"({"id":"owned","type":"Text","label":"星期一    12:34    音乐"})")};
        bar.rows[0].rect={0,0,376,32};bar.width=376;
        auto previous=Preview70Theme::systemDark;
        Preview70Theme::systemDark=false;bar.dark=false;
        for(bool automatic:{false,true}){
            app.model.preferences.Insert(L"toolbarAdaptiveText",JsonValue::CreateBooleanValue(automatic));
            tile.card.Insert(L"settings",NativeClockContrast::Toggle(tile.card.GetNamedObject(L"settings")));
            expect(NativeClockContrast::Enabled(tile.card.GetNamedObject(L"settings"))==automatic,"Clock toggle lost");
            for(float dpi:{96.f,192.f}){
                clock.dpi=dpi;bar.dpi=dpi;
                auto file=output+(automatic?L"/contrast-auto-":L"/contrast-manual-")+std::to_wstring(int(dpi))+L".png";
                AppearancePng(app.graphics,file,1128,216,dpi,[&](auto c){
                    int column=0;
                    for(unsigned color:{0x101010u,0xfffacau,0xf9f9f8u}){
                        c->SetTransform(D2D1::Matrix3x2F::Translation(376.f*column++,0));
                        NativePaint paint(c,app.graphics,false);
                        paint.Fill({0,0,376,216},D2D1::ColorF(color),0);
                        bg.background=RGB(color>>16,(color>>8)&255,color&255);
                        read(color,dpi);
                        auto measured=sample.At(bar.rows[0].rect,bar.width);
                        expect(std::abs(measured-bg.Luminance(0,0))<1e-6,"Clock and toolbar luminance disagree");
                        bar.toolbarInk[row.id]=NativeContrastPolicy::Light(measured);
                        expect(bar.ToolbarItemDark(0)==(!automatic||color==0x101010u),"Unexpected transparent foreground");
                        bar.PaintToolbarItem(c,0);
                        clock.PaintCard(c,tile,{0,32,376,216});
                    }
                    c->SetTransform(D2D1::IdentityMatrix());
                });
            }
        }
        Preview70Theme::systemDark=previous;clock.hwnd=nullptr;
    }
    auto root=app.graphics.compositor.CreateContainerVisual();NativeToggleVisual toggle;
    for(float scale:{1.f,1.5f,2.f})for(bool dark:{false,true}){
        toggle.Sync(app.graphics.compositor,root,{0,0,40,23},{0,0,40,23},scale,false,true,false,Preview70Theme{dark});expect(toggle.thumb.Offset().x==2*scale,"Switch off inset/DPI mismatch");
        toggle.Sync(app.graphics.compositor,root,{0,0,40,23},{0,0,40,23},scale,true,true,true,Preview70Theme{dark});
        toggle.Sync(app.graphics.compositor,root,{0,0,40,23},{0,0,40,23},scale,false,true,true,Preview70Theme{dark});
        toggle.Sync(app.graphics.compositor,root,{0,0,40,23},{0,0,40,23},scale,true,true,false,Preview70Theme{dark});expect(toggle.thumb.Offset().x==19*scale&&toggle.on.Opacity()==1,"Reduced-motion switch did not settle immediately");
        expect(root.Children().Count()==1,"Switch reversals allocated duplicate visuals");
    }
    toggle.Release();expect(root.Children().Count()==0&&!toggle.root,"Switch visual retained after release");
    app.relay=CreateWindowExW(0,L"STATIC",L"Owned switch relay",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    auto packet=[](bool on){JsonObject data,packet;JsonArray rows;auto add=[&](std::wstring id,std::wstring label,std::wstring control=L"button"){JsonObject row;Put(row,L"id",id);Put(row,L"label",label);Put(row,L"control",control);Put(row,L"value",on?1.:0.);rows.Append(row);};
        add(L"bluetooth",L"蓝牙",L"toggle");add(L"bt-settings",L"蓝牙偏好设置");add(L"bt-discover",L"刷新");if(on)for(int i=0;i<6;++i)add(L"device:"+std::to_wstring(i),L"Owned fixture device");data.Insert(L"rows",rows);Put(data,L"title",std::wstring(L"蓝牙"));packet.Insert(L"data",data);Put(packet,L"token",std::wstring(L"owned-switch"));return packet;};
    for(float dpi:{96.f,192.f})for(bool dark:{false,true}){
        float unit=dpi/96;NativePopup p(app);p.kind=L"@magic/bluetooth-popup";p.width=300;p.dpi=dpi;p.dark=dark;p.visible=true;p.materialPreview=true;p.token=L"owned-switch";p.packet=packet(true);
        p.popupScene=app.graphics.compositor.CreateContainerVisual();p.popupRoot=app.graphics.compositor.CreateContainerVisual();p.popupScene.Children().InsertAtTop(p.popupRoot);p.visual=app.graphics.compositor.CreateSpriteVisual();p.popupRoot.Children().InsertAtTop(p.visual);
        p.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned hidden switch popup",WS_POPUP,30,40,static_cast<int>(300*unit),500,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);expect(p.hwnd&&!IsWindowVisible(p.hwnd),"Switch integration created visible window");
        MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(p.hwnd,MONITOR_DEFAULTTONEAREST),&monitor);p.BuildRows();p.height=p.FunctionalHeight(monitor.rcWork,unit);SetWindowPos(p.hwnd,nullptr,30,40,static_cast<int>(300*unit),static_cast<int>(std::ceil(p.height*unit)),SWP_NOZORDER|SWP_NOACTIVATE);p.BuildRows();p.Draw();
        expect(p.toggleVisuals.size()==1,"Live Bluetooth header bypassed animated switch");auto live=p.toggleVisuals.at(L"bluetooth").root;auto sequence=app.nextId;
        p.Update(packet(false));expect(p.toggleVisuals.at(L"bluetooth").root==live&&!p.toggleVisuals.at(L"bluetooth").value,"Resize replaced the live switch or lost its value");expect(app.nextId==sequence,"Switch visual check invoked a real device command");
        if(NativeMotion(app.model)){expect(p.resizeMotion&&live.Parent()==p.resizeMotion->frame.content&&p.resizeMotion->frame.content.Clip(),"Shrinking device panel lost its clipped switch layer");expect(bool(p.toggleVisuals.at(L"bluetooth").thumb.TryGetAnimationController(L"Offset")),"Switch stopped animating during panel resize");}
        p.FinishResize();expect(live.Parent()==p.popupRoot&&!p.resizeMotion,"Resize did not return the switch to the panel");
        app.model.saverActive=true;p.Update(packet(true));expect(!p.resizeMotion&&p.toggleVisuals.at(L"bluetooth").thumb.Offset().x==19*unit,"Saver did not settle popup switch");app.model.saverActive=false;
        p.Release();expect(p.toggleVisuals.empty()&&!live.Parent(),"Hidden popup retained switch visual");DestroyWindow(p.hwnd);p.hwnd=nullptr;
    }
    DestroyWindow(app.relay);app.relay=nullptr;
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"checks",static_cast<double>(checks));Put(report,L"scope",std::wstring(L"Isolated native icon decoding, adaptive-ink cancellation and compositor switch lifecycle. No desktop takeover or device action."));std::ofstream file(std::filesystem::path(output)/L"report.json");file<<to_string(report.Stringify());return 0;
}
