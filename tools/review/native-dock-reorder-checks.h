#pragma once
// Exercise grab, crossing a neighbour, provisional projection and release on an
// owned, hidden window. The shell fixture has no desktop surfaces or transport.
inline int CheckDockReorder(App &app)
{
    int checks=0;
    auto expect=[&](bool ok,char const *why){if(!ok)throw std::runtime_error(why);++checks;};
    auto foreground=GetForegroundWindow();
    NativeShell shell(app,false);
    for(int scenario=0;scenario<9;scenario++){
        bool crossing=scenario>=6,fromRunning=scenario!=7;
        bool commit=crossing?scenario<8:scenario%2!=0,nested=!crossing&&scenario>=2,touch=!crossing&&scenario>=4;
        NativeBar dock(app,shell,L"owned",true);
        dock.data=JsonObject::Parse(LR"({"reorderDock":true,"monitors":[],"focused":{},"toolbar":{"left":[],"center":[],"right":[]},"dock":{"left":[],"center":[{"id":"a","key":"a","type":"AppOrFile","pinned":true,"windows":[]},{"id":"b","key":"b","type":"AppOrFile","pinned":true,"windows":[]},{"id":"c","key":"c","type":"AppOrFile","pinned":true,"windows":[]}],"right":[]}})");
        if(crossing){
            auto apps=dock.data.GetNamedObject(L"dock").GetNamedArray(L"center");
            auto first=apps.GetObjectAt(0),running=apps.GetObjectAt(1);
            first.Insert(L"pinned",JsonValue::CreateBooleanValue(!fromRunning));
            first.GetNamedArray(L"windows").Append(JsonObject{});
            running.Insert(L"pinned",JsonValue::CreateBooleanValue(false));
            running.GetNamedArray(L"windows").Append(JsonObject{});
        }
        shell.authoritative=dock.data;
        dock.settings=JsonObject::Parse(LR"({"position":"Bottom"})");dock.primary=true;dock.width=240;dock.height=56;dock.dpi=96;dock.iconSize=40;dock.padding=dock.gap=8;
        dock.hwnd=CreateWindowExW(0,L"STATIC",L"Owned reorder fixture",WS_POPUP,-30000,-30000,240,56,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!dock.hwnd)throw_last_error();
        SetWindowLongPtrW(dock.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&dock));
        DWORD foregroundPid=0;GetWindowThreadProcessId(foreground,&foregroundPid);
        Put(dock.data,L"hostPid",static_cast<double>(foregroundPid));
        auto compositor=app.graphics.compositor;
        dock.toolbarRoot=compositor.CreateContainerVisual();dock.toolbarLayer=compositor.CreateContainerVisual();dock.visual=compositor.CreateSpriteVisual();
        dock.toolbarRoot.Children().InsertAtBottom(dock.visual);dock.toolbarRoot.Children().InsertAtTop(dock.toolbarLayer);
        dock.visible=true;dock.edge=false;dock.Layout();dock.Draw();
        auto center=[&](std::wstring const &id){auto r=std::find_if(dock.rows.begin(),dock.rows.end(),[&](auto const &row){return row.id==id;});if(r==dock.rows.end())throw std::runtime_error("Dock lost fixture item");return (r->rect.left+r->rect.right)/2;};
        float a=center(L"a"),b=center(L"b"),c=center(L"c");
        if(crossing)b=c=fromRunning?c:b;
        dock.DockPointer(a,20);
        for(int frame=0;frame<30;++frame)dock.AdvanceDockHover(.016f);
        auto const &original=dock.toolbarVisuals.at(L"a");
        float magnified=original.hoverLayer.Scale().x;
        float2 offset=original.hoverOffset.target;
        dock.downId=L"a";dock.downPoint={static_cast<LONG>(a),20};dock.Draw();
        dock.ToolbarDrag(a,20);expect(dock.barDrag&&dock.dockReorderHoverBlocked,"Dock grab failed");
        auto const &grab=dock.toolbarVisuals.at(L"@drag:a");
        expect(grab.hoverLayer.Scale().x==magnified&&std::hypot(grab.hoverOffset.target.x-offset.x,
            grab.hoverOffset.target.y-offset.y)<.01f,"Long press snapped away from the displayed Dock pose");
        if(magnified>1.05f){
            dock.AdvanceDockHover(.052f);
            expect(grab.hoverLayer.Scale().x>1&&grab.hoverLayer.Scale().x<magnified&&
                grab.pressLayer.TryGetAnimationController(L"Offset"),"Long press skipped its intermediate size or released its press offset abruptly");
        }
        if(touch){dock.pointerId=77;dock.pointerKind=PT_TOUCH;dock.pointerDownAt=GetTickCount64()-1000;}
        auto contact=[&](float x){POINT point{static_cast<LONG>(x),20};ClientToScreen(dock.hwnd,&point);return NativeBar::PointerContact{PT_TOUCH,point};};
        auto move=[&](float x){
            if(touch)NativeBar::HandleMessage(dock.hwnd,WM_POINTERUPDATE,77,0,contact(x));
            else NativeBar::Proc(dock.hwnd,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(static_cast<int>(x),20));
        };
        if(nested){
            {NativeRenderScope frame(app.relay);for(int i=0;i<64;++i)move(b);
             expect(dock.dragOrder==dock.dragOriginalOrder,"Crossing neighbour replaced rows during an active Composition frame");}
            move(b); // Subsequent input drains the captured move in sequence.
        }else move(b);
        if(crossing)expect(dock.dragDockPin&&dock.dragDockPin->id==L"a"&&dock.dragDockPin->pinned==fromRunning,
            "Crossing the visible Dock divider did not change the pending app pin");
        else expect(dock.dragOrder!=dock.dragOriginalOrder,"Crossing neighbour did not change order");
        move(c);
        checks+=CheckPopupNavigation(dock);
        auto ghost=dock.toolbarVisuals.find(L"@drag:a");
        expect(ghost!=dock.toolbarVisuals.end()&&ghost->second.group,"Drag visual missing after crossing a neighbour");
        // A compositor call can dispatch input between reserving the visual slot
        // and attaching its group. Continuing over the same target must be safe.
        auto group=std::exchange(ghost->second.group,nullptr);
        move(c+1);
        ghost->second.group=std::move(group);
        shell.PreviewToolbarOrder(dock,dock.dragOrder);
        auto desired=dock.dragOrder;
        auto finish=[&]{
            if(touch)NativeBar::HandleMessage(dock.hwnd,commit?WM_POINTERUP:WM_POINTERCAPTURECHANGED,77,0,contact(c));
            else NativeBar::Proc(dock.hwnd,commit?WM_LBUTTONUP:WM_CAPTURECHANGED,0,MAKELPARAM(static_cast<int>(c),20));
        };
        if(nested){
            {NativeRenderScope frame(app.relay);finish();expect(dock.barDrag,"Nested release or capture loss invalidated active frame");}
            move(c);
        }else finish();
        expect(!dock.barDrag&&shell.provisionalOrder.empty(),"Release retained a drag");
        if(auto outgoing=dock.toolbarVisuals.find(L"@drag:a");outgoing!=dock.toolbarVisuals.end()){
            for(int frame=0;frame<60;++frame)dock.AdvanceDockHover(.016f);
            expect(outgoing->second.hoverLayer.Scale().x==1&&outgoing->second.hoverOffset.target==float2{},
                "An early drop froze the enlarged drag visual during landing");
        }
        expect(commit?(!shell.pendingOrders.empty()&&shell.pendingOrders.back().items==desired):shell.pendingOrders.empty(),"Order commit/cancel mismatch");
        if(crossing&&commit){
            auto const &pin=shell.pendingOrders.back().pin;
            expect(pin&&pin->id==L"a"&&pin->pinned==fromRunning,"Dropping across the divider did not commit the app's pin state");
        }
        if(crossing)expect(!dock.dragDockPin&&!dock.dragDockBoundary,"An ended drag retained its pin preview");
        expect(dock.rows.size()==dock.entries.size(),"Reordered row and entry counts differ");
        checks+=CheckPopupNavigation(dock);
        shell.pendingOrders.clear();
    }
    expect(NativeDockGroups::PinSide(30,50,false)&&!NativeDockGroups::PinSide(70,50,true)&&
        NativeDockGroups::PinSide(51,50,true)&&!NativeDockGroups::PinSide(49,50,false),
        "Crossing the running separator lost its pin side or jitter tolerance");
    auto current=JsonObject::Parse(LR"({"left":[],"center":[
        {"id":"a","key":"a","type":"AppOrFile","pinned":true,"windows":[]},
        {"id":"b","key":"b","type":"AppOrFile","pinned":false,"windows":[{}]}
    ],"right":[]})");
    auto order=std::vector<std::wstring>{L"@boundary:left",L"b",L"a",L"@boundary:right"};
    auto pinned=NativeShell::ToolbarOrderModel(current,order,NativeDockGroups::PinChange{L"b",true});
    auto visible=NativeDockGroups::Project(pinned,JsonObject{},L"owned",true,true);
    auto entries=visible.GetNamedArray(L"center");
    expect(entries.Size()==2&&Str(entries.GetObjectAt(0),L"id")==L"b"&&Bool(entries.GetObjectAt(0),L"pinned")&&
        !Bool(current.GetNamedArray(L"center").GetObjectAt(1),L"pinned"),"A running app did not preview pinning without mutating its saved projection");
    auto unpinned=NativeShell::ToolbarOrderModel(current,order,NativeDockGroups::PinChange{L"a",false});
    visible=NativeDockGroups::Project(unpinned,JsonObject{},L"owned",true,true);
    entries=visible.GetNamedArray(L"center");
    expect(entries.Size()==1&&Str(entries.GetObjectAt(0),L"id")==L"b"&&
        Bool(current.GetNamedArray(L"center").GetObjectAt(0),L"pinned"),"Unpinning left a closed item visible or changed the original snapshot");
    expect(GetForegroundWindow()==foreground,"Hidden Dock grabbed foreground");
    return checks;
}
