#pragma once
// Owned HWNDs on an isolated, never-activated desktop. No user input injection.
inline int CheckDockMenus(std::wstring const &output){
    std::filesystem::create_directories(output);int checks=0;bool passed=true;
    auto name=L"MagicDockMenuFixture-"+std::to_wstring(GetCurrentProcessId());
    auto desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);if(!desktop)throw_last_error();
    std::thread run([&]{
        std::ofstream log{std::filesystem::path(output)/L"checks.txt"};
        try{
            check_bool(SetThreadDesktop(desktop));check_hresult(OleInitialize(nullptr));
            struct Apartment{~Apartment(){OleUninitialize();}} apartment;
            auto expect=[&](bool value,char const *message){++checks;if(!value)throw std::runtime_error(message);};
            for(bool inside:{false,true})for(bool recycle:{false,true})for(bool files:{false,true})
                for(DWORD offered:std::array<DWORD,5>{0,DROPEFFECT_MOVE,DROPEFFECT_COPY,DROPEFFECT_LINK,DROPEFFECT_LINK|DROPEFFECT_MOVE|DROPEFFECT_COPY}){
                    DWORD expected=inside&&!recycle&&files?(offered&DROPEFFECT_LINK?DROPEFFECT_LINK:offered&DROPEFFECT_COPY):DROPEFFECT_NONE;
                    expect(NativeDockPinDropEffect(inside,recycle,files,offered)==expected,"Dock pin accepted a move, recycle target, or unsupported drop");
                }
            auto pump=[](){MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}};
            auto rows=[](int count){JsonArray values;for(int i=0;i<count;i++){JsonObject row;Put(row,L"id",L"row-"+std::to_wstring(i));Put(row,L"label",L"Owned folder "+std::to_wstring(i));values.Append(row);}return values;};
            App app;app.model.synthetic=true;app.model.desktopRuntime=true;app.model.saverKnown=app.model.saverActive=true;app.graphics.Start();
            auto &menus=Menus(app);int dismissed=0;
            MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromPoint({100,100},MONITOR_DEFAULTTONEAREST),&monitor);auto work=monitor.rcWork;
            POINT anchor{(work.left+work.right)/2,work.bottom-100};
            auto begin=[&](){menus.Begin(anchor,L"toolbar",[](size_t,std::wstring const&){},[&](){++dismissed;});menus.rootAlignX=L"Center";menus.rootAlignY=L"End";menus.barSide=L"Bottom";menus.barBoundary=anchor.y;menus.Show(0,rows(3));};
            begin();auto &popup=*menus.levels[0].popup;auto handle=popup.hwnd;float scale=popup.dpi/96;
            for(int count:{3,60,5,100,8}){
                menus.ReplaceRoot(rows(count));auto rect=popup.ContentScreenRect();
                expect(rect.bottom<=anchor.y-static_cast<LONG>(std::ceil(6*scale)),"refreshed menu covers Dock");
                expect(rect.top>=work.top&&rect.left>=work.left&&rect.right<=work.right,"refreshed menu exceeds monitor");
                expect(popup.rows.size()==static_cast<size_t>(count),"refresh lost commands");
                for(auto const &row:popup.rows)expect(row.rect.top>=0&&row.rect.bottom<=popup.height&&row.rect.right<=popup.width+.1f,"row clipped after refresh");
                expect(popup.hwnd==handle&&menus.visibleLevels==1&&!popup.dismissing,"refresh replaced menu lifetime");
                expect(!popup.ContextOverflows(),"menu gained scrolling");
            }
            // Pure geometry checks exercise mixed-DPI and negative monitor origins
            // without claiming that this machine has all those physical displays.
            for(float unit:{1.f,1.25f,1.5f,2.f})for(RECT area:{RECT{0,0,2560,1600},RECT{-1600,-200,0,2360}})for(auto side:{L"Bottom",L"Top",L"Left",L"Right"}){
                popup.dpi=96*unit;auto payload=popup.packet.GetNamedObject(L"payload");
                int boundary=std::wstring(side)==L"Bottom"?area.bottom-100:std::wstring(side)==L"Top"?area.top+100:std::wstring(side)==L"Left"?area.left+100:area.right-100;
                Put(payload,L"contextBarSide",std::wstring(side));Put(payload,L"contextBarBoundary",static_cast<double>(boundary));
                Put(payload,L"alignX",std::wstring(side)==L"Left"?std::wstring(L"Start"):std::wstring(side)==L"Right"?std::wstring(L"End"):std::wstring(L"Center"));
                Put(payload,L"alignY",std::wstring(side)==L"Top"?std::wstring(L"Start"):std::wstring(side)==L"Bottom"?std::wstring(L"End"):std::wstring(L"Center"));
                auto reserved=popup.ContextWorkArea(area);POINT point{(area.left+area.right)/2,(area.top+area.bottom)/2};
                if(std::wstring(side)==L"Top"||std::wstring(side)==L"Bottom")point.y=boundary;else point.x=boundary;
                for(int count:{4,75}){
                    popup.Data().Insert(L"rows",rows(count));popup.LayoutContext((reserved.right-reserved.left)/unit-12,(reserved.bottom-reserved.top)/unit-12,280);
                    auto host=popup.ContextBounds(point,reserved);int left=host.left+static_cast<int>(popup.contentX*unit),top=host.top+static_cast<int>(popup.contentY*unit);
                    expect(left>=reserved.left&&left+static_cast<int>(std::ceil(popup.width*unit))<=reserved.right,"horizontal Dock reserve failed");
                    expect(top>=reserved.top&&top+static_cast<int>(std::ceil(popup.height*unit))<=reserved.bottom,"vertical Dock reserve failed");
                    expect(count==4||popup.contextColumns>1,"long menu did not use columns");
                }
            }
            begin();auto root=popup.ContentScreenRect();menus.OutsidePointer({root.left+30,root.top+30});expect(!menus.outsideQueued,"inside root dismissed");
            menus.Show(1,rows(6));auto child=menus.levels[1].popup->ContentScreenRect();menus.OutsidePointer({child.left+30,child.top+30});expect(!menus.outsideQueued,"inside child dismissed");
            int before=dismissed;menus.OutsidePointer({work.left-100,work.top-100});expect(menus.outsideQueued&&menus.visibleLevels==2,"outside click closed in hook");pump();
            expect(menus.visibleLevels==0&&dismissed==before+1,"outside click in another app did not dismiss once");
            expect(!menus.outsideHook&&NativeMenus::outsideOwner!=&menus,"outside observer survived close");
            begin();menus.OutsidePointer({work.left-100,work.top-100});auto oldGeneration=menus.outsideGeneration;begin();pump();
            expect(menus.visibleLevels==1&&menus.outsideGeneration!=oldGeneration,"stale outside event closed new menu");
            // Verify actual hook allocation/release on the private desktop only.
            app.model.synthetic=false;menus.WatchOutside();expect(menus.outsideHook!=nullptr,"private desktop observer could not install");menus.Close(false);
            expect(!menus.outsideHook&&NativeMenus::outsideOwner==nullptr,"observer leaked after explicit close");app.model.synthetic=true;
            // Exercise the real Dock -> menu -> late jump-list refresh wiring,
            // not only the popup layout entry point used above.
            {
                NativeShell shell(app,false);NativeBar dock(app,shell,L"owned-menu",true);
                dock.width=400;dock.height=56;dock.dpi=96;dock.iconSize=40;dock.padding=8;
                dock.full={anchor.x-200,anchor.y,anchor.x+200,anchor.y+56};
                dock.settings=JsonObject::Parse(LR"({"position":"Bottom","hideMode":"Never"})");
                dock.data=JsonObject::Parse(LR"({"dock":{"left":[],"center":[],"right":[]},"focused":{},"dark":false})");dock.Create();
                auto entry=JsonObject::Parse(LR"({"type":"AppOrFile","key":"owned-app","label":"Owned Explorer","windows":[]})");dock.entries.push_back(entry);
                PopupRow row;row.id=row.key=L"owned-app";row.rect={8,8,48,48};row.enabled=true;dock.rows.push_back(row);
                auto &compositor=app.graphics.compositor;
                auto &glyph=dock.toolbarVisuals[row.id];
                glyph.group=compositor.CreateContainerVisual();glyph.hoverLayer=compositor.CreateContainerVisual();
                glyph.group.Children().InsertAtTop(glyph.hoverLayer);dock.toolbarLayer.Children().InsertAtTop(glyph.group);
                app.model.saverActive=false;
                dock.dockMotionEnabled=NativeMotion(app.model);
                dock.DockPointer(28,28);
                for(int frame=0;frame<24;++frame)dock.AdvanceDockHover(.016f);
                float magnified=glyph.hoverLayer.Scale().x;
                expect(!dock.dockMotionEnabled||magnified>1.1f,"Dock setup did not magnify the clicked icon");
                dock.Menu(0);expect(menus.barSide==L"Bottom"&&menus.barBoundary==dock.full.top,"Dock did not pass its reserved edge");
                if(dock.dockMotionEnabled){
                    expect(dock.menuOpen&&glyph.hoverLayer.Scale().x==magnified,"Dock snapped closed when opening a context menu");
                    for(int frame=0;frame<5;++frame)dock.AdvanceDockHover(.016f);
                    float moving=glyph.hoverLayer.Scale().x;
                    expect(moving>1&&moving<magnified,"Dock skipped the intermediate shrink while the menu was open");
                    dock.DockPointer(28,28);
                    expect(!dock.DockHoverTracking(),"Dock re-expanded underneath its context menu");
                }
                auto beforeRefresh=menus.levels[0].popup->ContentScreenRect();entry.Insert(L"jumpRecent",rows(60));dock.Menu(0,true);
                auto after=menus.levels[0].popup->ContentScreenRect();
                expect(after.bottom<=dock.full.top&&after.top<=beforeRefresh.top,"late jump list grew over Dock");
                for(int frame=0;frame<70;++frame)dock.AdvanceDockHover(.016f);
                expect(glyph.hoverLayer.Scale().x==1,"Dock context shrink did not reach the base icon size");
                expect(menus.levels[0].popup->contextColumns>1,"late jump list failed to split");
                menus.OutsidePointer({work.left-100,work.top-100});pump();expect(!dock.menuOpen&&menus.visibleLevels==0,"outside dismissal left Dock menu locked open");
                dock.Close();
            }
            app.model.saverActive=false;
            auto cascades=JsonObject::Parse(LR"fixture({"rows":[
                {"id":"left","label":"Left","control":"submenu","children":[{"id":"left-item","label":"Left child"}]},
                {"id":"right","label":"Right","control":"submenu","children":[{"id":"right-item","label":"Right child"}]}
            ]})fixture").GetNamedArray(L"rows");
            for(auto style:{L"desktop",L"toolbar"}){
                menus.Begin(anchor,style,{},{});
                menus.Show(0,cascades);
                menus.Dispatch(0,L"left");
                auto *outgoing=menus.levels[1].popup.get();
                menus.Dispatch(0,L"right");
                auto &incoming=*menus.levels[1].popup;
                expect(outgoing!=&incoming&&outgoing->visible&&outgoing->dismissing,"Replacing a submenu truncated its exit");
                expect(bool(outgoing->popupRoot.TryGetAnimationController(L"Opacity")),"Outgoing submenu has no close animation");
                expect(incoming.visible&&incoming.opening&&bool(incoming.popupRoot.TryGetAnimationController(L"Opacity")),
                    "Incoming submenu waited for the old animation");
                expect(!outgoing->contextAction&&NativePopup::Proc(outgoing->hwnd,WM_NCHITTEST,0,0)==HTTRANSPARENT,
                    "Fading submenu still accepts input");
                auto bounds=incoming.ContentScreenRect();
                expect(menus.ContainsPoint({bounds.left+20,bounds.top+20}),"Incoming submenu became non-interactive");
                NativePopup::Proc(outgoing->hwnd,WM_TIMER,88,0);
                expect(!outgoing->visible&&outgoing->surfaceBytes==0&&menus.visibleLevels==2&&incoming.visible,
                    "Finishing the old close dismissed the new submenu or retained resources");

                for(int cycle=0;cycle<12;cycle++)menus.Dispatch(0,cycle%2==0?L"left":L"right");
                expect(menus.visibleLevels==2&&menus.retiring.size()<=4,"Rapid switching left an unbounded cascade");
                menus.Close(false,true);
                expect(menus.visibleLevels==0&&menus.retiring.empty()&&!menus.levels[1].popup->visible,
                    "Native menu handoff retained a fading panel");
            }
            app.menus.reset();log<<checks<<" checks PASS\n";
        }catch(hresult_error const &error){passed=false;log<<"HRESULT "<<std::hex<<static_cast<uint32_t>(error.code())<<" "<<to_string(error.message())<<"\n";}
        catch(std::exception const &error){passed=false;log<<"FAIL "<<error.what()<<" after "<<checks<<" checks\n";}
    });run.join();CloseDesktop(desktop);
    std::ofstream result{std::filesystem::path(output)/L"checks.json"};result<<"{\"allPass\":"<<(passed?"true":"false")<<",\"checks\":"<<checks<<",\"privateDesktop\":true,\"liveInputInjected\":false}";return passed?0:1;
}
