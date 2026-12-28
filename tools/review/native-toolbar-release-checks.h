#pragma once
// Offscreen HWNDs and owned snapshots only. No AppBar registration, desktop
// transport, foreground activation or user configuration is used here.
struct ToolbarReleaseProbe {
    NativeShell *shell=nullptr;
    bool armed=false,entered=false,protectedUpdate=true;
    int positions=0;
    static LRESULT CALLBACK Proc(HWND window,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR context){
        auto &probe=*reinterpret_cast<ToolbarReleaseProbe*>(context);
        if(message==WM_WINDOWPOSCHANGING){
            auto position=reinterpret_cast<WINDOWPOS*>(l);
            position->flags=(position->flags&~SWP_SHOWWINDOW)|SWP_NOACTIVATE|SWP_NOZORDER;
            if(probe.armed){
                ++probe.positions;probe.protectedUpdate&=NativeRenderScope::busy;
                if(!probe.entered){probe.entered=true;probe.shell->RefreshGeometry();}
            }
        }
        return DefSubclassProc(window,message,w,l);
    }
};
inline int CheckToolbarRelease(App &app){
    int checks=0;auto expect=[&](bool ok,char const *why){if(!ok)throw std::runtime_error(why);++checks;};
    auto foreground=GetForegroundWindow();
    for(float scale:{1.f,2.f})for(int distance:{1,2,3,4})for(bool commit:{false,true}){
        ToolbarReleaseProbe probe;NativeShell shell(app,false);probe.shell=&shell;
        auto data=JsonObject::Parse(LR"({"preview":true,"reorderToolbar":true,"focused":{},"flyouts":{"enabled":false},"toolbarSettings":{"position":"Top","hideMode":"Never","itemSize":16,"padding":8},"dockSettings":{},"dock":{"left":[],"center":[],"right":[]},"toolbar":{"left":[{"id":"user","label":"User"}],"center":[{"id":"clock","label":"12:10"}],"right":[{"id":"tray:one","type":"Tray","module":"tray","label":"Tray 1"},{"id":"tray:two","type":"Tray","module":"tray","label":"Tray 2"},{"id":"tray","module":"tray","nativeModule":"magic.tray","label":"Tray"},{"id":"audio","nativeModule":"magic.audio","label":"0%"},{"id":"keyboard","nativeModule":"magic.keyboard","label":"ENG"},{"id":"bluetooth","label":"Bluetooth"}]},"monitors":[]})");
        const bool movingTray=distance>=3;
        if(movingTray){
            auto toolbar=data.GetNamedObject(L"toolbar");
            auto right=toolbar.GetNamedArray(L"right"),origin=toolbar.GetNamedArray(distance==4?L"left":L"center");
            for(int i=0;i<3;++i){origin.Append(right.GetAt(0));right.RemoveAt(0);}
        }
        DWORD foregroundPid=0;GetWindowThreadProcessId(foreground,&foregroundPid);Put(data,L"hostPid",static_cast<double>(foregroundPid));
        for(int n=0;n<2;++n){
            std::wstring id=n?L"second":L"first";
            auto screen=JsonObject::Parse(LR"({"toolbar":true,"dock":false,"primary":false,"scale":1,"rect":{"left":-30000,"top":-30000,"right":-29000,"bottom":-29500}})");
            Put(screen,L"id",id);Put(screen,L"scale",n?3.f-scale:scale);data.GetNamedArray(L"monitors").Append(screen);
            auto bar=std::make_unique<NativeBar>(app,shell,id,false);
            bar->hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Owned toolbar release",WS_POPUP,-30000,-30000,1000,32,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            if(!bar->hwnd)throw_last_error();SetWindowLongPtrW(bar->hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(bar.get()));
            SetWindowSubclass(bar->hwnd,ToolbarReleaseProbe::Proc,1,reinterpret_cast<DWORD_PTR>(&probe));
            auto compositor=app.graphics.compositor;bar->toolbarRoot=compositor.CreateContainerVisual();bar->toolbarLayer=compositor.CreateContainerVisual();bar->visual=compositor.CreateSpriteVisual();
            bar->toolbarRoot.Children().InsertAtBottom(bar->visual);bar->toolbarRoot.Children().InsertAtTop(bar->toolbarLayer);
            bar->readyNotified=true;shell.bars.emplace(id+L":toolbar",std::move(bar));
        }
        shell.Update(data);auto &bar=*shell.bars.at(L"first:toolbar");
        auto rect=[&](std::wstring const &id){
            auto row=std::find_if(bar.rows.begin(),bar.rows.end(),[&](auto const &r){return r.id==id;});
            if(row==bar.rows.end())throw std::runtime_error("Missing toolbar release fixture item");
            return row->rect;
        };
        auto center=[&](std::wstring const &id){auto r=rect(id);return (r.left+r.right)/2;};
        auto trayInOrder=[](NativeBar const &view,bool ghost){
            std::vector<std::pair<float,std::wstring>> visible;
            for(auto const &row:view.rows){
                if((row.control==L"drag-ghost")!=ghost)continue;
                if(row.id==L"tray:one"||row.id==L"tray:two"||row.id==L"tray")visible.emplace_back(row.rect.left,row.id);
            }
            std::sort(visible.begin(),visible.end());
            return visible.size()==3&&visible[0].second==L"tray:one"&&visible[1].second==L"tray:two"&&visible[2].second==L"tray";
        };
        const float keyboard=center(L"keyboard");
        float source=movingTray?center(L"tray"):keyboard;
        float destination=movingTray?keyboard-7:center(distance==1?L"audio":L"tray:parent")-7;
        bar.downId=movingTray?L"tray":L"keyboard";
        bar.downPoint={static_cast<LONG>(source*scale),16};
        bar.ToolbarDrag(source,16);
        bar.ToolbarDrag(destination,16);
        expect(bar.barDrag&&bar.dragOrder!=bar.dragOriginalOrder,"Pointer did not cross the expected toolbar slot");
        if(distance==2){
            auto nextToTray=[&](bool after){
                auto tray=std::find(bar.dragOrder.begin(),bar.dragOrder.end(),L"tray");
                if(tray==bar.dragOrder.end())return false;
                return after?(tray+1!=bar.dragOrder.end()&&tray[1]==L"keyboard"):
                    (tray!=bar.dragOrder.begin()&&tray[-1]==L"keyboard");
            };
            expect(nextToTray(false),"Dragged module did not reach the left side of the tray");
            auto box=rect(L"tray:parent");
            bar.ToolbarDrag(box.right+2,16);
            expect(nextToTray(true),"The visible right shoulder did not accept the module after reflow");
            bar.ToolbarDrag(box.right+2,16);
            expect(nextToTray(true),"An unmoved pointer switched the chosen tray gap");
            box=rect(L"tray:parent");
            bar.ToolbarDrag(box.left-2,16);
            expect(nextToTray(false),"The visible left shoulder did not accept the module after reflow");
        }
        if(movingTray){
            auto adjacent=[&](std::wstring const &first,std::wstring const &second){
                auto a=std::find(bar.dragOrder.begin(),bar.dragOrder.end(),first);
                auto b=std::find(bar.dragOrder.begin(),bar.dragOrder.end(),second);
                return a!=bar.dragOrder.end()&&b!=bar.dragOrder.end()&&a+1==b;
            };
            auto inRight=[&]{
                auto boundary=std::find(bar.dragOrder.begin(),bar.dragOrder.end(),L"@boundary:right");
                auto tray=std::find(bar.dragOrder.begin(),bar.dragOrder.end(),L"tray");
                return tray!=bar.dragOrder.end()&&boundary<tray;
            };
            expect(inRight()&&adjacent(L"tray",L"keyboard"),"A tray arriving from the middle jumped to the right of the input method");
            expect(trayInOrder(bar,false)&&trayInOrder(bar,true),"Tray preview or drag ghost mirrored the saved icons and chevron");
            auto before=bar.dragOrder;
            bar.ToolbarDrag(destination,16);
            expect(bar.dragOrder==before,"Stationary cursor flipped after the right-aligned section reflowed");
            bar.ToolbarDrag(keyboard+7,16);
            expect(inRight()&&adjacent(L"keyboard",L"tray"),"Crossing the input method did not move the tray to its right");
            bar.ToolbarDrag(destination,16);
            expect(bar.dragOrder==before,"Reversing the pointer did not return to the same insertion gap");
            bar.ToolbarDrag(18,16);
            expect(std::find(bar.dragOrder.begin(),bar.dragOrder.end(),L"tray")<
                   std::find(bar.dragOrder.begin(),bar.dragOrder.end(),L"@boundary:left"),"Tray missed the left section");
            expect(trayInOrder(bar,false)&&trayInOrder(bar,true),"Tray mirrored while crossing back to the left");
            bar.ToolbarDrag(destination,16);
            expect(bar.dragOrder==before,"Tray did not return to its right-section slot");
        }
        checks+=CheckPopupNavigation(bar);
        auto wanted=bar.dragOrder,original=bar.dragOriginalOrder;shell.PreviewToolbarOrder(bar,wanted);
        if(movingTray)expect(trayInOrder(*shell.bars.at(L"second:toolbar"),false),"The other monitor mirrored the provisional tray");
        probe.armed=true;
        NativeBar::Proc(bar.hwnd,commit?WM_LBUTTONUP:WM_CAPTURECHANGED,0,MAKELPARAM(static_cast<int>(destination*scale),16));
        probe.armed=false;
        expect(!NativeRenderScope::busy,"Toolbar release did not restore the render dispatcher");
        expect(probe.positions>=2,"Release did not reposition both owned monitor bars");
        expect(probe.protectedUpdate,"Toolbar release exposed a partial snapshot to nested geometry messages");
        expect(shell.geometryDeferred,"Nested geometry was applied inside toolbar release");
        expect(!bar.barDrag&&bar.downId.empty()&&shell.provisionalOrder.empty(),"Toolbar release retained gesture state");
        expect(commit?(!shell.pendingOrders.empty()&&shell.pendingOrders.back().items==wanted):shell.pendingOrders.empty(),"Toolbar commit/cancel saved the wrong order");
        shell.RefreshGeometry();expect(!shell.geometryDeferred,"Deferred geometry did not finish after release");
        for(auto const &[key,other]:shell.bars){
            expect(trayInOrder(*other,false),"Release changed tray icon order");
            checks+=CheckPopupNavigation(*other);
            other->Draw();expect(other->surface&&other->surfaceBytes>0,"Toolbar did not repaint after release");
            expect(other->rows.size()==other->entries.size(),"Toolbar rows lost alignment after release");
            expect(std::none_of(other->rows.begin(),other->rows.end(),[](auto const &r){return r.control==L"drag-ghost";}),"Toolbar retained a release ghost");
            auto right=other->data.GetNamedObject(L"toolbar").GetNamedArray(L"right");std::vector<std::wstring> ids;
            for(auto const &v:right){auto e=v.GetObject();if(Str(e,L"type")!=L"Tray")ids.push_back(Str(e,L"id"));}
            auto expected=commit?wanted:original;auto begin=std::find(expected.begin(),expected.end(),L"@boundary:right");
            expect(ids==std::vector<std::wstring>(begin+1,expected.end()),"Monitor bars disagree on committed/cancelled order");
            expect(!IsWindowVisible(other->hwnd)&&!other->reserved,"Owned toolbar test affected the real desktop");
        }
        if(commit&&movingTray){
            auto saved=JsonObject::Parse(data.Stringify()),toolbar=saved.GetNamedObject(L"toolbar");
            auto origin=toolbar.GetNamedArray(distance==4?L"left":L"center"),right=toolbar.GetNamedArray(L"right");
            // The managed presenter publishes the pinned apps in their configured order, followed by the chevron.
            for(unsigned i=0;i<3;++i){right.InsertAt(1+i,origin.GetAt(1));origin.RemoveAt(1);}
            JsonObject receipt;Put(receipt,L"token",shell.pendingOrders.back().token);Put(receipt,L"ok",true);Put(receipt,L"revision",1.);
            JsonArray receipts;receipts.Append(receipt);saved.Insert(L"orderReceipts",receipts);Put(saved,L"configurationRevision",1.);
            shell.Update(saved);expect(shell.pendingOrders.empty(),"Authoritative toolbar receipt was not consumed");
            for(auto const &[key,other]:shell.bars)expect(trayInOrder(*other,false),"Publishing saved toolbar order flipped the tray");
        }
    }
    expect(GetForegroundWindow()==foreground,"Owned toolbar test changed foreground");return checks;
}
