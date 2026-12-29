#pragma once
// Actual menu cascades and serialized IPC, isolated on a never-activated desktop.
// No Shell provider, persisted user layout, real clipboard or media command.
inline int CheckCardMenuSettings(std::wstring const &output){
    std::filesystem::create_directories(output);
    auto desktop=CreateDesktopW((L"MagicCardMenu-"+std::to_wstring(GetCurrentProcessId())).c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if(!desktop)throw_last_error();
    int checks=0;std::string failure;
    std::thread run([&]{
        try{
            check_bool(SetThreadDesktop(desktop));check_hresult(OleInitialize(nullptr));
            struct Apartment{~Apartment(){OleUninitialize();}}apartment;
            App app;app.graphics.Start();app.model.preferences=JsonObject{};app.model.synthetic=true;app.model.saverKnown=app.model.saverActive=true;app.popupCycles=1;
            Board board;board.id=L"owned-card-menu";board.stepX=board.stepY=96;
            Tile tile;tile.key=L"card:owned-media";tile.card=JsonObject::Parse(LR"({"id":"owned-media","type":"system.media","columns":4,"rows":2,"settings":{"coverAppearance":"clear","extension":"preserve"}})");
            board.tiles={tile};board.positions[tile.key]={0,0,4,2};app.model.boards={board};
            app.windows.push_back(std::make_unique<Window>(app,board.id));auto &window=*app.windows.back();
            window.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Owned card menu",WS_POPUP,0,0,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            if(!window.hwnd)throw_last_error();window.focusKey=tile.key;window.selected={tile.key};window.width=640;window.height=480;
            auto expect=[&](bool pass,char const *message){if(!pass)throw std::runtime_error(message);++checks;};
            auto &menus=Menus(app);
            auto commands=[&]{std::vector<JsonObject> result;for(auto const &bytes:app.pipe.outgoing){auto packet=JsonObject::Parse(to_hstring(bytes));if(Str(packet,L"op")==L"card-action")result.push_back(packet);}return result;};
            auto open=[&]{
                auto menu=std::make_shared<NativeDesktopMenu>(window,POINT{100,100});
                menus.Begin({100,100},L"desktop",[menu](size_t depth,auto const &id){menu->ActionAt(depth,id);},[menu]{menu->Cancel();});
                menu->Root();return menu;
            };
            for(float dpi:{96.f,192.f})for(auto preset:{L"ultra",L"mist",L"clear",L"ultra"}){
                window.dpi=dpi;auto menu=open();
                expect(menus.visibleLevels==1&&menu->levels.size()==1,"Card root did not use the shared cascade");
                JsonArray options;for(auto const &value:menu->rootEntries){auto row=value.GetObject();if(Str(row,L"id")==L"media-cover")options=row.GetNamedArray(L"children");}
                expect(options.Size()==3,"Cover submenu was missing");int selected=0;
                for(auto const &item:options){auto row=item.GetObject();selected+=Bool(row,L"checked")?1:0;expect(Str(row,L"label").find(L"推荐")==std::wstring::npos,"Removed recommendation remains in menu text");}
                expect(selected==1,"Cover submenu did not reflect exactly one active preset");
                menus.Dispatch(0,L"media-cover");
                expect(menus.visibleLevels==2&&menu->levels.size()==1,"Inline submenu did not exercise the unregistered-level route");
                auto before=app.pipe.outgoing.size();menu->ActionAt(1,L"card-remove");menu->ActionAt(2,L"media-cover:mist");
                expect(menu->live&&app.pipe.outgoing.size()==before,"Foreign or unrevealed-level action escaped validation");
                auto commandCount=commands().size();menus.Dispatch(1,std::wstring(L"media-cover:")+preset);
                auto emitted=commands();
                if(menu->live||emitted.size()!=commandCount+1){
                    std::ofstream trace(std::filesystem::path(output)/L"trace.txt");trace<<"live="<<menu->live<<" shownGeneration="<<menu->shownMenuGeneration<<" cascadeGeneration="<<menus.outsideGeneration<<" visibleLevels="<<menus.visibleLevels<<" registeredLevels="<<menu->levels.size()<<" beforeQueue="<<before<<" afterQueue="<<app.pipe.outgoing.size()<<" cardCommands="<<emitted.size()<<"\n";
                    for(size_t i=0;i<menus.levels.size();++i)trace<<"level "<<i<<" opened="<<to_string(menus.levels[i].opened)<<"\n";
                    for(auto const &bytes:app.pipe.outgoing)trace<<bytes<<"\n";
                }
                expect(!menu->live&&emitted.size()==commandCount+1,"Selected child did not dispatch exactly one card command");
                auto packet=emitted.back();
                expect(Str(packet,L"op")==L"card-action"&&Str(packet,L"kind")==L"configure"&&Str(packet,L"cardId")==L"owned-media"&&Str(packet,L"board")==board.id,"Child command lost its route or card identity");
                auto settings=packet.GetNamedObject(L"settings");
                expect(Str(settings,L"coverAppearance")==preset&&Str(settings,L"extension")==L"preserve","Cover command lost the chosen preset or unrelated settings");
                expect(NativeMusicPreset(*window.Find(tile.key))==(std::wstring(preset)==L"clear"?0:std::wstring(preset)==L"ultra"?1:2),"Native card retained the previous cover preset");
                menu->ActionAt(1,std::wstring(L"media-cover:")+preset);expect(commands().size()==commandCount+1,"Closed menu callback emitted another command");
                app.pipe.outgoing.clear();app.callbacks.clear();
            }
            auto active=window.Find(tile.key);active->card.Insert(L"type",Text(L"system.bilibili"));active->card.Insert(L"settings",JsonObject::Parse(LR"({"rotationMs":4500,"extension":"preserve"})"));
            for(int interval:{3000,7000,0,4500}){
                auto menu=open();menus.Dispatch(0,L"bili-rotation");expect(menus.visibleLevels==2,"Carousel interval submenu did not open");
                auto before=commands().size();menus.Dispatch(1,L"bili-rotation:"+std::to_wstring(interval));auto emitted=commands();
                expect(!menu->live&&emitted.size()==before+1,"Carousel interval choice did not dispatch exactly once");auto packet=emitted.back();auto settings=packet.GetNamedObject(L"settings");
                expect(Str(packet,L"op")==L"card-action"&&Str(packet,L"kind")==L"configure"&&Num(settings,L"rotationMs")==interval&&Str(settings,L"extension")==L"preserve","Carousel configure packet lost its interval or unrelated setting");
                // Replay the saved card payload that the normal managed route emits.
                active->card.Insert(L"settings",settings);expect(NativeBiliInterval(*active)==interval,"Saved card payload did not reach the carousel interval");app.pipe.outgoing.clear();app.callbacks.clear();
            }
            auto expired=open();menus.Close(false);auto current=open();auto before=app.pipe.outgoing.size();
            expired->ActionAt(0,L"card-remove");expect(current->live&&menus.visibleLevels==1&&app.pipe.outgoing.size()==before,"Old menu instance operated a replacement cascade");
            current->Cancel();menus.Close(false);app.menus.reset();DestroyWindow(window.hwnd);window.hwnd=nullptr;app.windows.clear();
        }catch(hresult_error const &e){failure="HRESULT "+std::to_string(e.code().value)+" "+to_string(e.message());}
        catch(std::exception const &e){failure=e.what();}
    });
    run.join();CloseDesktop(desktop);
    if(!failure.empty()){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<failure;return 1;}
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"checks",checks);
    Put(report,L"scope",std::wstring(L"Actual NativeMenus inline cascade, ActionAt and serialized request, on a private never-activated desktop; no real layout, player or desktop activation."));
    std::ofstream(std::filesystem::path(output)/L"report.json")<<to_string(report.Stringify());return 0;
}
