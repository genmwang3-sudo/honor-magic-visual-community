#pragma once
// Only owned hidden HWNDs and synthetic data. These are message/lifetime checks,
// not a physical hotplug test and not a second desktop session.
inline int CheckDisplayLifecycle(std::wstring const &output){
    std::filesystem::create_directories(output);
    App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};
    auto instance=GetModuleHandleW(nullptr);
    WNDCLASSEXW relayClass{sizeof(relayClass)};relayClass.hInstance=instance;relayClass.lpfnWndProc=App::RelayProc;relayClass.lpszClassName=L"MagicOwnedDisplayLifecycleRelay";RegisterClassExW(&relayClass);
    app.relay=CreateWindowExW(0,relayClass.lpszClassName,L"Owned display relay",0,0,0,0,0,HWND_MESSAGE,nullptr,instance,&app);
    if(!app.relay)throw_last_error();
    JsonArray results;int checks=0,failed=0;
    auto expect=[&](bool ok,std::wstring const &name){JsonObject row;Put(row,L"name",name);row.Insert(L"pass",JsonValue::CreateBooleanValue(ok));results.Append(row);++checks;if(!ok)++failed;};
    auto drain=[&](bool allowQuit=false){MSG m{};int dispatched=0;while(PeekMessageW(&m,nullptr,WM_APP,0xBFFF,PM_REMOVE)){if(m.message==WM_QUIT){if(!allowQuit)expect(false,L"Lifecycle unexpectedly quit the renderer");continue;}TranslateMessage(&m);DispatchMessageW(&m);if(++dispatched>1024)throw std::runtime_error("Display message drain failed to settle");}};
    auto fixture=JsonObject::Parse(LR"({"board":"offline","title":"副屏内容","subtitle":"Owned fixture","revision":12,"offset":0,"next":-1,"tabs":[],"screens":[],"boards":[{"id":"offline","name":"Owned secondary","projection":{"originX":20,"originY":112,"stepX":96,"stepY":96},"placements":[],"tiles":[{"key":"owned-file","name":"Owned file.txt","target":"C:\\owned\\file.txt"}]}]})");
    auto createPanel=[&]()->NativeRecovery&{
        app.recovery=std::make_unique<NativeRecovery>(app);auto &panel=*app.recovery;
        panel.data=fixture;panel.view.Read(fixture);panel.width=360;panel.height=300;panel.painter.boardId=L"offline";panel.painter.materialPreview=true;
        WNDCLASSEXW wc{sizeof(wc)};wc.hInstance=instance;wc.lpfnWndProc=NativeRecovery::Proc;wc.lpszClassName=L"MagicOwnedDisplayLifecyclePanel";RegisterClassExW(&wc);
        panel.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOREDIRECTIONBITMAP,wc.lpszClassName,L"Owned recovery",WS_POPUP,-30000,-30000,360,300,nullptr,nullptr,instance,&panel);
        if(!panel.hwnd)throw_last_error();
        check_hresult(app.graphics.compositor.as<abiComposition::Desktop::ICompositorDesktopInterop>()->CreateDesktopWindowTarget(panel.hwnd,FALSE,reinterpret_cast<abiComposition::Desktop::IDesktopWindowTarget**>(put_abi(panel.target))));
        panel.root=app.graphics.compositor.CreateContainerVisual();panel.visual=app.graphics.compositor.CreateSpriteVisual();panel.root.Size({360,300});panel.visual.Size({360,300});panel.root.Children().InsertAtTop(panel.visual);panel.target.Root(panel.root);panel.Layout();panel.Draw();
        expect(!IsWindowVisible(panel.hwnd),L"Recovery fixture stays hidden");return panel;
    };
    {
        Board primary;primary.id=L"primary";primary.name=L"Owned primary";app.model.boards.push_back(primary);
        auto window=std::make_unique<Window>(app,L"primary");auto &w=*window;app.windows.push_back(std::move(window));
        w.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned desktop",WS_POPUP,-30000,-30000,360,300,nullptr,nullptr,instance,nullptr);
        w.providerState->hwnd=w.hwnd;SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&w));SetWindowLongPtrW(w.hwnd,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(Window::WndProc));w.Initialize();
        w.labelBackground.valid=true;auto version=w.iconVersion;auto redraws=w.redraws;
        {
            NativeRenderScope drawing(app.relay);
            for(int i=0;i<64;++i)SendMessageW(w.hwnd,WM_DISPLAYCHANGE,32,MAKELPARAM(1920,1080));
            expect(w.labelBackground.valid&&w.iconVersion==version&&w.redraws==redraws,L"Display broadcast does not mutate an in-flight desktop draw");
            drain();
            expect(w.labelBackground.valid&&w.iconVersion==version,L"Nested message pump cannot run deferred topology work during a draw");
        }
        drain();
        expect(w.iconVersion==version+1,L"Repeated display notifications coalesce into one refresh");
        expect(w.hwnd&&IsWindow(w.hwnd),L"Display refresh preserves the primary HWND");
        expect(!IsWindowVisible(w.hwnd),L"Desktop fixture stays hidden");
        RECT before{};GetWindowRect(w.hwnd,&before);RECT finalBounds{-29970,-29960,-29570,-29620};version=w.iconVersion;
        {
            NativeRenderScope drawing(app.relay);RECT suggested{-29990,-29990,-29590,-29650};
            SendMessageW(w.hwnd,WM_DPICHANGED,MAKELONG(144,144),reinterpret_cast<LPARAM>(&suggested));suggested=finalBounds;
            SendMessageW(w.hwnd,WM_DPICHANGED,MAKELONG(192,192),reinterpret_cast<LPARAM>(&suggested));suggested={};
            RECT actual{};GetWindowRect(w.hwnd,&actual);expect(EqualRect(&actual,&before),L"DPI callback copies its rectangle without moving or rebuilding during a draw");
            drain();GetWindowRect(w.hwnd,&actual);expect(EqualRect(&actual,&before),L"Nested pump cannot apply a pending DPI rectangle");
        }
        drain();RECT actual{};GetWindowRect(w.hwnd,&actual);
        expect(EqualRect(&actual,&finalBounds)&&w.iconVersion==version+1,L"DPI storm applies only the final copied rectangle after returning");
    }
    {
        auto &panel=createPanel();auto hwnd=panel.hwnd;auto surface=panel.surface;
        {
            NativeRenderScope drawing(app.relay);for(int i=0;i<64;++i)SendMessageW(hwnd,WM_DISPLAYCHANGE,32,MAKELPARAM(1920,1080));drain();
            expect(panel.hwnd==hwnd&&panel.surface==surface,L"Display change keeps recovery draw resources until the active draw returns");
        }
        drain();
        expect(!IsWindow(hwnd)&&!panel.hwnd&&!panel.surface&&panel.view.boards.empty(),L"Display change closes recovery even when no later paint or clock tick arrives");
        panel.Close(false,true);app.recovery.reset();
    }
    {
        auto &panel=createPanel();auto hwnd=panel.hwnd;panel.closing=true;panel.closeNotify=false;auto surface=panel.surface;
        {
            NativeRenderScope drawing(app.relay);SendMessageW(hwnd,WM_TIMER,8,0);
            expect(panel.hwnd==hwnd&&panel.surface==surface&&!panel.view.boards.empty(),L"Close animation timer cannot destroy an in-flight recovery draw");
        }
        drain();
        expect(!IsWindow(hwnd)&&!panel.hwnd&&!panel.surface&&!panel.root,L"Deferred animation close releases HWND and Composition resources");
        app.recovery.reset();
    }
    {
        auto &panel=createPanel();auto state=panel.life;panel.Navigate(L"offline");auto id=app.nextId;auto reply=app.callbacks.at(id);app.callbacks.erase(id);
        JsonObject response;response.Insert(L"ok",JsonValue::CreateBooleanValue(true));response.Insert(L"result",fixture);auto hwnd=panel.hwnd;
        {
            NativeRenderScope drawing(app.relay);SendMessageW(hwnd,WM_DISPLAYCHANGE,32,0);auto generation=panel.generation;reply(response);
            expect(panel.generation==generation&&panel.hwnd==hwnd,L"A navigation response predating display invalidation cannot reset or reopen the panel");
        }
        drain();app.recovery.reset();reply(response);
        expect(!state->owner&&!IsWindow(hwnd),L"Late navigation response is harmless after the panel owner is destroyed");
    }
    {
        auto &panel=createPanel();auto hwnd=panel.hwnd;panel.Close(false);
        if(NativeFeedbackMotion(app.model)){
            expect(panel.hwnd==hwnd&&panel.closing,L"Ordinary user close retains the shared exit animation");
            SendMessageW(hwnd,WM_TIMER,8,0);
        }
        expect(!IsWindow(hwnd)&&!panel.hwnd,L"Ordinary animated or reduced-motion close finishes cleanly");app.recovery.reset();
    }
    // Exercise the real model->window reconciliation, with all screen rectangles
    // outside the virtual desktop and no connected bridge or desktop lease.
    WNDCLASSEXW desktopClass{sizeof(desktopClass)};desktopClass.hInstance=instance;desktopClass.lpfnWndProc=Window::WndProc;desktopClass.lpszClassName=L"MagicCompositionTrialWindow";RegisterClassExW(&desktopClass);
    app.started=true;app.graphicsReady=true;auto primaryHwnd=app.windows.front()->hwnd;
    auto snapshot=[&](bool secondary,int revision){
        auto value=JsonObject::Parse(LR"({"session":"owned-display-lifecycle","revision":1,"workspaceVersion":1,"desktopRuntime":true,"syntheticIcons":true,"boards":[{"id":"primary","name":"Owned primary","screen":{"x":-30000,"y":-30000,"width":360,"height":300},"placements":[],"tiles":[]}]})");
        Put(value,L"revision",revision);Put(value,L"workspaceVersion",revision);
        if(secondary)value.GetNamedArray(L"boards").Append(JsonObject::Parse(LR"({"id":"secondary","name":"Owned secondary","screen":{"x":-31000,"y":-30000,"width":360,"height":300},"placements":[],"tiles":[]})"));
        JsonObject packet;packet.Insert(L"snapshot",value);app.Packet(to_string(packet.Stringify()));
    };
    for(int cycle=0;cycle<16;++cycle){
        snapshot(true,cycle*2+1);HWND secondary=nullptr;std::shared_ptr<ProviderState> state;
        for(auto const &window:app.windows)if(window->hwnd&&window->boardId==L"secondary"){secondary=window->hwnd;state=window->providerState;}
        expect(secondary&&IsWindow(secondary)&&!IsWindowVisible(secondary),L"Synthetic reconnection creates only a hidden secondary HWND");
        for(auto const &window:app.windows)if(window->hwnd)SendMessageW(window->hwnd,WM_DISPLAYCHANGE,32,0);
        snapshot(false,cycle*2+2);drain();
        expect(primaryHwnd&&IsWindow(primaryHwnd)&&app.windows.front()->hwnd==primaryHwnd,L"Synthetic removal preserves the original primary HWND");
        expect(!IsWindow(secondary)&&state&&!state->alive,L"Removed secondary HWND and its callback identity are retired");
        expect(std::count_if(app.windows.begin(),app.windows.end(),[](auto const &window){return window->hwnd!=nullptr;})==1,L"Repeated synthetic removal leaves exactly one live desktop HWND");
    }
    {
        auto recoveries=app.graphics.recoveries;
        {NativeRenderScope drawing(app.relay);app.Recover();drain();expect(app.graphics.recoveries==recoveries&&IsWindow(primaryHwnd),L"Device recovery cannot replace the graphics device during an active draw");}
        drain();expect(app.graphics.recoveries==recoveries+1&&IsWindow(primaryHwnd),L"Deferred device recovery refreshes graphics without replacing the primary HWND");
    }
    app.shell=std::make_unique<NativeShell>(app,false);
    for(bool dock:{false,true})for(int nextDpi:{144,192}){
        auto bar=std::make_unique<NativeBar>(app,*app.shell,L"owned-bar",dock);bar->visible=false;bar->dpi=96;bar->data=JsonObject{};bar->settings=JsonObject{};
        bar->hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned hidden bar",WS_POPUP,-30000,-30000,64,32,nullptr,nullptr,instance,nullptr);
        SetWindowLongPtrW(bar->hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(bar.get()));SetWindowLongPtrW(bar->hwnd,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(NativeBar::Proc));
        bar->surface=app.graphics.composition.CreateDrawingSurface({64,32},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);bar->surfaceBytes=64*32*4;
        auto &owned=*bar;app.shell->bars[L"owned"]=std::move(bar);auto surface=owned.surface;
        {
            NativeRenderScope drawing(app.relay);SendMessageW(owned.hwnd,WM_DPICHANGED,MAKELONG(nextDpi,nextDpi),0);drain();
            expect(owned.dpi==96&&owned.surface==surface,L"Toolbar and Dock DPI callbacks retain render state during another active draw");
        }
        drain();expect(owned.dpi==nextDpi&&!owned.surface&&!IsWindowVisible(owned.hwnd),L"Toolbar and Dock DPI refresh applies safely without showing the hidden fixture");
        app.shell->bars.clear();
    }
    {
        NativeRenderScope drawing(app.relay);app.shell->geometryQueued=true;app.shell->RefreshGeometry();drain();
        expect(app.shell->geometryQueued,L"Shell geometry timer cannot refresh bars during an active draw");
    }
    drain();expect(!app.shell->geometryQueued,L"Deferred shell geometry refresh settles after returning from the draw");
    {
        NativeRenderScope drawing(app.relay);SendMessageW(app.relay,PacketMessage,1,0);drain();
        expect(!app.stopping&&IsWindow(primaryHwnd),L"Pipe termination cannot destroy windows from a nested draw pump");
    }
    drain(true);expect(app.stopping&&app.windows.empty()&&!IsWindow(primaryHwnd),L"Deferred pipe termination tears down the renderer after the draw returns");
    app.Shutdown();drain(true);DestroyWindow(app.relay);app.relay=nullptr;
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(failed==0));Put(report,L"checks",checks);Put(report,L"failed",failed);report.Insert(L"formalDesktopLoaded",JsonValue::CreateBooleanValue(false));report.Insert(L"realHotplugPerformed",JsonValue::CreateBooleanValue(false));report.Insert(L"results",results);
    Put(report,L"syntheticTopologyCycles",16);Put(report,L"broadcastStormMessages",128);
    std::ofstream file{std::filesystem::path(output+L"/checks.json")};file<<to_string(report.Stringify());return failed?1:0;
}
