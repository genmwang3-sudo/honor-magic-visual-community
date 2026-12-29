#pragma once

// This entry is launched on an inactive private desktop before initialization.
// All packets, filenames and receipts below are owned fixture data, never Shell
// operations. The separate managed checks cover real persisted virtual changes.
inline int CheckFolderLifecycle(std::wstring const &output){
    std::filesystem::create_directories(output);int checks=0,scenes=0,completions=0;size_t peakBytes=0,peakHost=0;std::string phase,error;CardSceneObservation observation;ULONGLONG completionMs=0;
    auto expect=[&](bool ok,char const *why){++checks;if(!ok)throw std::runtime_error(std::to_string(checks)+" "+why);};
    JsonArray observations;
    try{
        App app;app.graphics.Start();app.graphicsReady=app.started=true;app.model.synthetic=true;
        cardSceneObservation=&observation;auto hook=SetWindowsHookExW(WH_CALLWNDPROC,CardSceneObserveMessages,nullptr,GetCurrentThreadId());expect(hook!=nullptr,"No own-thread lifecycle observer");
        struct Observe{HHOOK hook;~Observe(){cardSceneObservation=nullptr;if(hook)UnhookWindowsHookEx(hook);}}observe{hook};
        WNDCLASSW relay{};relay.lpfnWndProc=CardSceneObservedRelay;relay.hInstance=GetModuleHandleW(nullptr);relay.lpszClassName=L"OwnedFolderLifecycleRelay";RegisterClassW(&relay);
        app.relay=CreateWindowExW(0,relay.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,relay.hInstance,&app);expect(app.relay!=nullptr,"No owned relay");
        auto base=JsonObject::Parse(LR"({"session":"owned-folder-lifecycle","revision":100,"syntheticIcons":true,"desktopRuntime":true,"components":false,"preferences":{"windowAnimations":true},"boards":[{"id":"owned","pageId":"page","pages":["page","other"],"gridColumns":64,"gridRows":64,"screen":{"x":0,"y":0,"width":1280,"height":850},"projection":{"scale":1,"originX":14,"originY":50,"stepX":96,"stepY":96},"tiles":[],"placements":[]}]})");
        app.model.Read(base);app.model.saverKnown=true;app.model.saverActive=false;
        app.windows.push_back(std::make_unique<Window>(app,L"owned"));auto &w=*app.windows.front();w.width=1280;w.height=850;
        w.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_NOREDIRECTIONBITMAP,L"STATIC",L"Owned folder lifecycle",WS_POPUP,20,20,1280,850,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        expect(w.hwnd!=nullptr,"No owned source");w.providerState->hwnd=w.hwnd;SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&w));w.Initialize();ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);
        auto source=[&](int count,bool physical,std::wstring style){
            auto value=JsonObject::Parse(base.Stringify());auto board=value.GetNamedArray(L"boards").GetObjectAt(0);JsonArray tiles,places,items;
            for(int i=0;i<count;i++){JsonObject item;Put(item,L"key",L"item:source-"+std::to_wstring(i));Put(item,L"name",L"文件 "+std::to_wstring(i)+L".txt");Put(item,L"target",L"C:/Owned/Folder/"+std::to_wstring(i)+L".txt");items.Append(item);}
            JsonObject folder;Put(folder,L"key",std::wstring(L"folder:f"));Put(folder,L"folderId",std::wstring(L"f"));Put(folder,L"name",std::wstring(L"Owned folder"));Put(folder,L"coverLayout",style);folder.Insert(L"items",items);
            if(physical)Put(folder,L"sourceDirectory",std::wstring(L"C:/Owned/Folder"));tiles.Append(folder);
            JsonObject slot;Put(slot,L"key",std::wstring(L"folder:f"));Put(slot,L"x",1);Put(slot,L"y",1);Put(slot,L"w",2);Put(slot,L"h",2);places.Append(slot);
            if(count>1){tiles.Append(JsonObject::Parse(items.GetObjectAt(1).Stringify()));auto existing=JsonObject::Parse(slot.Stringify());Put(existing,L"key",std::wstring(L"item:source-1"));Put(existing,L"x",10);Put(existing,L"y",7);Put(existing,L"w",1);Put(existing,L"h",1);places.Append(existing);}
            board.Insert(L"tiles",tiles);board.Insert(L"placements",places);return value;
        };
        auto released=[&](JsonObject const &before,bool physical){
            auto final=JsonObject::Parse(before.Stringify());Put(final,L"revision",101);auto board=final.GetNamedArray(L"boards").GetObjectAt(0);auto folder=board.GetNamedArray(L"tiles").GetObjectAt(0);JsonArray tiles,places,mappings;
            auto items=folder.GetNamedArray(L"items");for(UINT i=0;i<items.Size();++i){
                auto item=JsonObject::Parse(items.GetObjectAt(i).Stringify());auto old=Str(item,L"key"),key=physical?L"item:after-"+std::to_wstring(i):old;
                Put(item,L"key",key);if(physical)Put(item,L"target",L"C:/Owned/"+std::to_wstring(i)+L".txt");
                JsonObject map;Put(map,L"sourceKey",old);Put(map,L"destinationKey",key);mappings.Append(map);
                if(i==2)continue; // Production Snapshot excludes tiles without a current-page placement.
                tiles.Append(item);
                JsonObject p;Put(p,L"key",key);Put(p,L"x",i==1?10:static_cast<int>(i%10));Put(p,L"y",i==1?7:static_cast<int>(i/10));Put(p,L"w",1);Put(p,L"h",1);places.Append(p);
            }
            board.Insert(L"tiles",tiles);board.Insert(L"placements",places);JsonObject result;Put(result,L"folderId",std::wstring(L"f"));result.Insert(L"releasedItems",mappings);if(physical)Put(result,L"physicalOperation",std::wstring(L"dissolve"));return std::pair{final,result};
        };
        auto reset=[&](JsonObject const &value,float dpi){
            app.CancelCardLifecycle();auto projection=value.GetNamedArray(L"boards").GetObjectAt(0).GetNamedObject(L"projection");Put(projection,L"scale",dpi/96);app.model.Read(JsonObject::Parse(value.Stringify()));
            app.model.saverKnown=true;app.model.saverActive=false;w.dpi=dpi;w.width=1280;w.height=850;w.folderId.clear();w.folderLifecycleHidden.clear();w.selected={L"folder:f"};w.focusKey=L"folder:f";
            // Layout initially reads the actual monitor DPI. These cases test
            // explicit packet/display scales, so set the complete logical and
            // pixel frame together, rather than retaining that first frame.
            float2 pixels{w.width*dpi/96,w.height*dpi/96};w.root.Size(pixels);w.desktop.Size(pixels);w.pageLayer.Size(pixels);w.scrim.Size(pixels);
            SetWindowPos(w.hwnd,nullptr,20,20,LONG(pixels.x),LONG(pixels.y),SWP_NOZORDER|SWP_NOACTIVATE);w.Apply();
        };
        auto begin=[&]{auto count=app.pipe.outgoing.size();NativeDesktopMenu menu(w,{20,20});menu.Action(L"folder-dissolve");expect(app.cardLifecycle&&app.cardLifecycle->dissolve&&!app.cardLifecycle->running,"Menu did not prepare a pending dissolve");
            auto request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));expect(Str(request,L"op")==L"folder-action"&&Str(request,L"kind")==L"dissolve"&&Num(request,L"id")==app.cardLifecycle->request&&Num(request,L"menuRevision")==100,"Menu request/visual identity/revision differ");expect(app.pipe.outgoing.size()==count+1,"One menu command dispatched more than once");expect(w.folderLifecycleHidden.empty(),"Pending command hides files before success");return app.cardLifecycle->generation;};
        auto reply=[&](JsonObject const &snapshot,JsonObject const &result,bool success=true,bool motion=true){JsonObject p;Put(p,L"id",static_cast<double>(app.cardLifecycle->request));p.Insert(L"ok",JsonValue::CreateBooleanValue(success));p.Insert(L"folderMotion",JsonValue::CreateBooleanValue(motion));p.Insert(L"snapshot",snapshot);p.Insert(L"result",result);std::ofstream(std::filesystem::path(output)/L"last-packet.json")<<to_string(p.Stringify());app.Packet(to_string(p.Stringify()));};
        for(auto style:{L"",L"grid-3x3",L"hero",L"app-drawer"})for(float dpi:{96.f,144.f,192.f})for(bool physical:{false,true}){
            phase="success "+to_string(style)+" dpi="+std::to_string(dpi)+" physical="+std::to_string(physical);auto before=source(8,physical,style);reset(before,dpi);auto generation=begin();phase+=" make-final";auto [after,result]=released(before,physical);
            auto previousOverlay=app.model.overlay;reply(after,result);expect(app.CardLifecycleRunning(generation),"Committed dissolve has no scene");auto &scene=*app.cardLifecycle;++scenes;
            expect(app.model.overlay==previousOverlay,"Member capture retained the temporary final-board projection");
            {JsonObject probe;Put(probe,L"released",double(scene.released.size()));Put(probe,L"hidden",double(w.folderLifecycleHidden.size()));Put(probe,L"origins",double(scene.releaseOrigins.size()));Put(probe,L"already",double(scene.alreadyOnDesktop.size()));probe.Insert(L"sourcePresent",JsonValue::CreateBooleanValue(w.Find(L"folder:f")!=nullptr));JsonArray ids;for(auto const &member:scene.released){JsonObject m;Put(m,L"key",member.key);Put(m,L"left",member.to.left);Put(m,L"top",member.to.top);ids.Append(m);}probe.Insert(L"members",ids);std::ofstream(std::filesystem::path(output)/L"member-probe.json")<<to_string(probe.Stringify());}
            expect(!w.Find(L"folder:f")&&scene.released.size()==6&&w.folderLifecycleHidden.size()==6,"Member budget/already-root/off-page filtering differs");
            expect(!w.folderLifecycleHidden.contains(physical?L"item:after-1":L"item:source-1")&&!w.folderLifecycleHidden.contains(physical?L"item:after-2":L"item:source-2"),"Already visible or off-page member was hidden");
            expect(scene.root.Children().Count()==scene.released.size()+1&&scene.pose.TryGetAnimationController(L"Progress"),"Source removal and fanout do not share a live scene");
            for(auto const &child:scene.root.Children())if(child!=scene.body){
                expect(child.TryGetAnimationController(L"Offset")&&child.TryGetAnimationController(L"Scale")&&child.TryGetAnimationController(L"Opacity"),"Released member lacks retained travel/scale/emergence animation");
            }
            for(auto const &member:scene.released){auto p=w.RootBounds(member.key);auto target=NativeCardLifecycle::Screen(w.hwnd,p,dpi);expect(std::abs(member.to.left-target.left)<.01f&&std::abs(member.to.top-target.top)<.01f,"Member target is not actual final placement");expect(w.Hit((p.left+p.right)/2,(p.top+p.bottom)/2)!=member.key,"Hidden member accepts input");}
            auto members=scene.released.size();auto host=scene.hwnd;peakBytes=std::max(peakBytes,scene.bytes);peakHost=std::max(peakHost,scene.hostEstimate);
            expect(scene.bytes<=NativeCardLifecycle::Limit&&scene.hostEstimate<=NativeCardLifecycle::HostLimit&&!IsWindowEnabled(host)&&SendMessageW(host,WM_NCHITTEST,0,0)==HTTRANSPARENT,"Resource/input policy differs");
            if(dpi==192&&physical&&std::wstring_view(style)==L"hero"){
                auto completed=scene.completion;auto started=GetTickCount64();auto previous=observation.completions,fallbacks=observation.fallbacks;auto until=started+1500;
                while(app.cardLifecycle&&GetTickCount64()<until){MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){if(message.message!=WM_QUIT){TranslateMessage(&message);DispatchMessageW(&message);}}Sleep(2);}completionMs=GetTickCount64()-started;
                expect(!app.cardLifecycle&&!completed->alive&&observation.completions==previous+1&&observation.fallbacks==fallbacks,"Real WUC batch did not retire scene or relied on timer fallback");++completions;
            }else app.CancelCardLifecycle();
            expect(!app.cardLifecycle&&w.folderLifecycleHidden.empty()&&app.CardLifecycleBytes()==0&&!IsWindow(host),"Completion/cancel retains hidden members or source host");expect(app.model.boards.front().tiles.size()==7&&result.GetNamedArray(L"releasedItems").Size()==8,"Animation changed committed projection or complete member identities");
            JsonObject item;Put(item,L"style",std::wstring(style));Put(item,L"dpi",dpi);item.Insert(L"physical",JsonValue::CreateBooleanValue(physical));Put(item,L"animatedMembers",double(members));observations.Append(item);
        }
        phase="failed/cancelled/stale reply";
        for(auto route:{L"failed",L"cancelled",L"still-folder",L"missing-map",L"wrong-folder",L"wrong-physical",L"duplicate-map",L"old-revision",L"old-session",L"motion-denied"}){
            auto before=source(6,true,L"");reset(before,96);begin();auto [after,result]=released(before,true);std::wstring_view r=route;
            if(r==L"cancelled")result.Insert(L"cancelled",JsonValue::CreateBooleanValue(true));if(r==L"still-folder")after=before;
            if(r==L"missing-map")result.Remove(L"releasedItems");if(r==L"wrong-folder")Put(result,L"folderId",std::wstring(L"other"));if(r==L"wrong-physical")result.Remove(L"physicalOperation");
            if(r==L"duplicate-map"){auto map=result.GetNamedArray(L"releasedItems");map.Append(map.GetAt(0));}
            if(r==L"old-revision")Put(after,L"revision",99);if(r==L"old-session")Put(after,L"session",std::wstring(L"foreign"));reply(after,result,r!=L"failed",r!=L"motion-denied");
            expect(!app.cardLifecycle&&w.folderLifecycleHidden.empty()&&app.CardLifecycleBytes()==0,"Rejected receipt retained animation/hidden items");
        }
        phase="unexpected snapshot before receipt";auto before=source(6,false,L"");reset(before,96);begin();auto [after,result]=released(before,false);JsonObject early;early.Insert(L"snapshot",after);app.Packet(to_string(early.Stringify()));expect(!app.cardLifecycle&&w.folderLifecycleHidden.empty(),"Early unsolicited committed snapshot would rewind files at late receipt");
        phase="long confirmation and unrelated board state";reset(before,96);begin();auto generation=app.cardLifecycle->generation;
        expect(app.cardLifecycle->deadline-GetTickCount64()>60000&&w.folderLifecycleHidden.empty(),"Confirmation snapshot uses a short/global-state hold");
        auto waitUntil=GetTickCount64()+2100;while(GetTickCount64()<waitUntil){MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){if(message.message!=WM_QUIT){TranslateMessage(&message);DispatchMessageW(&message);}}Sleep(2);}
        expect(app.cardLifecycle&&!app.cardLifecycle->running&&app.cardLifecycle->generation==generation,"Ordinary human confirmation exhausted pending visual");
        auto unrelated=JsonObject::Parse(before.Stringify());Put(unrelated,L"revision",101);auto other=JsonObject::Parse(base.GetNamedArray(L"boards").GetObjectAt(0).Stringify());Put(other,L"id",std::wstring(L"other-board"));unrelated.GetNamedArray(L"boards").Append(other);JsonObject update;update.Insert(L"snapshot",unrelated);app.Packet(to_string(update.Stringify()));
        expect(app.cardLifecycle&&!app.cardLifecycle->running&&app.model.boards.size()==2,"Unrelated board update cancels or stalls pending confirmation");
        auto committed=JsonObject::Parse(after.Stringify());Put(committed,L"revision",102);reply(committed,result);expect(app.CardLifecycleRunning(generation)&&!w.folderLifecycleHidden.empty(),"Long confirmed success cannot start normal dissolve motion");app.CancelCardLifecycle();
        phase="pending source changes";
        for(auto change:{L"member",L"style",L"position",L"dpi",L"page",L"hide"}){reset(before,96);begin();auto changed=JsonObject::Parse(before.Stringify());Put(changed,L"revision",101);auto board=changed.GetNamedArray(L"boards").GetObjectAt(0);std::wstring_view kind=change;
            if(kind==L"member")Put(board.GetNamedArray(L"tiles").GetObjectAt(0).GetNamedArray(L"items").GetObjectAt(0),L"name",std::wstring(L"replaced.txt"));
            else if(kind==L"style")Put(board.GetNamedArray(L"tiles").GetObjectAt(0),L"coverLayout",std::wstring(L"hero"));
            else if(kind==L"position")Put(board.GetNamedArray(L"placements").GetObjectAt(0),L"x",4);
            else if(kind==L"page")Put(board,L"pageId",std::wstring(L"other"));
            else if(kind==L"dpi")w.dpi=144;else ShowWindow(w.hwnd,SW_HIDE);
            JsonObject packet;packet.Insert(L"snapshot",changed);app.Packet(to_string(packet.Stringify()));expect(!app.cardLifecycle&&w.folderLifecycleHidden.empty(),"Changed pending source retains stale snapshot");ShowWindow(w.hwnd,SW_SHOWNOACTIVATE);
        }
        phase="running model/member invalidation";
        for(auto route:{L"move",L"remove",L"page",L"power",L"release",L"input"}){reset(before,96);begin();reply(after,result);expect(app.cardLifecycle&&app.cardLifecycle->running,"Invalidate control did not start");std::wstring_view r=route;
            if(r==L"move"){app.model.boards[0].positions.begin()->second.x+=2;w.Draw();}
            else if(r==L"remove"){auto key=app.cardLifecycle->released.front().key;std::erase_if(app.model.boards[0].tiles,[&](auto const &t){return t.key==key;});w.Draw();}
            else if(r==L"page"){app.model.boards[0].pageId=L"other";w.Draw();}
            else if(r==L"power"){app.model.saverActive=true;w.Draw();}
            else if(r==L"release")w.ReleaseSurfaces();else w.Message(WM_KEYDOWN,VK_ESCAPE,0);
            expect(!app.cardLifecycle&&w.folderLifecycleHidden.empty(),"Model/power/visibility/input cancellation retained hidden members");
        }
        phase="member count and timeout fallback";auto many=source(80,false,L"");reset(many,96);begin();auto [manyAfter,manyResult]=released(many,false);reply(manyAfter,manyResult);expect(app.cardLifecycle&&app.cardLifecycle->released.size()==NativeCardLifecycle::ReleaseLimit&&w.folderLifecycleHidden.size()==NativeCardLifecycle::ReleaseLimit,"Visual count cap changed business membership");expect(app.model.boards[0].tiles.size()==79&&manyResult.GetNamedArray(L"releasedItems").Size()==80,"Visual budget changed projection or full member map");app.CancelCardLifecycle();
        reset(before,96);begin();auto expiredRequest=app.cardLifecycle->request;app.cardLifecycle->deadline=GetTickCount64();App::RelayProc(app.relay,WM_TIMER,App::CardLifecycleTimer,0);expect(!app.cardLifecycle&&w.Find(L"folder:f")&&w.folderLifecycleHidden.empty(),"Pending timeout changed folder state");
        JsonObject late;Put(late,L"id",double(expiredRequest));late.Insert(L"ok",JsonValue::CreateBooleanValue(true));late.Insert(L"folderMotion",JsonValue::CreateBooleanValue(false));late.Insert(L"snapshot",after);late.Insert(L"result",result);app.Packet(to_string(late.Stringify()));
        expect(!app.cardLifecycle&&!w.Find(L"folder:f")&&w.folderLifecycleHidden.empty()&&app.model.revision==101,"Late committed success rewinds or hides normal final members");
        phase="empty/closed transport";auto empty=source(0,false,L"");reset(empty,96);begin();auto [emptyAfter,emptyResult]=released(empty,false);reply(emptyAfter,emptyResult);expect(app.cardLifecycle&&app.cardLifecycle->running&&app.cardLifecycle->released.empty()&&app.model.boards[0].tiles.empty(),"Empty folder did not reuse disappearance safely");app.CancelCardLifecycle();
        reset(before,96);app.pipe.stopping=true;NativeDesktopMenu closed(w,{20,20});closed.Action(L"folder-dissolve");expect(!app.cardLifecycle&&w.folderLifecycleHidden.empty(),"Closed request left a pending source scene");app.pipe.stopping=false;
        phase="destination paint budget failure";reset(before,96);begin();w.estimatedSurfaceBytes=SurfaceLimit;reply(after,result);expect(!app.cardLifecycle&&w.folderLifecycleHidden.empty()&&!app.model.overlay&&!w.Find(L"folder:f"),"Failed destination capture leaked an overlay or hid committed files");
        phase="disabled/shortcut/expanded fallback";
        for(int route=0;route<4;++route){reset(before,96);auto tile=w.Find(L"folder:f");if(route==0)app.model.saverActive=true;else if(route==1)app.model.preferences.Insert(L"windowAnimations",JsonValue::CreateBooleanValue(false));else if(route==2)app.model.boards[0].tiles[0].hasSourceShortcut=true;else w.folderId=L"f";if(route>=2)expect(NativeMotion(app.model)&&!NativeLowPower(app.model),"Shortcut/expanded control inherited disabled motion");expect(!app.PrepareFolderDissolve(w,*tile)&&!app.cardLifecycle&&w.folderLifecycleHidden.empty(),"Disabled/shortcut/expanded fallback allocated/hid content");}
        expect(observation.activations==0&&observation.shown>=scenes,"Owned lifecycle HWND activated or missing show observations");
        w.folderId.clear();app.CancelCardLifecycle();w.ReleaseSurfaces();if(w.target)w.target.Root(nullptr);w.target=nullptr;SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,0);DestroyWindow(w.hwnd);w.hwnd=nullptr;app.windows.clear();auto relayWindow=app.relay;app.relay=nullptr;SetWindowLongPtrW(relayWindow,GWLP_USERDATA,0);DestroyWindow(relayWindow);
    }catch(hresult_error const &e){error=phase+" HRESULT "+std::to_string(e.code().value)+" "+to_string(e.message());}catch(std::exception const &e){error=phase+" "+e.what();}
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(error.empty()));Put(report,L"checks",checks);Put(report,L"scenes",scenes);Put(report,L"actualCompletions",completions);Put(report,L"completionMs",double(completionMs));Put(report,L"observedBatchCompletions",observation.completions);Put(report,L"completionFallbacks",observation.fallbacks);Put(report,L"activationMessages",observation.activations);Put(report,L"peakSnapshotBytes",double(peakBytes));Put(report,L"peakHostEstimate",double(peakHost));Put(report,L"error",std::wstring(to_hstring(error)));report.Insert(L"observations",observations);Put(report,L"scope",std::wstring(L"Owned HWND, actual menu/Packet/Apply/retained batch on private desktop; fake transaction receipts, no Shell/user files or live mouse/GPU motion claim"));std::ofstream(std::filesystem::path(output)/L"checks.json")<<to_string(report.Stringify());return error.empty()?0:1;
}
