#pragma once
// Hidden owned windows, synthetic commands, no real tray provider or desktop.
inline int CheckTrayMotion(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject{};app.model.saverKnown=true;app.model.saverActive=false;
    app.relay=CreateWindowExW(0,L"STATIC",L"Owned tray test relay",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    int checks=0;size_t peak=0;JsonArray contracts;
    auto check=[&](bool pass,char const *why){if(!pass){std::ofstream f(std::filesystem::path(output)/L"failure.txt");f<<checks<<" "<<why;throw std::runtime_error(why);}++checks;};
    auto fixture=[](int count){JsonObject data;JsonArray rows;for(int i=0;i<count;++i){JsonObject r;Put(r,L"id",L"tray:"+std::to_wstring(i));Put(r,L"label",L"Owned app "+std::to_wstring(i));Put(r,L"control",std::wstring(L"tray"));r.Insert(L"active",JsonValue::CreateBooleanValue(i%2==0));rows.Append(r);}data.Insert(L"rows",rows);return data;};
    for(float dpi:{96.f,144.f,192.f})for(bool list:{false,true})for(bool saver:{false,true}){
        app.model.saverActive=saver;app.model.preferences=JsonObject::Parse(LR"({"windowAnimations":true})");
        NativePopup p(app);p.kind=L"@magic/system-tray";p.token=L"owned";p.trayList=list;p.width=list?184.f:330.f;p.height=list?340.f:238.f;p.dpi=dpi;p.visible=true;p.measurement=true;p.packet=JsonObject{};p.packet.Insert(L"data",fixture(11));p.packet.Insert(L"payload",JsonObject{});
        p.hwnd=CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned hidden tray",WS_POPUP,-30000,-30000,static_cast<int>(p.width*dpi/96),static_cast<int>(p.height*dpi/96),nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);SetWindowLongPtrW(p.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&p));
        p.popupRoot=app.graphics.compositor.CreateContainerVisual();p.visual=app.graphics.compositor.CreateSpriteVisual();p.popupRoot.Children().InsertAtTop(p.visual);p.BuildRows();p.Draw();
        auto point=[&](int i){
            auto r=p.rows[i].rect;
            // A clipped last row still has a visible clickable portion.
            float top=std::max(r.top,p.appearanceTop),bottom=std::min(r.bottom,p.appearanceTop+p.appearanceView);
            return float2{(r.left+r.right)/2,(top+bottom)/2};
        };
        auto press=[&](int i){auto pt=point(i);p.pressedTray=i;p.trayPress={static_cast<LONG>(pt.x*dpi/96),static_cast<LONG>(pt.y*dpi/96)};};
        auto pointer=[&](UINT message,int i){auto pt=point(i);NativePopup::Proc(p.hwnd,message,message==WM_MOUSEMOVE?MK_LBUTTON:0,MAKELPARAM(static_cast<int>(pt.x*dpi/96),static_cast<int>(pt.y*dpi/96)));};
        auto move=[&](int i){pointer(WM_MOUSEMOVE,i);};
        press(0);move(1);p.Draw();check(p.trayDrag&&p.trayDrag->to==1,"Tray forward move missing");check(p.trayDrag->order[0]==1&&p.trayDrag->order[1]==0,"Neighbour did not make room");
        check(bool(p.trayDrag->layer)==!saver,"Energy saver must skip avoidance surfaces");peak=std::max(peak,p.trayDrag->bytes);
        if(p.trayDrag->layer)check(bool(p.trayDrag->items[1].visual.TryGetAnimationController(L"Offset")),"Neighbour movement is not a compositor animation");
        move(0);check(p.trayDrag->order[0]==0&&p.trayDrag->order[1]==1,"Two-item reverse drag stuck");
        move(7);check(p.trayDrag->order[7]==0&&p.trayDrag->order[6]==7,"Cross-row insertion incorrect");
        auto draws=p.redraws;for(int i=0;i<40;++i){auto pt=point(7);p.MoveTrayDrag(pt.x+(i%2),pt.y);}check(p.redraws==draws,"Pointer move redraws entire popup synchronously");
        JsonObject update;Put(update,L"token",p.token);auto same=fixture(11);same.GetNamedArray(L"rows").GetAt(0).GetObject().Insert(L"label",::Text(L"Updated tooltip"));update.Insert(L"data",same);p.Update(update);check(p.trayDrag&&p.trayDrag->moving&&p.trayDrag->deferred,"Tooltip update cancelled drag");
        auto id=app.nextId;p.EndTrayDrag(true);check(p.trayDrag->awaiting&&app.nextId==id+1,"Release must submit one reorder only");
        auto request=p.trayDrag->Result();check(Str(request,L"id")==L"tray:0"&&Str(request,L"destination")==L"tray:7"&&Bool(request,L"after"),"Commit differs from insertion preview");
        Put(update,L"token",L"expired");p.Update(update);check(p.trayDrag->awaiting,"Expired popup update changed feedback");Put(update,L"token",p.token);
        Put(same,L"trayReorderReceipt",L"older-gesture");p.Update(update);check(p.trayDrag->awaiting,"Old reorder receipt released this gesture");
        JsonArray ordered;auto original=same.GetNamedArray(L"rows");for(int i:p.trayDrag->order)ordered.Append(original.GetAt(i));same.Insert(L"rows",ordered);Put(same,L"trayReorderReceipt",p.trayDrag->receipt);update.Insert(L"data",same);p.Update(update);
        if(p.trayDrag){check(!p.trayDrag->awaiting,"Matching receipt not accepted");p.trayDrag->finishAt=0;p.FinishTrayFeedback();}
        check(!p.trayDrag&&p.rows[7].id==L"tray:0","Saved order missing after feedback");check(p.rows[7].active,"Reorder changed pin state");
        // Cancellation must not post a command; resources and capture state end.
        for(int scenario=0;scenario<5;++scenario){press(0);move(3);id=app.nextId;
            if(scenario==0)NativePopup::Proc(p.hwnd,WM_KEYDOWN,VK_ESCAPE,0);
            else if(scenario==1)NativePopup::Proc(p.hwnd,WM_CAPTURECHANGED,0,0);
            else if(scenario==2){p.MoveTrayDrag(-40,-40);p.EndTrayDrag(true);}
            else if(scenario==3)NativePopup::Proc(p.hwnd,WM_CANCELMODE,0,0);
            else pointer(WM_RBUTTONUP,3);
            check(app.nextId==id&&p.trayDrag&&!p.trayDrag->moving&&!p.trayDrag->awaiting,"Cancelled drag sent a command");
            p.trayDrag->finishAt=0;p.FinishTrayFeedback();check(!p.trayDrag&&p.pressedTray<0,"Cancelled gesture leaked resources");
        }
        press(0);move(2);update.Insert(L"data",fixture(10));p.Update(update);check(!p.trayDrag&&p.TrayCount()==10&&p.pressedTray<0,"Removed app retained stale drag target");
        press(0);move(3);p.EndTrayDrag(true);p.trayDrag->deadline=0;p.trayDrag->finishAt=0;p.FinishTrayFeedback();check(!p.trayDrag&&p.rows[0].id==L"tray:0","Missing acknowledgement did not roll back");
        press(0);move(3);pointer(WM_LBUTTONUP,3);auto rejected=fixture(10);Put(rejected,L"trayReorderReceipt",p.trayDrag->receipt);update.Insert(L"data",rejected);p.Update(update);if(p.trayDrag){p.trayDrag->finishAt=0;p.FinishTrayFeedback();}check(!p.trayDrag&&p.rows[0].id==L"tray:0","Rejected save did not restore actual order");
        // A sub-threshold move stays a click, while dragging must never turn
        // release into opening an application or toggling its pin.
        press(0);auto start=point(0);NativePopup::Proc(p.hwnd,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(static_cast<int>(start.x*dpi/96)+1,static_cast<int>(start.y*dpi/96)));check(!p.trayDrag&&!p.trayDragging,"Click-sized movement became a reorder");
        id=app.nextId;pointer(WM_LBUTTONUP,0);check(app.nextId==id+1,"Ordinary tray click stopped working");
        auto pin=NativePanelLayout::TrayPin(p.rows[0].rect,p.trayList);float px=(pin.left+pin.right)/2,py=(pin.top+pin.bottom)/2;p.pressedTray=0;p.trayPress={static_cast<LONG>(px*dpi/96),static_cast<LONG>(py*dpi/96)};id=app.nextId;NativePopup::Proc(p.hwnd,WM_LBUTTONUP,0,MAKELPARAM(p.trayPress.x,p.trayPress.y));check(app.nextId==id+1&&!p.trayDrag,"Pin click was swallowed by drag feedback");
        if(!saver){press(0);move(2);app.model.saverActive=true;p.Draw();check(!p.trayDrag->layer&&!p.trayDrag->bytes,"Live energy saver switch retained drag surfaces");p.EndTrayDrag(false);p.trayDrag->finishAt=0;p.FinishTrayFeedback();app.model.saverActive=false;}
        press(0);move(2);p.Hide(false);check(!p.trayDrag&&!p.surface&&p.surfaceBytes==0,"Hidden tray retained temporary surfaces");
    }
    app.model.saverActive=false;
    for(int count:{2,7,11})for(int from=0;from<count;++from)for(int to=0;to<count;++to){
        NativeTrayDrag d;d.from=from;d.to=to;for(int i=0;i<count;++i){PopupRow r;r.id=L"tray:"+std::to_wstring(i);d.original.push_back(r);}d.order=NativeTrayOrder::Build(count,from,to);
        JsonObject record=d.Result();JsonArray original,expected;for(auto const&r:d.original)original.Append(::Text(r.id));for(int i:d.order)expected.Append(::Text(d.original[i].id));record.Insert(L"original",original);record.Insert(L"preview",expected);contracts.Append(record);
    }
    NativeShell shell(app,false);NativeBar bar(app,shell,L"owned",false);bar.hwnd=CreateWindowExW(0,L"STATIC",L"Owned hidden toolbar",WS_POPUP,-30000,-30000,100,30,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    bar.data=JsonObject::Parse(LR"({"reorderToolbar":true})");PopupRow row;row.id=L"tray:blocked";bar.rows.push_back(row);bar.entries.push_back(JsonObject::Parse(LR"({"type":"Tray","module":"tray-root"})"));bar.downId=row.id;bar.down=0;
    check(!bar.MoveToolbarDrag(80,10)&&!bar.barDrag&&bar.downId.empty()&&bar.pointerCancelled,"Toolbar tray icon started a module drag");
    auto json=to_string(contracts.Stringify());std::ofstream(std::filesystem::path(output)/L"order-contract.json")<<json;
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<"{\"allPass\":true,\"checks\":"<<checks<<",\"crossLanguageCases\":"<<contracts.Size()<<",\"peakTemporarySurfaceBytes\":"<<peak<<",\"scope\":\"Hidden native windows and synthetic tray data; no live tray, persistence or desktop acceptance\"}";
    return 0;
}
