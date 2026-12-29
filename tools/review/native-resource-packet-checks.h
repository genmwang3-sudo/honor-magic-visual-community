#pragma once

// Replay only owned packets on isolated Composition surfaces. No live counters or monitor changes.
inline void CheckResourcePackets(App &app,std::wstring const &output){
    std::ofstream log(std::filesystem::path(output)/L"resource-packets.csv");
    log<<"screens,cards,round,step,ms,primary,owner,pixels,root\n";
    auto attach=[&](int n,bool populated){
        Board board;board.id=n?L"secondary":L"primary";board.stepX=board.stepY=96;
        if(populated)for(auto type:{L"status",L"storage",L"media",L"weather",L"handoff",L"encodeck",L"weibo"}){
            Tile t;t.key=std::wstring(L"card:")+type;t.card=JsonObject{};
            Put(t.card,L"type",std::wstring(L"system.")+type);Put(t.card,L"rows",2.);Put(t.card,L"columns",2.);
            board.positions[t.key]={static_cast<int>(board.tiles.size())*2,0,2,2};board.tiles.push_back(t);
        }
        app.model.boards.push_back(board);
        auto &window=*app.windows.emplace_back(std::make_unique<Window>(app,board.id));
        window.width=1440;window.height=300;window.dpi=n?144.f:96.f;
        auto c=app.graphics.compositor;
        window.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Owned counters",WS_POPUP,-30000,-30000,1440,300,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        window.panel=c.CreateSpriteVisual();window.folderMotion=c.CreateContainerVisual();window.root=c.CreateContainerVisual();window.root.Size({1440,300});window.pageLayer=c.CreateContainerVisual();window.pageLayer.Size({1440,300});window.root.Children().InsertAtTop(window.pageLayer);window.desktop=c.CreateSpriteVisual();window.desktop.Size({1440,300});window.pageLayer.Children().InsertAtBottom(window.desktop);window.rootPixelWidth=2160;window.rootPixelHeight=450;window.desktopStamp.valid=true;
        window.desktopSurface=app.graphics.composition.CreateDrawingSurface({2160,450},Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);window.desktop.Brush(c.CreateSurfaceBrush(window.desktopSurface));{auto surface=window.desktopSurface.as<abiComposition::ICompositionDrawingSurfaceInterop>();com_ptr<ID2D1DeviceContext> dc;POINT p{};check_hresult(surface->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),dc.put_void(),&p));dc->Clear(D2D1::ColorF(0,0));check_hresult(surface->EndDraw());}
        SetWindowPos(window.hwnd,nullptr,-30000,-30000,1440,300,SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW);
    };
    auto detach=[&](){
        auto &w=*app.windows.back();
        w.ReleaseSurfaces(true);
        if(w.resourceFrame||w.desktopSurface||w.rootPixelWidth||w.rootPixelHeight)
            throw std::runtime_error("resource frame survived display release");
        w.desktop=nullptr;
        w.pageLayer.Children().RemoveAll();w.root.Children().RemoveAll();
        DestroyWindow(w.hwnd);w.hwnd=nullptr;
        app.windows.pop_back();app.model.boards.pop_back();
    };
    for(int screens:{1,2})for(int cards:{0,7}){
        attach(0,cards&&screens==1);
        for(int round=0;round<10;round++){
            if(screens==2)attach(1,cards!=0);
            auto &primary=*app.windows.front(),&owner=*app.windows.back();
            for(int step=0;step<12;step++){
                if(step==9)owner.sessionPaused=true;
                if(step==10)owner.sessionPaused=false;
                if(step==11)++owner.rootRedraws; // full paint invalidation
                auto sample=JsonObject::Parse(LR"({"memory":{"total":100000000,"free":30000000},"disks":[{"total":100000000,"free":25000001}],"gpu":37,"gpuTemperature":62,"cpuTemperature":42,"cpuTemperatureStatus":"ready"})");
                Put(sample,L"cpu",step<2?12.1:step==2?12.2:step>=9?64.:13.);
                Put(sample,L"seq",double(step));
                if(step>=4)Put(sample,L"cpuTemperatureStatus",L"stale");
                if(step>=5)Put(sample.GetNamedArray(L"disks").GetAt(0).GetObject(),L"free",24999990.);
                if(step>=6)Put(sample.GetNamedObject(L"memory"),L"free",30000010.);
                if(step>=7)Put(sample,L"gpuTemperature",65.);
                JsonObject packet;Put(packet,L"type",std::wstring(L"card-data"));packet.Insert(L"data",sample);
                auto bytes=to_string(packet.Stringify());
                auto before=owner.cardRedraws,other=primary.cardRedraws,root=primary.rootRedraws;
                auto pixels=owner.cardUpdatePixels;auto start=Clock();app.Packet(bytes);auto elapsed=Millis(start);
                auto count=owner.cardRedraws-before;
                log<<screens<<','<<cards<<','<<round<<','<<step<<','<<elapsed<<','<<primary.cardRedraws-other<<','<<count<<','<<owner.cardUpdatePixels-pixels<<','<<primary.rootRedraws-root<<'\n';
                if(Num(app.model.cardData,L"seq")!=step||primary.rootRedraws!=root||(screens==2&&primary.cardRedraws!=other))
                    throw std::runtime_error("resource packet lost or painted unrelated display");
                constexpr int expected[]={2,0,0,1,1,1,1,1,0,0,1,2};
                if(count!=(cards?expected[step]:0))throw std::runtime_error("resource packet draw count");
            }
            if(screens==2&&cards){
                auto prior=primary.rootRedraws;
                primary.desktopStamp.valid=false;
                primary.RefreshResourceCards();
                if(primary.rootRedraws!=prior||primary.resourceFrame||primary.desktopStamp.valid)
                    throw std::runtime_error("unrelated desktop entered fallback painting");
                primary.desktopStamp.valid=true;
                auto count=owner.cardRedraws;
                app.model.honorSignedIn=!app.model.honorSignedIn;
                owner.RefreshResourceCards();
                if(owner.cardRedraws!=count+1)throw std::runtime_error("storage action stale");
                owner.dpi=120;
                owner.RefreshResourceCards();
                if(owner.cardRedraws!=count+3)throw std::runtime_error("DPI invalidation skipped");
                auto &board=app.model.boards.back();
                auto previous=board.tiles;
                board.tiles.clear();owner.RefreshResourceCards();
                if(owner.resourceFrame)throw std::runtime_error("empty page retained samples");
                board.tiles=previous;owner.RefreshResourceCards();
                if(owner.cardRedraws!=count+5)throw std::runtime_error("page restoration skipped");
            }
            if(screens==2)detach();
        }
        detach();
    }
    if(!log||!app.windows.empty()||!app.model.boards.empty())throw std::runtime_error("resource fixture teardown");
    app.model.cardData=nullptr;
    auto media=app.model.mediaData;
    app.model.mediaData=JsonObject::Parse(LR"({"available":true,"hasSession":true,"id":"owned","status":4,"durationMs":150000,"positionMs":2000})");
    std::ofstream clocks(std::filesystem::path(output)/L"minute.csv");
    clocks<<"separate,case,draws,pixels\n";
    for(bool separate:{false,true}){
        attach(0,true);
        if(separate)attach(1,true);
        auto &w=*app.windows.front();
        auto &board=app.model.boards.front();
        if(separate)board.tiles.resize(2);
        Put(board.tiles[0].card,L"type",std::wstring(L"system.clock"));
        auto &custom=board.tiles[1];
        custom.card.Insert(L"custom",JsonObject::Parse(LR"({"kind":"clock","content":{"hour12":true,"showSeconds":false}})"));
        Put(custom.card,L"type",std::wstring(L"owned.clock"));
        SYSTEMTIME tick{2026,12,3,16,23,59,10,0};
        auto verify=[&](char const *name,int expected,auto action){
            auto n=w.cardRedraws;auto pixels=w.cardUpdatePixels;
            action();
            clocks<<separate<<','<<name<<','<<w.cardRedraws-n<<','<<w.cardUpdatePixels-pixels<<std::endl;
            if(w.cardRedraws-n!=expected)throw std::runtime_error(name);
        };
        auto paint=[&]{w.DrawCards(false,L"",&tick);};
        verify("first",2,paint);
        verify("same-minute",0,[&]{for(int i=0;i<10;++i){++tick.wSecond;paint();}});
        if(separate){
            auto &other=*app.windows.back();
            verify("other-screen",0,[&]{for(int i=0;i<10;++i)other.Message(WM_TIMER,73,0);});
            KillTimer(other.hwnd,73);
        }
        tick.wMinute=0;tick.wHour=0;tick.wDay=17;
        verify("midnight",2,paint);
        tick.wHour=8;verify("zone-forward",2,paint);
        tick.wHour=7;verify("zone-backward",2,paint);
        ++tick.wMinute;verify("next-minute",2,paint);
        w.dpi=120;verify("dpi",2,paint);
        ++w.rootRedraws;verify("root",2,paint);
        verify("explicit",2,[&]{w.DrawCards(true,L"system.clock");w.DrawCards(true,L"owned.clock");});
        SYSTEMTIME start{},end{};GetLocalTime(&start);
        verify("time-message",2,[&]{w.Message(WM_TIMECHANGE,0,0);});
        auto count=w.cardRedraws;auto oldPixels=w.cardUpdatePixels;
        for(int i=0;i<10;i++)w.Message(WM_TIMER,73,0);
        GetLocalTime(&end);
        clocks<<separate<<",timer-repeat,"<<w.cardRedraws-count<<','<<w.cardUpdatePixels-oldPixels<<std::endl;
        if(start.wMinute==end.wMinute&&w.cardRedraws!=count)throw std::runtime_error("repeated minute");
        custom.card.GetNamedObject(L"custom").GetNamedObject(L"content").Insert(L"showSeconds",JsonValue::CreateBooleanValue(true));
        ++w.rootRedraws;verify("seconds-enable",2,paint);
        verify("seconds-only",10,[&]{for(int i=0;i<10;++i){++tick.wSecond;paint();}});
        ++tick.wMinute;verify("mixed-minute",2,paint);
        KillTimer(w.hwnd,73);
        if(separate)detach();
        detach();
    }
    app.model.mediaData=media;
    if(!clocks)throw std::runtime_error("clock evidence");

}
