// Included inside the existing friend check. Diagnostic only, opt-in and bounded.
// Real source capture and HWND movement on the check's unswitched desktop.
JsonArray timings;
#ifdef MAGIC_DRAG_CONTROL
constexpr bool legacySource=true;
#else
constexpr bool legacySource=false;
#endif
for(int count:{1,4,16})for(auto layout:{L"grid",L"app-drawer"}){
    Board scene;scene.id=L"owned-drag-perf";scene.pageId=L"perf-page";
    scene.gridColumns=16;scene.gridRows=8;scene.stepX=96;scene.stepY=96;scene.pages={scene.pageId};
    JsonObject drag;Put(drag,L"board",scene.id);Put(drag,L"page",scene.pageId);JsonArray keys;
    for(int i=0;i<count;i++){
        Tile folder;folder.key=L"folder:perf-"+std::to_wstring(i);folder.folder=L"perf-"+std::to_wstring(i);folder.name=L"Owned folder";folder.coverLayout=layout;
        for(int j=0;j<40;j++){Tile item;item.key=L"item:"+std::to_wstring(i)+L"-"+std::to_wstring(j);item.name=L"Owned file.txt";folder.items.push_back(item);}
        scene.positions[folder.key]={2*(i%8),2*(i/8),2,2};keys.Append(JsonValue::CreateStringValue(folder.key));scene.tiles.push_back(folder);
    }
    drag.Insert(L"keys",keys);Put(drag,L"anchor",scene.tiles.front().key);Put(drag,L"grabX",12);Put(drag,L"grabY",12);app.model.boards={scene};
    Window source(app,scene.id);source.dpi=192;source.width=1540;source.height=820;source.everShown=true;
    source.root=app.graphics.compositor.CreateContainerVisual();source.pageLayer=app.graphics.compositor.CreateContainerVisual();source.root.Children().InsertAtTop(source.pageLayer);
    source.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Owned drag performance",WS_POPUP,-30000,-30000,1540,820,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    struct DragPerfHost{Window &value;~DragPerfHost(){if(value.hwnd)DestroyWindow(value.hwnd);value.hwnd=nullptr;}} owner{source};
    expect(source.hwnd!=nullptr,"Performance source HWND missing");
    JsonObject unprepared;
    {auto begin=Clock();auto first=std::make_unique<TrialDragImage>(source,drag,POINT{-30000,-30000});Put(unprepared,L"totalMs",Millis(begin));
#ifdef MAGIC_DRAG_PERF_TRACE
        Put(unprepared,L"hostMs",TrialDragImage::perf.host);Put(unprepared,L"targetMs",TrialDragImage::perf.target);Put(unprepared,L"paintMs",TrialDragImage::perf.paint);Put(unprepared,L"shadowsMs",TrialDragImage::perf.shadows);
#endif
    }
    source.labelBackground.Invalidate();
    // A displayed desktop has already loaded this before BeginDraw. Isolate
    // that source initialization from grab latency rather than attributing a
    // newly constructed fixture's wallpaper COM/decode to every grab.
    auto prepareStart=Clock();source.labelBackground.Load(app.graphics,source.hwnd);double prepareMs=Millis(prepareStart);
    std::vector<double> creation;double stationaryMs=0,movementMs=0,legacyMovementMs=0,maximumMoveMs=0;float2 raster{};bool sameSurface=true;int hostWidth=0,hostHeight=0;float density=0;
    DWORD gdiBefore=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS),userBefore=GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS);
    JsonArray phases;
    for(int repeat=0;repeat<6;repeat++){
        auto began=Clock();auto image=std::make_unique<TrialDragImage>(source,drag,POINT{-30000,-30000});creation.push_back(Millis(began));
        expect(image->Surface()&&image->Captured(scene.tiles.front().key),"Performance capture missing");
#ifdef MAGIC_DRAG_PERF_TRACE
        JsonObject phase;Put(phase,L"hostMs",TrialDragImage::perf.host);Put(phase,L"targetMs",TrialDragImage::perf.target);Put(phase,L"paintMs",TrialDragImage::perf.paint);Put(phase,L"shadowsMs",TrialDragImage::perf.shadows);phases.Append(phase);
#endif
        auto surface=image->surface;auto size=surface.Size();raster={size.Width,size.Height};density=image->scale;
        expect(legacySource||uint64_t(size.Width)*uint64_t(size.Height)*4<=8*1024*1024,"Rounded grab surface exceeds 8 MiB");
        RECT bounds{};GetWindowRect(image->hwnd,&bounds);hostWidth=bounds.right-bounds.left;hostHeight=bounds.bottom-bounds.top;
        began=Clock();for(int step=0;step<300;step++)image->Move(POINT{-30000,-30000});stationaryMs+=Millis(began);
        auto batch=[&](bool legacy){auto begin=Clock();for(int step=0;step<300;step++){
            POINT pointer{-30000+(step%101),-30000+(step%83)};auto tick=Clock();
            if(!legacy){image->Move(pointer);maximumMoveMs=std::max(maximumMoveMs,Millis(tick));}
            else{
                // Exact stable-DPI host-position policy from bd6702d, excluding
                // its bounded telemetry. Both batches retain the same image.
                UINT dx=96,dy=96;float next=source.dpi/96;if(image->monitorDpi&&SUCCEEDED(image->monitorDpi(MonitorFromPoint(pointer,MONITOR_DEFAULTTONEAREST),0,&dx,&dy)))next=dx/96.f;
                expect(next==image->scale,"Stable-DPI replay crossed monitors");
                if(pointer.x!=image->position.x||pointer.y!=image->position.y){SetWindowPos(image->hwnd,HWND_TOPMOST,static_cast<int>(DragImageOrigin(pointer.x,image->grabX,image->scale))-image->hostPad,static_cast<int>(DragImageOrigin(pointer.y,image->grabY,image->scale))-image->hostPad,0,0,SWP_NOACTIVATE|SWP_SHOWWINDOW|SWP_NOSIZE);image->position=pointer;}
            }
        }return Millis(begin);};
        if(repeat%2){movementMs+=batch(false);legacyMovementMs+=batch(true);}else{legacyMovementMs+=batch(true);movementMs+=batch(false);}
        sameSurface=sameSurface&&image->surface==surface;
        RECT moved{};GetWindowRect(image->hwnd,&moved);expect(moved.left+image->hostPad==static_cast<int>(DragImageOrigin(-30000+299%101,image->grabX,image->scale))&&moved.top+image->hostPad==static_cast<int>(DragImageOrigin(-30000+299%83,image->grabY,image->scale)),"Moving host lost its exact physical grab offset");
        expect((GetWindowLongPtrW(image->hwnd,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0,"Moving host lost topmost style");
        auto controller=image->lift.TryGetAnimationController(L"Scale");expect(bool(controller)==NativeMotion(app.model),"Host movement changed the retained lift animation policy");
    }
    double cold=creation.front();std::sort(creation.begin()+1,creation.end());JsonObject row;
    Put(row,L"count",count);Put(row,L"layout",std::wstring(layout));Put(row,L"sourcePreparationMs",prepareMs);Put(row,L"coldCaptureMs",cold);Put(row,L"warmCaptureMedianMs",creation[3]);
    row.Insert(L"unpreparedSource",unprepared);Put(row,L"legacySource",legacySource);
    Put(row,L"stationaryPerCallMs",stationaryMs/1800);Put(row,L"movingPerCallMs",movementMs/1800);Put(row,L"legacyPositionReplayPerCallMs",legacyMovementMs/1800);Put(row,L"maximumMovingCallMs",maximumMoveMs);
    Put(row,L"sameSurfaceAcrossMoves",sameSurface);Put(row,L"surfaceBytes",double(raster.x)*raster.y*4);Put(row,L"surfaceWidth",raster.x);Put(row,L"surfaceHeight",raster.y);
    Put(row,L"hostWidth",hostWidth);Put(row,L"hostHeight",hostHeight);Put(row,L"density",density);Put(row,L"shadowMaskCacheBytes",double(app.graphics.panelShadowMaskBytes));Put(row,L"shadowMaskCacheEntries",double(app.graphics.panelShadowMasks.size()));
    Put(row,L"gdiDelta",double(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS))-gdiBefore);Put(row,L"userDelta",double(GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS))-userBefore);
    row.Insert(L"phases",phases);
    expect(sameSurface,"Pointer movement recreated the captured content surface");timings.Append(row);
}
// Inspect the actual source at the injected OLE-loop boundary, before terminal
// cleanup performs its required restore repaint. No physical OLE or files.
{
    Board scene;scene.id=L"owned-handoff-perf";scene.pageId=L"handoff-page";scene.pages={scene.pageId};scene.gridColumns=8;scene.gridRows=6;scene.stepX=96;scene.stepY=96;
    Tile folder;folder.key=L"folder:handoff";folder.folder=L"handoff";folder.name=L"Owned handoff";scene.tiles={folder};scene.positions[folder.key]={0,0,2,2};app.model.boards={scene};
    Window source(app,scene.id);source.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Owned handoff cache",WS_POPUP,-30000,-30000,800,600,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    struct Owner{Window &w;~Owner(){w.providerState->alive=false;if(w.hwnd){SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,0);DestroyWindow(w.hwnd);}w.hwnd=nullptr;}} owner{source};
    source.providerState->hwnd=source.hwnd;SetWindowLongPtrW(source.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&source));source.Initialize();ShowWindow(source.hwnd,SW_SHOWNOACTIVATE);source.Draw();
    JsonObject drag;Put(drag,L"board",scene.id);Put(drag,L"page",scene.pageId);Put(drag,L"anchor",folder.key);Put(drag,L"grabX",12);Put(drag,L"grabY",12);JsonArray keys;keys.Append(JsonValue::CreateStringValue(folder.key));drag.Insert(L"keys",keys);
    static Window *active=nullptr;static long long atEntry=0;static bool hidden=false;
    auto loop=+[](IDataObject*,IDropSource*,DWORD,DWORD *effect)->HRESULT{atEntry=active->rootRedraws;hidden=active->DragSourceHidden(L"folder:handoff");*effect=0;return DRAGDROP_S_CANCEL;};
    auto pointer=+[](LPPOINT p)->BOOL{*p={-30000,-30000};return TRUE;};auto unavailable=+[](LPPOINT)->BOOL{SetLastError(ERROR_ACCESS_DENIED);return FALSE;};
    auto reentrant=+[](LPPOINT p)->BOOL{active->desktopStamp.valid=false;active->Draw();*p={-30000,-30000};return TRUE;};
    JsonArray handoffs;
    for(int mode:{0,1,2,3,4,5}){
        source.pressLift=std::make_unique<TrialDragImage>(source,drag,POINT{-30000,-30000});source.pressLiftKeys={folder.key};source.desktopStamp.valid=false;source.Draw();
        if(mode==1)++source.iconVersion;
        if(mode==2)source.pressLiftKeys.clear();
        if(mode==3)source.pressLift.reset();
        auto before=source.rootRedraws;active=&source;OleDrag(source,drag,{},loop,mode==4?unavailable:mode==5?reentrant:pointer);active=nullptr;
        JsonObject row;Put(row,L"mode",mode);Put(row,L"repaintsBeforeOle",double(atEntry-before));Put(row,L"restoredRepaints",double(source.rootRedraws-atEntry));handoffs.Append(row);
        std::ofstream(std::filesystem::path(output)/L"drag-handoff-repaints.json")<<to_string(handoffs.Stringify());
        expect(atEntry-before==(mode==5?2:mode||legacySource?1:0),"Prepared-source handoff repaint did not obey cache invalidation");
        expect(hidden==(mode!=4)&&!source.dragging&&source.dragKeys.empty()&&source.rootRedraws>atEntry,"Source handoff skipped hide or terminal restore");
    }
    std::ofstream(std::filesystem::path(output)/L"drag-handoff-repaints.json")<<to_string(handoffs.Stringify());
}
JsonObject performance;performance.Insert(L"samples",timings);Put(performance,L"scope",std::wstring(L"O2 owned windows, six captures/case and 1800 moves/case; not physical mouse latency or GPU frame presentation"));
std::ofstream(std::filesystem::path(output)/L"drag-performance.json")<<to_string(performance.Stringify());
