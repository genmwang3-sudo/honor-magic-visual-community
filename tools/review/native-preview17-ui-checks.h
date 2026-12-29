#pragma once
inline JsonObject Preview17NoticePacket(int count,bool input=false){
    JsonObject data,packet;JsonArray rows;
    auto add=[&](std::wstring id,std::wstring label,std::wstring detail=L"",std::wstring control=L"button"){JsonObject r;Put(r,L"id",id);Put(r,L"label",label);Put(r,L"detail",detail);Put(r,L"control",control);rows.Append(r);};
    for(int i=0;i<count;++i){auto id=std::to_wstring(i);add(L"notification:"+id,L"示例应用",L"通知内容已更新\n正文会随可用宽度换行。",L"button");add(L"dismiss:"+id,L"清除此通知");}
    if(input)add(L"owned-input",L"回复内容",L"",L"text");add(L"notification-settings",L"通知设置");
    data.Insert(L"rows",rows);Put(data,L"title",std::wstring(L"通知中心"));packet.Insert(L"data",data);Put(packet,L"token",std::wstring(L"owned-resize"));return packet;
}
inline int CheckPreview17Ui(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;app.model.synthetic=true;app.model.cardData=JsonObject{};int count=0;size_t peak=0;
    auto expect=[&](bool ok,char const *why){if(!ok){std::ofstream fail{std::filesystem::path(output+L"/failure.txt")};fail<<count<<" "<<why;throw std::runtime_error(why);}++count;};
    app.relay=CreateWindowExW(0,L"STATIC",L"Magic owned resize relay",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    for(float scale:{1.f,1.5f,2.f,3.f})for(auto work:{RECT{0,0,1920,1080},RECT{-1920,-200,0,880}})for(auto align:{L"Start",L"End",L"Center"}){
        NativePopup anchored(app);anchored.packet=Preview17NoticePacket(0);JsonObject payload,pos;int anchor=std::wstring(align)==L"End"?work.bottom-40:std::wstring(align)==L"Center"?(work.top+work.bottom)/2:work.top+40;
        Put(pos,L"y",static_cast<double>(anchor));payload.Insert(L"desiredPosition",pos);Put(payload,L"alignY",std::wstring(align));anchored.packet.Insert(L"payload",payload);int h=static_cast<int>(250*scale),top=anchored.UpdatedPanelTop({work.left,work.top,work.left+300,work.top+100},work,h,scale);
        int expected=std::wstring(align)==L"Start"?anchored.DropdownTop(anchor,scale):std::wstring(align)==L"End"?anchor-h:anchor-h/2;
        expect(top==anchored.DropdownClampTop(expected,work,h)&&top>=work.top&&top+h<=work.bottom,"Height update lost its top/bottom/center screen anchor");
    }
    for(float dpi:{96.f,144.f,192.f,288.f})for(bool dark:{false,true}){
        float unit=dpi/96;NativePopup p(app);p.kind=L"@magic/notifications";p.width=300;p.dpi=dpi;p.dark=dark;p.visible=true;p.materialPreview=true;p.token=L"owned-resize";p.packet=Preview17NoticePacket(5,true);
        p.popupScene=app.graphics.compositor.CreateContainerVisual();p.popupRoot=app.graphics.compositor.CreateContainerVisual();p.popupScene.Children().InsertAtTop(p.popupRoot);p.visual=app.graphics.compositor.CreateSpriteVisual();p.popupRoot.Children().InsertAtTop(p.visual);
        p.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Magic hidden resize",WS_POPUP,30,40,static_cast<int>(300*unit),500,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);expect(p.hwnd&&!IsWindowVisible(p.hwnd),"Resize test created a visible window");SetWindowLongPtrW(p.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&p));
        MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(p.hwnd,MONITOR_DEFAULTTONEAREST),&monitor);p.BuildRows();p.height=p.FunctionalHeight(monitor.rcWork,unit);SetWindowPos(p.hwnd,nullptr,30,40,static_cast<int>(300*unit),static_cast<int>(std::ceil(p.height*unit)),SWP_NOZORDER|SWP_NOACTIVATE);p.BuildRows();p.Draw();
        auto input=p.edits[L"owned-input"];SetWindowTextW(input,L"保留输入内容");RECT old{};GetWindowRect(p.hwnd,&old);auto bytes=p.surfaceBytes;auto sequence=app.nextId;
        p.Update(Preview17NoticePacket(0,true));
        bool motion=NativeMotion(app.model)&&bytes+p.surfaceBytes+std::max(bytes,p.surfaceBytes)<=8*1024*1024;
        expect(bool(p.resizeMotion)==motion,"Height update did not follow motion and transient raster budget policy");expect(app.nextId==sequence,"Visual resize issued an authenticated command");
        if(p.resizeMotion){
            auto frame=p.resizeMotion;expect(frame->previous.Scale().y==1&&frame->next.Scale().y==1,"Resize stretched text or icons");
            expect(bool(frame->frame.clip.TryGetAnimationController(L"Size"))&&bool(frame->frame.root.TryGetAnimationController(L"Offset")),"Rounded boundary or anchored position has no animation");
            expect(p.ResizeBytes()+p.surfaceBytes<=8*1024*1024&&p.resizeInputsBlocked,"Resize exceeded budget or left inputs active");peak=std::max(peak,p.ResizeBytes()+p.surfaceBytes);
            expect(!(GetWindowLongPtrW(input,GWL_STYLE)&WS_VISIBLE),"Native EDIT remains visible during resize");
            auto children=p.popupRoot.Children().Count();for(int i=1;i<=19;i++)p.Update(Preview17NoticePacket(i%3,true));
            expect(p.resizeMotion==frame&&p.popupRoot.Children().Count()==children&&p.resizePending,"Rapid updates accumulated scenes or were not coalesced");
            auto latest=p.resizePending;auto expired=Preview17NoticePacket(8);Put(expired,L"token",std::wstring(L"expired"));p.Update(expired);expect(p.resizePending==latest,"Expired update replaced the latest valid packet");
            NativePopup::Proc(p.hwnd,WM_TIMER,94,0);expect(!p.resizePending,"Natural cleanup did not consume the latest update");
            p.FinishResize();expect(!p.resizeMotion&&!p.resizePending&&!p.ResizeBytes()&&!p.resizeInputsBlocked&&p.visual.IsVisible(),"Resize cleanup retained a frame/pending packet");
            expect(p.Data().GetNamedArray(L"rows").Size()==4,"Coalescing failed to retain only the latest packet");
        }
        wchar_t retained[64]{};GetWindowTextW(input,retained,64);expect(std::wstring(retained)==L"保留输入内容","Resize cleared surviving native input text");
        expect(!p.opening&&p.popupRoot.Children().Count()<=2,"Resize reused an entrance spring or accumulated layers");
        p.Update(Preview17NoticePacket(5,true));p.Update(Preview17NoticePacket(0,true));NativePopup::Proc(p.hwnd,WM_KEYDOWN,0xFF,0);
        expect(!p.resizeMotion&&!p.resizePending&&!p.resizeInputsBlocked,"Input did not settle the latest geometry before hit testing");
        p.Update(Preview17NoticePacket(5,true));p.Update(Preview17NoticePacket(1,true));p.FinishResize();
        if(!p.edits.empty()){auto row=std::find_if(p.rows.begin(),p.rows.end(),[](auto const&r){return r.id==L"owned-input";});RECT edit{};GetWindowRect(input,&edit);POINT origin{edit.left,edit.top};ScreenToClient(p.hwnd,&origin);expect(row!=p.rows.end()&&std::abs(origin.y-(row->rect.top+25)*unit)<=2,"Native EDIT has stale coordinates after resize");}
        p.Update(Preview17NoticePacket(0,true));p.Update(Preview17NoticePacket(4,true));app.model.saverActive=true;NativePopup::Proc(p.hwnd,WM_POWERBROADCAST,0,0);expect(!p.resizeMotion&&!p.resizePending&&!p.ResizeBytes(),"Saver transition retained resize resources");
        p.Update(Preview17NoticePacket(0,false));expect(!p.resizeMotion&&!IsWindow(input)&&p.edits.empty(),"Saver/removed input left a child window behind");app.model.saverActive=false;
        p.resizeImmediate=true;p.Update(Preview17NoticePacket(4));p.resizeImmediate=false;expect(!p.resizeMotion,"Explicit immediate geometry path animated");
        p.surfaceBytes=8*1024*1024;p.Update(Preview17NoticePacket(0));expect(!p.resizeMotion&&p.ResizeBytes()==0&&p.surfaceBytes<=8*1024*1024,"Insufficient transition budget allocated a second raster");
        p.Update(Preview17NoticePacket(4));p.Update(Preview17NoticePacket(0));RECT scaled{40,60,640,60+static_cast<LONG>(p.height*2)};NativePopup::Proc(p.hwnd,WM_DPICHANGED,MAKEWPARAM(192,192),reinterpret_cast<LPARAM>(&scaled));expect(p.dpi==192&&!p.resizeMotion&&!p.resizePending&&!p.ResizeBytes(),"DPI change retained a stale resize scene");
        p.opening=true;p.Update(Preview17NoticePacket(0));expect(!p.resizeMotion,"An entering panel started a second resize animation");p.ResetPanelMotion();
        // The same retained graph handles changes in the tray's row count.
        p.resizeImmediate=true;p.kind=L"@magic/system-tray";p.packet=Preview17NoticePacket(5);p.generic=true;p.BuildRows();p.height=400;SetWindowPos(p.hwnd,nullptr,30,40,600,800,SWP_NOZORDER|SWP_NOACTIVATE);p.Release();p.Draw();p.resizeImmediate=false;
        auto trayBytes=p.surfaceBytes;p.Update(Preview17NoticePacket(0));bool trayMotion=NativeMotion(app.model)&&trayBytes+p.surfaceBytes+std::max(trayBytes,p.surfaceBytes)<=8*1024*1024;
        expect(bool(p.resizeMotion)==trayMotion,"Tray row-count change bypassed the shared size transition");p.FinishResize();expect(p.height==108&&!p.ResizeBytes(),"Tray did not settle to its current bounded empty height");p.kind=L"@magic/notifications";
        p.Update(Preview17NoticePacket(4));p.Update(Preview17NoticePacket(0));p.Hide(false);expect(!p.resizeMotion&&!p.resizePending&&!p.ResizeBytes()&&p.edits.empty(),"Close retained resized foregrounds or native inputs");p.FinishHide(false);expect(!p.surface&&p.surfaceBytes==0,"Closed panel retained its live raster");
        SetWindowLongPtrW(p.hwnd,GWLP_USERDATA,0);DestroyWindow(p.hwnd);p.hwnd=nullptr;
    }
    Board board;board.id=L"grid-visibility";board.originX=board.originY=16;board.gridColumns=5;board.gridRows=3;board.stepX=board.stepY=92;app.model.boards={board};
    for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f}){
        Preview70Theme::systemDark=dark;Window grid(app,board.id);grid.width=500;grid.height=310;grid.gridPreview=board;grid.dpi=dpi;grid.gridEdit=JsonObject::Parse(LR"({"paddingX":16,"workspaceWidth":500})");
        auto background=[&](ID2D1DeviceContext *c){NativePaint p(c,app.graphics,dark);for(int y=0;y<310;y+=20)for(int x=0;x<500;x+=20)p.Fill({static_cast<float>(x),static_cast<float>(y),static_cast<float>(x+20),static_cast<float>(y+20)},D2D1::ColorF((x/20+y/20)%3==0?0xffffff:(x/20+y/20)%3==1?0x000000:0xc8793f),0);};
        auto stem=output+L"/grid-"+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi));
        AppearancePng(app.graphics,stem+L"-background.png",500,310,dpi,background);
        AppearancePng(app.graphics,stem+L".png",500,310,dpi,[&](ID2D1DeviceContext *c){background(c);c->SetTransform(D2D1::Matrix3x2F::Scale(.9f,.9f,{250,155}));grid.PaintGridLines(c);});expect(true,"Grid painter failed at mixed DPI");
    }
    auto card=[&](std::wstring name,JsonObject data){app.model.encodeckData=data;Window w(app,board.id);w.materialPreview=true;Tile t;t.card=JsonObject::Parse(LR"({"type":"system.encodeck","columns":4,"rows":2,"settings":{}})");
        for(bool dark:{false,true}){Preview70Theme::systemDark=dark;AppearancePng(app.graphics,output+L"/encodeck-"+name+(dark?L"-dark.png":L"-light.png"),384,192,192,[&](ID2D1DeviceContext *c){NativePaint p(c,app.graphics,dark);p.Fill({0,0,384,192},D2D1::ColorF(dark?0x12121a:0xd7b9a3),0);expect(PaintPresetCard(w,c,t,{4,4,380,188}),"EncoDeck card painter declined the card");});}
    };
    for(auto state:{L"running-no-bridge",L"installed-not-running",L"not-found",L"invalid-path",L"original-no-cache",L"original-panel-unavailable"}){JsonObject data;Put(data,L"providerStatus",std::wstring(state));card(state,data);}
    JsonObject connecting;connecting.Insert(L"connecting",JsonValue::CreateBooleanValue(true));card(L"connecting",connecting);
    auto connected=JsonObject::Parse(LR"({"available":true,"providerStatus":"original-compatible","deviceName":"原版耳机 · 上次读取","controlReady":false,"left":{"level":82,"stale":true},"right":{"level":76,"stale":true},"case":{"level":64,"stale":true},"modes":[],"levels":[]})");card(L"original-compatible",connected);
    for(bool dark:{false,true})for(bool expanding:{false,true})for(int ms:{0,60,120,180,240}){
        // Static samples of the same geometry/easing and product foreground
        // painters. Not a captured desktop or a claim of live DWM playback.
        float t=ms/240.f,lo=0,hi=1;for(int i=0;i<20;i++){float u=(lo+hi)/2,x=3*(1-u)*(1-u)*u*.22f+3*(1-u)*u*u*.36f+u*u*u;if(x<t)lo=u;else hi=u;}
        float u=(lo+hi)/2,k=3*(1-u)*(1-u)*u*.61f+3*(1-u)*u*u+u*u*u;
        NativePopup old(app),next(app);for(auto p:{&old,&next}){p->kind=L"@magic/notifications";p->width=360;p->dark=dark;p->materialPreview=true;p->resizePainting=true;}
        old.packet=Preview17NoticePacket(expanding?0:2);next.packet=Preview17NoticePacket(expanding?2:0);old.height=expanding?300.f:420.f;next.height=expanding?420.f:300.f;old.BuildRows();next.BuildRows();float h=old.height+(next.height-old.height)*k;
        AppearancePng(app.graphics,output+L"/resize-"+(expanding?L"expand-":L"shrink-")+(dark?L"dark-":L"light-")+std::to_wstring(ms)+L".png",360,420,192,[&](ID2D1DeviceContext *c){
            NativePaint p(c,app.graphics,dark);p.Fill({0,0,360,420},D2D1::ColorF(dark?0x1b1b24:0xc3a184),0);p.Material({10,10,350,h-10},NativeMaterial::Panel,true);
            com_ptr<ID2D1Factory> factory;c->GetFactory(factory.put());com_ptr<ID2D1RoundedRectangleGeometry> mask;check_hresult(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect({10,10,350,h-10},16,16),mask.put()));
            c->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(),mask.get()),nullptr);
            for(auto [popup,alpha]:{std::pair{&old,1-k},std::pair{&next,k}}){c->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(),nullptr,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,D2D1::IdentityMatrix(),alpha),nullptr);popup->PaintPreview70(c);c->PopLayer();}c->PopLayer();
        });expect(true,"Resize foreground sampling failed");
    }
    DestroyWindow(app.relay);app.relay=nullptr;std::ofstream report{std::filesystem::path(output+L"/checks.json")};report<<"{\"allPass\":true,\"checks\":"<<count<<",\"peakResizeRasterBytes\":"<<peak<<",\"durationMs\":240,\"visibleWindowsCreated\":false,\"formalDesktopLoaded\":false}";return 0;
}
