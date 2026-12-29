#pragma once
inline int CheckDesktopCreationRows(App &app){
    int checks=0;
    auto expect=[&](bool pass,char const *why){if(!pass)throw std::runtime_error(why);++checks;};
    Board board;board.id=L"menu-page-fixture";board.pageId=L"active";board.pages={L"active",L"other"};
    app.model.boards.push_back(board);
    auto &live=app.model.boards.back();
    app.windows.push_back(std::make_unique<Window>(app,board.id));
    NativeDesktopMenu menu(*app.windows.back(),{});
    auto offered=[](JsonArray const &rows,std::wstring_view id){
        return std::any_of(rows.begin(),rows.end(),[&](auto const &row){return Str(row.GetObject(),L"id")==id;});
    };
    auto extras=[&]{JsonArray rows;menu.Extras(rows);return rows;};
    expect(!offered(extras(),L"page-delete"),"Unknown page occupancy exposed deletion");
    live.pageCounts[live.pageId]=1;
    expect(!offered(extras(),L"page-delete"),"Occupied page exposed deletion");
    live.pageCounts[live.pageId]=0;
    auto empty=extras();
    expect(offered(empty,L"page-delete")&&!offered(empty,L"settings")&&!offered(empty,L"feedback")&&
        !offered(empty,L"new-card")&&!offered(empty,L"new-folder"),"Blank desktop menu retained removed rows");
    live.pages.pop_back();
    expect(!offered(extras(),L"page-delete"),"Last desktop page exposed deletion");
    live.pages.push_back(L"other");
    extras();
    live.pageId=L"other";
    live.pageCounts[L"other"]=0;
    auto next=app.nextId;
    menu.Action(L"page-delete");
    expect(!menu.live&&app.nextId==next,"Stale menu requested deletion of a different page");

    auto local=NativeDesktopMenu::DesktopNewRows({},false);
    expect(local.Size()==2&&offered(local,L"new-card")&&offered(local,L"new-folder"),
        "The isolated desktop exposed unsupported Windows creation commands");
    auto fallback=NativeDesktopMenu::DesktopNewRows({},true);
    expect(offered(fallback,L"desktop-create-folder")&&offered(fallback,L"desktop-create-text")&&
        offered(fallback,L"new-card")&&offered(fallback,L"new-folder"),"Fallback New submenu lost a creation action");
    auto values=JsonArray::Parse(LR"([{"index":0,"key":"file-type","label":"文件夹"}])");
    auto shell=NativeDesktopMenu::DesktopNewRows(menu.Compact(values),true);
    expect(Str(shell.GetAt(0).GetObject(),L"id").starts_with(L"shell:")&&shell.Size()==4&&
        offered(shell,L"new-card")&&offered(shell,L"new-folder")&&!offered(shell,L"desktop-create-folder"),
        "Windows New submenu lost its command or duplicated fallback items");
    menu.moreEntries=JsonArray::Parse(LR"([{"index":1,"key":"new","label":"新建","submenu":true}])");
    expect(Str(menu.MoreRows().GetAt(0).GetObject(),L"id")==L"empty","More duplicated the New submenu");
    app.windows.pop_back();
    app.model.boards.pop_back();
    return checks;
}

