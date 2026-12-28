#pragma once
inline int CheckV071Bilibili(std::wstring const &output) {
    std::filesystem::create_directories(output);
    App app;app.graphics.Start();app.model.synthetic=true;app.model.components=true;
    app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;
    Board board;board.id=L"bili-owned";board.stepX=board.stepY=96;
    Tile card;card.key=L"card:bili";card.card=JsonObject::Parse(LR"({"id":"bili","type":"system.bilibili","columns":4,"rows":2,"settings":{}})");
    board.tiles={card};board.positions[card.key]={0,0,4,2};app.model.boards={board};
    Window window(app,board.id);window.width=640;window.height=480;
    window.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Owned Bilibili",WS_POPUP,0,0,640,480,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!window.hwnd)throw_last_error();
    int checks=0,images=0;
    auto expect=[&](bool pass,char const *name){if(!pass)throw std::runtime_error(name);++checks;};
    auto data=JsonObject::Parse(LR"({"available":true,"loggedIn":true,"accountName":"示例账号","updatedText":"刚刚更新","followingTotal":24,"dynamic":[],"following":[]})");
    for(int i=0;i<24;i++) {
        JsonObject row;Put(row,L"id",std::to_wstring(i));Put(row,L"author",i%2?L"日常研究所":L"像素工坊");
        Put(row,L"text",L"跨越屏幕与窗口的桌面设计 · "+std::to_wstring(i+1));
        Put(row,L"when",L"3 分钟前");Put(row,L"tagLabel",i%3?L"有更新":L"直播中");
        data.GetNamedArray(L"dynamic").Append(row);data.GetNamedArray(L"following").Append(row);
    }
    app.model.bilibiliData=data;
    com_ptr<ID2D1DeviceContext> measure;check_hresult(app.graphics.d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,measure.put()));
    NativePaint textPaint(measure.get(),app.graphics,false);textPaint.theme.card=true;textPaint.textFloor=12;
    auto columns=NativeBiliListTextBounds(textPaint,{14,40,362,68},L"UP",L"");
    expect(columns.body.right==362&&columns.time.left==columns.time.right,"Empty timestamps still reserve a dead text column");
    auto title=textPaint.CardTextLayout(L"这条标题应完整展示而不是在仍有空位时提前省略",columns.body,10);
    DWRITE_LINE_METRICS line{};UINT32 lineCount=0;check_hresult(title->GetLineMetrics(&line,1,&lineCount));
    expect(lineCount==1&&!line.isTrimmed,"A title that fits the measured free width is truncated");
    for(auto author:{L"UP",L"拥有很长名称的动态发布者"})for(auto when:{L"",L"30 分钟前"}){
        auto cells=NativeBiliListTextBounds(textPaint,{14,40,362,68},author,when);
        expect(cells.author.right<=cells.body.left&&cells.body.right<=cells.time.left&&cells.body.right>cells.body.left,"Measured text columns overlap or exhaust content width");
    }
    auto detailText=NativeBiliDetailTextBounds(textPaint,NativeBiliCell(0,376,184,false,true),L"UP");
    float detailWidth=detailText.body.right-detailText.body.left,detailHeight=detailText.body.bottom-detailText.body.top;
    std::wstring shortDetail=L"完整的详情标题应当使用实际可用高度展示多行内容",longDetail=shortDetail;
    float shortWidth=NativeCardTextWidth(textPaint,shortDetail,11);
    // Force the long case past the actual DWrite advance, not an assumed
    // character count. The original 23-character fixture fits one line.
    while(NativeCardTextWidth(textPaint,longDetail,11)<=detailWidth*1.25f&&longDetail.size()<96)longDetail+=L"更多内容";
    float longWidth=NativeCardTextWidth(textPaint,longDetail,11);
    auto shortLayout=textPaint.CardTextLayout(shortDetail,detailText.body,11,400,DWRITE_TEXT_ALIGNMENT_LEADING,0,true,3,true);
    auto detailLayout=textPaint.CardTextLayout(longDetail,detailText.body,11,400,DWRITE_TEXT_ALIGNMENT_LEADING,0,true,3,true);
    DWRITE_LINE_METRICS shortLines[8]{},details[8]{};UINT32 shortCount=0,detailCount=0;
    check_hresult(shortLayout->GetLineMetrics(shortLines,8,&shortCount));check_hresult(detailLayout->GetLineMetrics(details,8,&detailCount));
    JsonObject textMetrics;Put(textMetrics,L"bodyWidth",detailWidth);Put(textMetrics,L"bodyHeight",detailHeight);Put(textMetrics,L"fontSize",textPaint.FontSize(11));Put(textMetrics,L"shortAdvance",shortWidth);Put(textMetrics,L"longAdvance",longWidth);Put(textMetrics,L"shortLineCount",shortCount);Put(textMetrics,L"longLineCount",detailCount);Put(textMetrics,L"maximumLayoutHeight",detailLayout->GetMaxHeight());
    JsonArray lineMetrics;for(UINT32 i=0;i<detailCount;i++){JsonObject row;Put(row,L"height",details[i].height);Put(row,L"baseline",details[i].baseline);row.Insert(L"trimmed",JsonValue::CreateBooleanValue(details[i].isTrimmed));lineMetrics.Append(row);}textMetrics.Insert(L"lines",lineMetrics);std::ofstream(std::filesystem::path(output)/L"text-metrics.json")<<to_string(textMetrics.Stringify());
    expect(shortWidth<=detailWidth&&shortCount==1&&!shortLines[0].isTrimmed,"Detail text that fits the actual advance should stay on one complete line");
    expect(longWidth>detailWidth&&longWidth<detailWidth*2,"Measured long detail fixture did not cross the wrapping boundary");
    expect(detailLayout->GetWordWrapping()==DWRITE_WORD_WRAPPING_WRAP&&detailCount>=2&&!details[0].isTrimmed&&detailLayout->GetMaxHeight()+.01f>=details[0].height+details[1].height,"Long detail body did not use two complete available lines");
    window.bilibiliStates[card.key].detail=true;
    window.ScheduleBilibiliRotation();
    expect(!window.bilibiliStates[card.key].rotateAt,"Hidden card acquired a carousel timer");
    window.sessionPaused=true;window.ScheduleBilibiliRotation();
    expect(!window.bilibiliStates[card.key].rotateAt,"Paused card acquired a carousel timer");
    window.sessionPaused=false;
    window.BilibiliWheel(card,-120);
    expect(window.bilibiliStates[card.key].page==1,"Detail navigation did not select the next pair");
    expect(!window.cardContentMotion.root&&!window.cardContentMotion.bytes,"Hidden navigation retained a composition scene");
    window.bilibiliStates[card.key].detail=false;
    window.BilibiliWheel(card,-120);
    expect(window.bilibiliStates[card.key].scroll==1,"Overview list did not scroll");
    Model stale;
    auto current=JsonObject::Parse(LR"({"sourceSession":"owned","sourceRevision":3,"qrActive":true,"qrPng":"fixture"})");
    stale.ReadBilibili(current);
    stale.ReadBilibili(JsonObject::Parse(LR"({"sourceSession":"owned","sourceRevision":2,"qrActive":false})"));
    expect(Bool(stale.bilibiliData,L"qrActive"),"Older snapshot replaced the QR state");
    stale.ReadBilibili(JsonObject{});
    expect(Bool(stale.bilibiliData,L"qrActive"),"Uninitialized snapshot replaced the QR state");
    auto next=JsonObject::Parse(LR"({"sourceSession":"owned","sourceRevision":4,"qrActive":false})");
    stale.ReadBilibili(next);
    expect(!Bool(stale.bilibiliData,L"qrActive"),"New login state was discarded");
    for(bool dark:{false,true})for(float dpi:{96.f,144.f,192.f,288.f})for(int view=0;view<6;view++) {
        Preview70Theme::systemDark=dark;window.dpi=dpi;window.bilibiliStates[card.key]={};
        window.bilibiliViews[card.key]=view==1||view==3?L"following":L"dynamic";
        auto &state=window.bilibiliStates[card.key];state.detail=view==2||view==3;state.account=view==4;
        app.model.bilibiliData=JsonObject::Parse(data.Stringify());
        if(view==5)app.model.bilibiliData.Insert(L"loggedIn",JsonValue::CreateBooleanValue(false));
        auto path=output+L"/bili-"+(dark?L"dark-":L"light-")+std::to_wstring(static_cast<int>(dpi))+L"-"+std::to_wstring(view)+L".png";
        AppearancePng(app.graphics,path,376,184,dpi,[&](auto context){window.PaintCard(context,card,{0,0,376,184},NativeCardRenderPurpose::Detached);});++images;
        expect(!window.cardContentMotion.root,"Painting created a transition scene");
    }
    app.model.bilibiliData=data;window.bilibiliStates[card.key]={};window.dpi=96;
    auto compositor=app.graphics.compositor;
    window.root=compositor.CreateContainerVisual();window.pageLayer=compositor.CreateContainerVisual();
    window.root.Children().InsertAtTop(window.pageLayer);window.desktop=compositor.CreateSpriteVisual();
    window.pageLayer.Children().InsertAtBottom(window.desktop);
    window.rootPixelWidth=640;window.rootPixelHeight=480;window.desktopStamp.valid=true;
    window.desktopSurface=app.graphics.composition.CreateDrawingSurface({640,480},
        Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
    window.desktop.Brush(compositor.CreateSurfaceBrush(window.desktopSurface));
    {
        auto interop=window.desktopSurface.as<abiComposition::ICompositionDrawingSurfaceInterop>();
        com_ptr<ID2D1DeviceContext> context;POINT offset{};
        check_hresult(interop->BeginDraw(nullptr,__uuidof(ID2D1DeviceContext),context.put_void(),&offset));
        context->Clear(D2D1::ColorF(0,0));check_hresult(interop->EndDraw());
    }
    SetWindowPos(window.hwnd,nullptr,-30000,-30000,640,480,SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW);
    window.ChangeBilibili(card,[&]{window.bilibiliStates[card.key].detail=true;});
    expect(window.cardContentMotion.root&&window.cardContentMotion.bytes>0,"Visible state change did not enter the native content transition");
    expect(window.bilibiliStates[card.key].rotateAt>GetTickCount64(),"Visible detail view did not request its bounded carousel timer");
    window.ResetCardContentMotion(true);
    expect(!window.cardContentMotion.root&&!window.cardContentMotion.bytes,"Transition completion retained foreground pixels");
    for(int interval:{3000,7000,0,4500}){
        auto settings=JsonObject{};Put(settings,L"rotationMs",interval);card.card.Insert(L"settings",settings);
        auto before=GetTickCount64();window.ScheduleBilibiliRotation();auto after=GetTickCount64();auto const &state=window.bilibiliStates[card.key];
        expect(interval?state.rotateAt>=before+interval&&state.rotateAt<=after+interval&&state.interval==interval:!state.rotateAt&&!state.interval,"Changed carousel interval retained its previous deadline");
    }
    window.dragging=true;window.ScheduleBilibiliRotation();expect(!window.bilibiliStates[card.key].rotateAt,"Dragging retained a carousel timer");window.dragging=false;
    window.pressed=true;window.ScheduleBilibiliRotation();expect(!window.bilibiliStates[card.key].rotateAt,"Pressing retained a carousel timer");window.pressed=false;
    app.stageDesktopHidden=true;window.ScheduleBilibiliRotation();expect(!window.bilibiliStates[card.key].rotateAt,"Hidden desktop retained a carousel timer");app.stageDesktopHidden=false;
    app.model.saverActive=true;window.ScheduleBilibiliRotation();expect(!window.bilibiliStates[card.key].rotateAt,"Battery saver retained a carousel timer");app.model.saverActive=false;
    window.outgoingPage=compositor.CreateContainerVisual();window.ScheduleBilibiliRotation();expect(!window.bilibiliStates[card.key].rotateAt,"Page transition retained a carousel timer");window.outgoingPage=nullptr;
    window.sessionPaused=true;window.ScheduleBilibiliRotation();
    expect(!window.bilibiliStates[card.key].rotateAt,"Locking did not release carousel demand");
    window.sessionPaused=false;ShowWindow(window.hwnd,SW_HIDE);window.ScheduleBilibiliRotation();
    expect(!window.bilibiliStates[card.key].rotateAt,"Hiding did not release carousel demand");
    window.desktop.Brush(nullptr);window.desktopSurface=nullptr;window.pageLayer.Children().RemoveAll();
    window.root.Children().RemoveAll();window.pageLayer=nullptr;window.root=nullptr;window.desktop=nullptr;
    app.model.boards.front().tiles.clear();window.ScheduleBilibiliRotation();
    expect(window.bilibiliStates.empty(),"Removed card retained rotation state");
    window.ResetCardContentMotion();
    expect(!window.cardContentMotion.bytes,"Removed card retained transient surfaces");
    DestroyWindow(window.hwnd);window.hwnd=nullptr;
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"checks",checks);Put(report,L"images",images);
    Put(report,L"scope",std::wstring(L"Native card painters, owned hidden HWND, stale snapshot and lifecycle checks; no real account or desktop loading."));
    std::ofstream(std::filesystem::path(output)/L"report.json")<<to_string(report.Stringify());
    return 0;
}