// Drive the normal menu callbacks with recorded bridge replies. The menu HWNDs
// belong to a private, never-activated Win32 desktop. No Shell verb is invoked.
inline int CheckDesktopMore(std::wstring const &packetsPath, std::wstring const &output) {
    std::filesystem::create_directories(output);
    std::ifstream input{std::filesystem::path(packetsPath),std::ios::binary};
    std::string bytes{std::istreambuf_iterator<char>(input),{}};
    if(bytes.empty() || bytes.size()>PacketLimit*2) throw std::runtime_error("Missing menu fixture replies");
    auto name=L"MagicMenuFixture-"+std::to_wstring(GetCurrentProcessId());
    auto desk=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if(!desk) throw_last_error();
    bool passed=true;
    std::thread run([&]{
        std::ofstream log{std::filesystem::path(output)/L"checks.txt"};
        try {
            check_bool(SetThreadDesktop(desk));
            check_hresult(OleInitialize(nullptr));
            struct Apartment {~Apartment(){OleUninitialize();}} apartment;
            auto packets=JsonObject::Parse(to_hstring(bytes));
            auto full=packets.GetNamedObject(L"full");
            auto preload=packets.GetNamedObject(L"prefetch");
            auto expected=full.GetNamedObject(L"result");
            App app;app.model.synthetic=true;app.model.desktopRuntime=true;
            app.model.saverKnown=app.model.saverActive=true;
            app.graphics.Start();
            Board board;board.id=L"owned-menu";app.model.boards.push_back(board);
            app.windows.push_back(std::make_unique<Window>(app,board.id));
            auto &menus=Menus(app);
            auto expect=[](bool condition,char const* message){if(!condition)throw std::runtime_error(message);};
            auto deliver=[&](JsonObject reply){
                expect(app.callbacks.size()==1,"expected one pending menu request");
                Put(reply,L"id",static_cast<double>(app.callbacks.begin()->first));
                app.Packet(to_string(reply.Stringify()));
            };
            auto reset=[&]{
                menus.Close(false);
                app.callbacks.clear();
                app.pipe.outgoing.clear(); // No live pipe reader consumes the fixture's packets.
            };
            // Replay only owned worker timings. No input, clipboard contents,
            // live Shell objects or file verbs are required on this desktop.
            if(packets.HasKey(L"delays")){
                using Clock=std::chrono::steady_clock;
                std::ofstream csv{std::filesystem::path(output)/L"latency.csv"};
                csv<<"mode,rootDelay,childDelay,first,compact,more,newMenu,repeat\n";
                app.popupCycles=1;
                const auto delays=packets.GetNamedArray(L"delays");
                expect(delays.Size()>0&&delays.Size()<=64,"invalid fixture size");
                for(auto const &value:delays){
                    auto sample=value.GetObject();
                    auto delay=Num(sample,L"root"),child=Num(sample,L"child");
                    expect(delay>=0&&delay<=2000&&child>=0&&child<=2000,"invalid delays");
                    auto menu=std::make_shared<NativeDesktopMenu>(*app.windows.front(),POINT{100,100});
                    menu->requestId=Str(expected,L"requestId");
                    menus.Begin({100,100},L"desktop",[menu](size_t depth,auto const &id){menu->ActionAt(depth,id);},[menu]{menu->Cancel();});
                    auto start=Clock::now();
                    auto elapsed=[&]{return std::chrono::duration<double,std::milli>(Clock::now()-start).count();};
                    menu->Root();
                    bool immediate=menus.visibleLevels==1;
                    double first=elapsed();
                    auto before=menu->rootEntries.Stringify();
                    expect(app.callbacks.empty(),"local page launched worker");
                    menus.levels[0].popup->contextHover(L"more");
                    expect(app.callbacks.size()==1,"More hover did not start lookup");
                    auto wait=[&](double until){if(double left=until-elapsed();left>0)std::this_thread::sleep_for(std::chrono::duration<double,std::milli>(left));};
                    wait(delay);
                    deliver(JsonObject::Parse(full.Stringify()));
                    double ready=elapsed();
                    if(!immediate)first=ready;
                    expect(menus.visibleLevels==1&&(!immediate||before==menu->rootEntries.Stringify()),"root changed");
                    auto find=[&](std::wstring_view key){
                        for(auto const &row:menus.levels[0].popup->rows)if(row.detail==key&&row.enabled)return row.id;
                        throw std::runtime_error("missing root command");
                    };
                    auto newId=find(L"new");
                    find(L"refresh");find(L"display");find(L"sort");
                    menus.Dispatch(0,L"more");
                    if(Bool(expected,L"optimizedFile")){
                        expect(menu->prefetchPending&&app.callbacks.size()==1&&menus.visibleLevels==1,"More reused compact table");
                        wait(ready+120);
                        deliver(JsonObject::Parse(preload.Stringify()));
                    }
                    double more=elapsed();
                    expect(menus.visibleLevels==2&&Str(menu->entries.GetAt(0).GetObject(),L"label")==L"Owned extension","wrong extension");
                    expect(menus.visibleLevels==2&&app.callbacks.empty(),"More queried twice");
                    menus.Dispatch(0,newId);
                    double childStart=elapsed();
                    wait(childStart+child);
                    deliver(packets.GetNamedObject(L"child"));
                    double finish=elapsed();
                    expect(menus.visibleLevels==2&&menu->path==std::vector<int>{7}&&menu->preparedChildren.size()==1,"wrong New path");
                    menus.Dispatch(0,L"more");
                    double again=elapsed();menus.Dispatch(0,newId);double repeat=elapsed()-again;
                    expect(app.callbacks.empty()&&menu->path==std::vector<int>{7},"repeat re-queried Shell");
                    csv<<Bool(sample,L"quick")<<','<<delay<<','<<child<<','<<first<<','<<ready<<','<<more<<','<<finish-childStart<<','<<repeat<<'\n';
                    reset();menus.Close(false,true);
                }
                log<<"blank replay PASS "<<delays.Size()<<"\n";
                app.menus.reset();return;
            }

            {
                auto a=reinterpret_cast<HWND>(static_cast<UINT_PTR>(11));
                auto b=reinterpret_cast<HWND>(static_cast<UINT_PTR>(12));
                expect(NativeDesktopMenu::SameForeground(a,1,a,1),"same fullscreen foreground denied");
                expect(!NativeDesktopMenu::SameForeground(a,1,b,1),"different foreground accepted");
                expect(!NativeDesktopMenu::SameForeground(a,1,a,2),"changed foreground owner accepted");
                expect(!NativeDesktopMenu::SameForeground(a,0,a,0),"missing thread accepted");
                expect(!NativeDesktopMenu::SameForeground(nullptr,1,nullptr,1),"missing foreground accepted");
                log<<"retained-foreground PASS\n";
            }
            for(UINT format:{0u,15u,51000u,51001u}){
                expect(NativeDesktopMenu::PasteFormat(51000,51001,[format](UINT f){return f==format;})==(format!=0),"paste format");
            }
            expect(NativeDesktopMenu::PasteFormat(0,1,[](UINT){return false;}),"format failure must use Shell");
            log<<"paste-formats PASS\n";
            {
                auto menu=std::make_shared<NativeDesktopMenu>(*app.windows.front(),POINT{100,100});
                menu->automatic=L"native";
                menus.Begin({100,100},L"desktop",[menu](size_t depth,auto const &id){menu->ActionAt(depth,id);},[menu]{menu->Cancel();});
                menu->Root();
                auto q=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));
                expect(Str(q,L"action")==L"native-query"&&!menu->localDesktop,"Shift F10 diverted");
                log<<"native-direct PASS\n";reset();
            }
            {
                reset();
                auto menu=std::make_shared<NativeDesktopMenu>(*app.windows.front(),POINT{100,100});
                menus.Begin({100,100},L"desktop",[menu](size_t depth,auto const &id){menu->ActionAt(depth,id);},[menu]{menu->Cancel();});
                menu->Root();
                auto hover=menus.levels[0].popup->contextHover;
                hover(L"desktop-refresh");hover(L"desktop-sort");
                menus.Close();hover(L"more");
                for(auto const &packet:app.pipe.outgoing){
                    auto record=JsonObject::Parse(to_hstring(packet));
                    auto op=Str(record,L"op");
                    log<<"blank packet "<<to_string(op)<<" "<<to_string(Str(record,L"action"))<<"\n";
                    expect(op!=L"context-menu","blank open/close contacted Shell");
                }
                expect(app.callbacks.empty(),"blank close left a callback");
                log<<"no-worker-on-blank PASS\n";
            }
            for(std::string test:{"paste-ok","paste-disabled","paste-absent","paste-hover","paste-key","paste-new","paste-closed"}){
                reset();
                auto menu=std::make_shared<NativeDesktopMenu>(*app.windows.front(),POINT{100,100});
                menu->physical=true;menu->requestId=Str(expected,L"requestId");menu->cell={6,3};
                menus.Begin({100,100},L"desktop",[menu](size_t depth,auto const &id){menu->ActionAt(depth,id);},[menu]{menu->Cancel();});
                menu->BlankRoot(true);
                expect(!menus.visibleLevels&&app.callbacks.size()==1,"unverified Paste offered");
                auto compact=JsonObject::Parse(full.Stringify());
                auto body=compact.GetNamedObject(L"result");
                body.Insert(L"optimizedFile",JsonValue::CreateBooleanValue(true));
                auto primary=JsonArray::Parse(LR"([{"key":"new","index":42,"submenu":true,"label":"New"}])");
                if(test!="paste-absent"){
                    auto paste=JsonObject::Parse(LR"({"key":"paste","index":9,"label":"Paste"})");
                    paste.Insert(L"disabled",JsonValue::CreateBooleanValue(test=="paste-disabled"));
                    primary.Append(paste);
                }
                body.Insert(L"compact",primary);
                deliver(compact);
                expect(menus.visibleLevels==1&&!menu->prefetchPending&&app.callbacks.empty(),"Paste started extra worker");
                std::wstring pasteId,newId;
                for(auto const &[id,row]:menu->shellEntries){
                    if(Str(row,L"key")==L"paste")pasteId=id;
                    if(Str(row,L"key")==L"new")newId=id;
                }
                expect(pasteId.empty()==(test=="paste-absent"),"wrong Paste availability");
                auto hover=menus.levels[0].popup->contextHover;
                if(test=="paste-closed"){
                    menus.Close();hover(L"more");expect(app.callbacks.empty(),"closed menu prefetched");
                }else if(test=="paste-ok"||test=="paste-disabled"){
                    menus.Dispatch(0,pasteId);
                    if(test=="paste-disabled")expect(menu->live&&app.callbacks.empty(),"disabled Paste dispatched");
                    else{
                        auto q=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));
                        expect(Str(q,L"op")==L"clipboard"&&Str(q,L"action")==L"paste"&&Str(q,L"board")==L"owned-menu"&&
                               Num(q,L"x")==6&&Num(q,L"y")==3&&q.GetNamedArray(L"keys").Size()==0,"Paste location lost");
                    }
                }else if(test=="paste-new"){
                    menus.Dispatch(0,newId);
                    auto q=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));
                    expect(!menu->prefetchPending&&Str(q,L"action")==L"items"&&q.GetNamedArray(L"path").Stringify()==L"[42]","New lost compact table");
                }else if(test!="paste-absent"){
                    if(test=="paste-hover"){hover(L"more");hover(L"more");expect(menu->prefetchPending,"hover missed");}
                    menus.Dispatch(0,L"more");
                    expect(menu->prefetchPending&&app.callbacks.size()==1,"More lease missing or duplicated");
                    auto complete=JsonObject::Parse(full.Stringify());
                    complete.GetNamedObject(L"result").Insert(L"more",JsonArray::Parse(LR"([{"index":49,"label":"Owned extension"}])"));
                    deliver(complete);
                    expect(menus.visibleLevels==2&&Str(menu->entries.GetAt(0).GetObject(),L"label")==L"Owned extension","More lost full extension");
                }
                log<<test<<" PASS\n";
            }
            for(std::string test:{"full-new","full-more","full-retry","full-close","full-sort","full-outside"}){
                reset();
                auto menu=std::make_shared<NativeDesktopMenu>(*app.windows.front(),POINT{100,100});
                menu->requestId=Str(expected,L"requestId");
                menus.Begin({100,100},L"desktop",[menu](size_t depth,auto const &id){menu->ActionAt(depth,id);},[menu]{menu->Cancel();});
                menu->Root();auto stable=menu->rootEntries.Stringify();
                auto compact=JsonObject::Parse(full.Stringify());
                auto body=compact.GetNamedObject(L"result");
                body.Insert(L"optimizedFile",JsonValue::CreateBooleanValue(true));
                body.Insert(L"compact",JsonArray::Parse(LR"([{"key":"new","index":42,"submenu":true,"label":"New"}])"));
                body.Insert(L"more",JsonArray::Parse(LR"([{"index":2,"label":"Compact only"}])"));
                if(test!="full-new")menus.Dispatch(0,L"more");
                else {
                    auto hover=menus.levels[0].popup->contextHover;
                    hover(L"desktop-new");hover(L"more");hover(L"desktop-new");
                    expect(app.callbacks.size()==1,"duplicate background lease");
                }
                deliver(compact);
                expect(menu->prefetchPending&&app.callbacks.size()==1&&menus.visibleLevels==1,"compact offered as full menu");
                auto complete=JsonObject::Parse(full.Stringify());
                complete.GetNamedObject(L"result").Insert(L"more",JsonArray::Parse(LR"([{"index":2000043,"key":"modern","label":"Full extension"},{"index":2000044,"label":"Second extension"},{"key":"new","submenu":true,"index":2000050,"label":"New"}])"));
                if(test=="full-outside")menus.outsideQueued=true;
                if(test=="full-close")menus.Close();
                if(test=="full-sort")menus.Dispatch(0,L"desktop-sort");
                if(test=="full-retry"){
                    auto expired=JsonObject::Parse(complete.Stringify());Put(expired.GetNamedObject(L"result"),L"requestId",std::wstring(L"expired"));
                    deliver(expired);expect(app.callbacks.size()==1&&menus.visibleLevels==1,"stale full was accepted");
                }
                deliver(complete);
                expect(stable==menu->rootEntries.Stringify(),"full changed root");
                if(test=="full-outside")expect(menus.visibleLevels==1,"late full after outside click");
                else if(test=="full-close")expect(!menu->live&&!menus.visibleLevels,"late full reopens");
                else if(test=="full-sort")expect(menus.levels[0].opened==L"desktop-sort","full stole local focus");
                else if(test=="full-new"){
                    menus.Dispatch(0,L"desktop-new");
                    auto q=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));
                    expect(Str(q,L"action")==L"items"&&q.GetNamedArray(L"path").Stringify()==L"[42]","full replaced New identity");
                }else{
                    expect(menus.visibleLevels==2&&menu->entries.Size()==2&&Str(menu->entries.GetAt(0).GetObject(),L"label")==L"Full extension"&&Str(menu->entries.GetAt(1).GetObject(),L"label")==L"Second extension","full order or content");
                    menus.Dispatch(1,Str(menu->entries.GetAt(1).GetObject(),L"id"));
                    auto q=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));
                    expect(Str(q,L"action")==L"invoke"&&q.GetNamedArray(L"path").Stringify()==L"[2000044]","full index lost");
                }
                log<<test<<" PASS\n";
            }
            for(std::string test:{"local-sort","more-early","new-early","new-switch","new-dwell","cancel","stale","retry-new"}){
                reset();
                auto menu=std::make_shared<NativeDesktopMenu>(*app.windows.front(),POINT{100,100});
                menu->requestId=Str(expected,L"requestId");
                menus.Begin({100,100},L"desktop",[menu](size_t depth,auto const &id){menu->ActionAt(depth,id);},[menu]{menu->Cancel();});
                menu->Root();
                auto original=menu->rootEntries.Stringify();
                expect(menus.visibleLevels==1&&app.callbacks.empty(),"blank root must not contact Shell");
                auto &rows=menus.levels[0].popup->rows;
                auto newRow=std::find_if(rows.begin(),rows.end(),[](auto const &r){return r.id==L"desktop-new";});
                expect(newRow!=rows.end()&&newRow->mnemonic==L'w'&&newRow->enabled,"New mnemonic missing");
                auto response=JsonObject::Parse(full.Stringify());
                auto root=response.GetNamedObject(L"result");
                root.Insert(L"compact",JsonArray::Parse(LR"([{"key":"new","index":42,"submenu":true,"label":"New"}])"));
                if(test=="new-dwell"){
                    menus.levels[0].popup->hover=static_cast<int>(newRow-rows.begin());
                    menu->PrepareAt(0,L"desktop-new");
                }else if(test=="more-early")menus.Dispatch(0,L"more");
                else if(test!="local-sort")menus.Dispatch(0,L"desktop-new");
                if(test=="local-sort"||test=="new-switch"){
                    menus.Dispatch(0,L"desktop-sort");expect(menus.visibleLevels==2,"local sort blocked");
                }
                if(test=="cancel")menus.Close();
                if(test=="stale"||test=="retry-new")Put(root,L"requestId",std::wstring(L"expired"));
                if(test!="local-sort")deliver(response);
                else expect(app.callbacks.empty(),"local sort launched worker");
                expect(original==menu->rootEntries.Stringify(),"reply moved root rows");
                if(test=="retry-new"){
                    menus.Dispatch(1,L"retry");expect(menu->requestId!=Str(expected,L"requestId"),"retry reused lease");
                    Put(root,L"requestId",menu->requestId);deliver(response);
                }
                if(test=="cancel")expect(!menu->live&&!menus.visibleLevels,"reopened dismissed menu");
                else if(test=="new-early"||test=="new-dwell"||test=="retry-new"){
                    if(test=="new-dwell")menus.Dispatch(0,L"desktop-new");
                    expect(app.callbacks.size()==1,"missing or duplicate New lookup");
                    auto request=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));
                    expect(Str(request,L"action")==L"items"&&request.GetNamedArray(L"path").GetNumberAt(0)==42,"wrong live submenu index");
                    auto reply=JsonObject::Parse(LR"({"ok":true,"result":{"items":[{"index":5,"key":"document","label":"Owned template"}]}})");
                    deliver(reply);
                    expect(menu->path==std::vector<int>{42}&&menus.visibleLevels==2,"missing dynamic child");
                    auto id=Str(menu->entries.GetAt(0).GetObject(),L"id");
                    menus.Dispatch(1,id);
                    auto command=JsonObject::Parse(to_hstring(app.pipe.outgoing.back()));
                    expect(Str(command,L"action")==L"invoke"&&command.GetNamedArray(L"path").Stringify()==L"[42,5]","wrong explicit invoke");
                }else{
                    expect(app.callbacks.empty()&&menus.visibleLevels==2,"late query overwrote local action");
                    if(test=="stale")expect(menu->shellEntries.empty(),"stale id accepted");
                    if(test=="local-sort"||test=="new-switch")expect(menus.levels[0].opened==L"desktop-sort","sort replaced");
                }
                log<<test<<" PASS\n";
            }
            reset();
            for(std::string scenario:{"desktop-complete-first","file-complete-first","dismiss-pending-root","input-after-click"}){
                auto &window=*app.windows[0];
                try{
                    bool file=scenario=="file-complete-first";
                    if(file){
                        Tile item;item.key=L"item:owned";item.name=L"Owned file";
                        app.model.boards[0].tiles.push_back(item);
                        window.focusKey=item.key;window.selected={item.key};
                    }
                    auto menu=std::make_shared<NativeDesktopMenu>(window,POINT{100,100});
                    menu->requestId=Str(expected,L"requestId");
                    menus.Begin({100,100},L"desktop",[menu](size_t depth,auto const &id){menu->ActionAt(depth,id);},[menu]{menu->Cancel();});
                    auto shows=menus.levels.empty()?0:menus.levels[0].popup->shows;
                    menu->physical=true;menu->QueryRoot();
                    expect(menus.visibleLevels==0&&app.callbacks.size()==1,"a provisional first-level menu appeared before Shell replied");
                    if(scenario=="dismiss-pending-root")menus.Close();
                    if(scenario=="input-after-click")++app.inputEpoch;
                    deliver(JsonObject::Parse(full.Stringify()));
                    if(scenario=="dismiss-pending-root"||scenario=="input-after-click"){
                        expect(!menus.visibleLevels&&!menu->live,"late root reply reopened an expired menu");
                    }else{
                        expect(menus.visibleLevels==1&&menus.levels[0].popup->shows==shows+1&&!menu->shellEntries.empty(),
                               "complete first-level menu did not show exactly once");
                        auto const &rows=menus.levels[0].popup->rows;
                        auto offered=[&](std::wstring_view id){return std::any_of(rows.begin(),rows.end(),[&](auto const &row){return row.id==id&&row.enabled;});};
                        expect(offered(L"more")&&offered(L"native-direct")&&offered(L"grid-settings")==!file,
                               "complete menu lost its relevant Windows or desktop commands");
                    }
                    log<<scenario<<" PASS\n";
                }catch(hresult_error const &e){passed=false;log<<scenario<<" FAIL HRESULT 0x"<<std::hex<<static_cast<uint32_t>(e.code())<<std::dec<<" "<<to_string(e.message())<<"\n";}
                catch(std::exception const &e){passed=false;log<<scenario<<" FAIL "<<e.what()<<"\n";}
                reset();window.focusKey.clear();window.selected.clear();app.model.boards[0].tiles.clear();
            }
            for(std::string scenario:{"ready","pending","missing-more","invalid-row","stale-id","retry","close","navigate-away","empty","prefetch-error"}) {
                try {
                    auto menu=std::make_shared<NativeDesktopMenu>(*app.windows[0],POINT{100,100});
                    menu->requestId=Str(expected,L"requestId");
                    menus.Begin({100,100},L"desktop",[menu](size_t depth,auto const &id){menu->ActionAt(depth,id);},[menu]{menu->Cancel();});
                    menu->physical=true;menu->QueryRoot();
                    auto first=packets.HasKey(L"open")?packets.GetNamedObject(L"open"):JsonObject::Parse(full.Stringify());
                    if(!packets.HasKey(L"open"))first.GetNamedObject(L"result").Insert(L"optimizedFile",JsonValue::CreateBooleanValue(true));
                    deliver(first);
                    expect(menus.visibleLevels==1&&menu->prefetchPending,"first menu or prefetch missing");
                    auto stableRoot=menu->rootEntries.Stringify();
                    auto reply=JsonObject::Parse(preload.Stringify());
                    auto body=reply.GetNamedObject(L"result");
                    if(scenario=="missing-more" || scenario=="retry") {if(body.HasKey(L"more"))body.Remove(L"more");}
                    if(scenario=="invalid-row"){JsonArray invalid;invalid.Append(Text(L"not a menu row"));body.Insert(L"more",invalid);}
                    if(scenario=="stale-id")Put(body,L"requestId",std::wstring(L"expired"));
                    if(scenario=="empty")body.Insert(L"more",JsonArray{});
                    if(scenario=="prefetch-error"){reply.Insert(L"ok",JsonValue::CreateBooleanValue(false));reply.Insert(L"background",JsonValue::CreateBooleanValue(true));}
                    if(scenario=="close"){
                        menu->Cancel();deliver(reply);
                        expect(menus.visibleLevels==0&&!menu->live,"late preload reopened a dismissed menu");
                    }else if(scenario=="navigate-away"){
                        menus.Dispatch(0,L"more");menus.Dispatch(0,L"desktop-sort");
                        auto rows=menu->entries.Stringify();deliver(reply);
                        expect(menus.visibleLevels==2&&menu->entries.Stringify()==rows,"late preload replaced a different submenu");
                    }else{
                        if(scenario=="pending")menus.Dispatch(0,L"more");
                        deliver(reply);
                        if(scenario!="pending")menus.Dispatch(0,L"more");
                        bool cached=((scenario=="ready" || scenario=="pending")&&body.HasKey(L"more"))||scenario=="empty";
                        expect(app.callbacks.size()==(cached?0u:1u),"cache did not choose the expected request path");
                        if(scenario=="retry"){
                            deliver(reply);
                            expect(menus.visibleLevels==2&&Str(menu->entries.GetAt(0).GetObject(),L"id")==L"retry-more","missing retry row");
                            menus.Dispatch(1,L"retry-more");
                            deliver(reply);menus.Dispatch(1,L"retry-more");
                            expect(menus.visibleLevels==2&&app.callbacks.size()==1,"retries nested another submenu");
                        }
                        if(!cached)deliver(full);
                        expect(menus.visibleLevels==2&&!menu->optimized&&!menu->fullLoading,"More did not open");
                        expect(menu->rootEntries.Stringify()==stableRoot&&menus.levels[0].values.Stringify()==stableRoot,"Full query promoted commands into the first-level menu");
                        auto row=menu->entries.GetAt(0).GetObject();
                        if(scenario=="empty"){
                            expect(Str(row,L"id")==L"empty"&&!Bool(row,L"enabled",true),"empty More did not show its empty state");
                        }else{
                            auto offered=menu->shellEntries.at(Str(row,L"id"));
                            auto source=expected.GetNamedArray(L"more");
                            bool matches=std::any_of(source.begin(),source.end(),[&](auto const &entry){
                                auto item=entry.GetObject();
                                return Str(offered,L"key")==Str(item,L"key")&&Num(offered,L"index")==Num(item,L"index");
                            });
                            expect(matches,"More lost the Shell command identity");
                        }
                    }
                    log<<scenario<<" PASS\n";
                }catch(hresult_error const &e){passed=false;log<<scenario<<" FAIL HRESULT 0x"<<std::hex<<static_cast<uint32_t>(e.code())<<std::dec<<" "<<to_string(e.message())<<"\n";}
                catch(std::exception const &e){passed=false;log<<scenario<<" FAIL "<<e.what()<<"\n";}
                reset();
            }
            for(std::string scenario:{"root-failed","root-malformed","root-cancelled","root-retry","file-no-desktop-fallback"}){
                try{
                    auto menu=std::make_shared<NativeDesktopMenu>(*app.windows[0],POINT{100,100});
                    menu->requestId=Str(expected,L"requestId");
                    if(scenario=="file-no-desktop-fallback")menu->keys.Append(Text(L"owned-file"));
                    menus.Begin({100,100},L"desktop",[menu](size_t depth,auto const &id){menu->ActionAt(depth,id);},[menu]{menu->Cancel();});
                    menu->physical=true;menu->QueryRoot();JsonObject failure;failure.Insert(L"ok",JsonValue::CreateBooleanValue(false));
                    if(scenario=="root-malformed"){failure.Insert(L"ok",JsonValue::CreateBooleanValue(true));Put(failure,L"result",std::wstring(L"invalid"));}
                    if(scenario=="root-cancelled"){failure=JsonObject::Parse(full.Stringify());failure.GetNamedObject(L"result").Insert(L"cancelled",JsonValue::CreateBooleanValue(true));}
                    deliver(failure);
                    auto has=[&](std::wstring id){return std::any_of(menu->rootEntries.begin(),menu->rootEntries.end(),[&](auto const &value){return Str(value.GetObject(),L"id")==id;});};
                    expect(has(L"retry"),"failed desktop did not expose retry");
                    for(auto id:{L"desktop-refresh",L"desktop-new",L"desktop-display",L"desktop-personalize"})
                        expect(has(id)==(scenario!="file-no-desktop-fallback"),"desktop fallback missing or leaked into file menu");
                    expect(app.callbacks.empty()&&!menu->prefetchPending,"failed root started speculative polling");
                    if(scenario=="root-retry"){
                        auto old=menu->requestId;menus.Dispatch(0,L"retry");
                        expect(menu->requestId!=old&&app.callbacks.size()==1,"retry reused failed request lease");
                        auto repaired=JsonObject::Parse(full.Stringify());Put(repaired.GetNamedObject(L"result"),L"requestId",menu->requestId);deliver(repaired);
                        expect(!has(L"retry"),"successful retry retained failure row");
                        expect(!has(L"desktop-refresh"),"native refresh duplicated fallback refresh");
                    }else{
                        auto stable=menu->rootEntries.Stringify();menus.Dispatch(0,L"more");
                        expect(app.callbacks.size()==1,"failed root disabled explicit More read");deliver(full);
                        expect(menus.visibleLevels==2&&menu->rootEntries.Stringify()==stable,"More replaced fallback root");
                    }
                    log<<scenario<<" PASS\n";
                }catch(hresult_error const &e){passed=false;log<<scenario<<" FAIL HRESULT 0x"<<std::hex<<static_cast<uint32_t>(e.code())<<std::dec<<" "<<to_string(e.message())<<"\n";}
                catch(std::exception const &e){passed=false;log<<scenario<<" FAIL "<<e.what()<<"\n";}
                reset();
            }
            {
                NativeDesktopMenu menu(*app.windows[0],{100,100});
                menu.keys.Append(Text(L"item:owned-file"));
                menu.rootEntries=menu.Compact(JsonArray::Parse(LR"([
                    {"index":5,"key":"open","label":"打开"},
                    {"index":7,"key":"openas","label":"打开方式","submenu":true},
                    {"index":9,"key":"cut","label":"剪切"},
                    {"index":10,"key":"copy","label":"复制"},
                    {"index":13,"key":"properties","label":"属性","disabled":true}
                ])"));
                menu.moreEntries=JsonArray::Parse(LR"MENU([
                    {"index":2000001,"separator":true},
                    {"index":2000005,"key":"open","label":"打开(&O)"},
                    {"index":2000007,"key":"openas","label":"打开方式","submenu":true},
                    {"index":2000008,"key":"modern","label":"Owned extension","submenu":true},
                    {"index":2000009,"key":"cut","label":"剪切(&T)"},
                    {"index":2000010,"key":"copy","label":"复制(&C)"},
                    {"index":2000011,"separator":true},{"index":2000012,"separator":true},
                    {"index":2000013,"key":"properties","label":"属性(&R)"},
                    {"index":2000014,"separator":true}
                ])MENU");
                auto prior=menu.rootEntries.Stringify();
                auto rows=menu.MoreRows();
                expect(rows.Size()==3&&Str(rows.GetAt(1).GetObject(),L"control")==L"separator",
                       "More repeated compact commands or left dangling separators");
                expect(Num(menu.shellEntries.at(Str(rows.GetAt(0).GetObject(),L"id")),L"index")==2000008&&
                       Num(menu.shellEntries.at(Str(rows.GetAt(2).GetObject(),L"id")),L"index")==2000013,
                       "More lost a unique extension or enabled alternative from the full query");
                expect(menu.rootEntries.Stringify()==prior,"Filtering More changed the first level");
                log<<"more-only-additional-commands PASS\n";
            }
            // Lazy extension preparation shares the same request and command
            // identity with a later click; stale and failed replies never stick.
            auto childReply=[](){JsonObject reply,result;JsonArray items;JsonObject item;
                Put(item,L"index",7.);Put(item,L"label",std::wstring(L"Owned extension command"));
                items.Append(item);result.Insert(L"items",items);reply.Insert(L"result",result);
                reply.Insert(L"ok",JsonValue::CreateBooleanValue(true));return reply;};
            for(std::string scenario:{"child-ready","child-join","child-failure-retry","child-malformed-retry","child-close","child-new-lease","child-reset","child-concurrency","child-cap"}){
                try{
                    auto menu=std::make_shared<NativeDesktopMenu>(*app.windows[0],POINT{100,100});
                    int reads=0;bool accepted=false;
                    auto reader=[&](JsonObject const &reply){++reads;accepted=Bool(reply,L"ok");};
                    menu->Children({123});expect(app.callbacks.size()==1,"preparation missing");
                    if(scenario=="child-close"){
                        menu->Children({123},reader);menu->Cancel();deliver(childReply());
                        expect(!reads&&menu->preparedChildren.empty(),"closed selection retained or delivered a child");
                    }else if(scenario=="child-new-lease"){
                        menu->Children({123},reader);menu->requestId+=L"-new";
                        menu->ResetPreparedChildren();deliver(childReply());
                        expect(!reads&&menu->preparedChildren.empty(),"old child crossed the selection lease");
                    }else if(scenario=="child-reset"){
                        auto first=app.callbacks.begin()->first;menu->Children({123},reader);menu->ResetPreparedChildren();menu->Children({123},reader);
                        auto reply=childReply();Put(reply,L"id",static_cast<double>(first));app.Packet(to_string(reply.Stringify()));
                        expect(!reads&&menu->preparingChildren==1&&!menu->preparedChildren.at({123}).reply,"old reply crossed the menu reset");
                        deliver(childReply());expect(reads==1&&accepted&&!menu->preparingChildren,"new child failed after reset");
                    }else if(scenario=="child-concurrency"){
                        auto first=app.callbacks.begin()->first;menu->Children({124},reader);
                        expect(app.callbacks.size()==2&&menu->preparingChildren==2,"explicit navigation did not queue");
                        auto reply=childReply();Put(reply,L"id",static_cast<double>(first));app.Packet(to_string(reply.Stringify()));
                        menu->Children({125});expect(app.callbacks.size()==1&&menu->preparingChildren==1,"speculation queued behind another request");
                        deliver(childReply());expect(reads==1&&accepted&&!menu->preparingChildren,"explicit request failed after preparation");
                    }else if(scenario=="child-cap"){
                        deliver(childReply());for(int i=0;i<15;i++){menu->Children({200+i});deliver(childReply());}
                        menu->Children({300});expect(app.callbacks.empty()&&menu->preparedChildren.size()==16,"speculative cache exceeded 16 cascades");
                        menu->Children({300},reader);deliver(childReply());expect(reads==1&&accepted,"cache cap blocked an explicit click");
                    }else{
                        if(scenario!="child-ready")menu->Children({123},reader);
                        expect(app.callbacks.size()==1,"click duplicated an in-flight preparation");
                        auto reply=childReply();bool failure=scenario=="child-failure-retry"||scenario=="child-malformed-retry";
                        if(scenario=="child-failure-retry")reply.Insert(L"ok",JsonValue::CreateBooleanValue(false));
                        if(scenario=="child-malformed-retry")reply.GetNamedObject(L"result").Remove(L"items");
                        deliver(reply);
                        if(failure){expect(reads==1&&!accepted&&menu->preparedChildren.empty(),"invalid child poisoned the cache");menu->Children({123},reader);deliver(childReply());expect(reads==2&&accepted,"failed child could not retry");}
                        else{int before=reads;menu->Children({123},reader);expect(reads==before+1&&accepted&&app.callbacks.empty(),"ready child did not display from cache");
                            expect(Num(menu->preparedChildren.at({123}).reply.GetNamedObject(L"result").GetNamedArray(L"items").GetAt(0).GetObject(),L"index")==7,"cached child changed the command identity");}
                    }
                    log<<scenario<<" PASS\n";menu->Cancel();
                }catch(hresult_error const &e){passed=false;log<<scenario<<" FAIL HRESULT 0x"<<std::hex<<static_cast<uint32_t>(e.code())<<std::dec<<"\n";}
                catch(std::exception const &e){passed=false;log<<scenario<<" FAIL "<<e.what()<<"\n";}
                reset();
            }
            menus.Close(false);app.menus.reset();
        }catch(hresult_error const &e){passed=false;log<<"fixture error 0x"<<std::hex<<static_cast<uint32_t>(e.code())<<" "<<to_string(e.message())<<"\n";}
        catch(std::exception const &e){passed=false;log<<"fixture error "<<e.what()<<"\n";}
    });
    run.join();CloseDesktop(desk);
    return passed?0:1;
}
