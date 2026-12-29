// Included inside CheckMixedSelection: inspect its existing disconnected pipe
// seam without adding a product request interceptor or keyboard hook.
{
    int keyChecks=0,missingIntent=0;JsonArray keyPackets;JsonObject keyReport;
    auto keyCheck=[&](bool ok,char const *why){++keyChecks;if(!ok)throw std::runtime_error(why);};
    struct KeyboardRestore{BYTE saved[256]{};KeyboardRestore(){if(!GetKeyboardState(saved))throw_last_error();}~KeyboardRestore(){SetKeyboardState(saved);}} restore;
    try{
        app.model.components=true;app.model.cardData=JsonObject{};
        JsonObject keyReplies;auto replyFile=std::filesystem::path(output)/L"delete-menu-replies.json";if(std::filesystem::exists(replyFile)){keyCheck(std::filesystem::file_size(replyFile)<=1024*1024,"Owned menu replay is oversized");std::ifstream f(replyFile);std::string raw((std::istreambuf_iterator<char>(f)),{});keyReplies=JsonObject::Parse(to_hstring(raw));}
        auto take=[&](){std::vector<JsonObject> result;for(auto const &raw:app.pipe.outgoing){auto p=JsonObject::Parse(to_hstring(raw));if(Str(p,L"op")==L"context-menu")result.push_back(p);}app.pipe.outgoing.clear();return result;};
        for(auto const &name:{L"file-delete",L"file-shift",L"multi-delete",L"multi-shift",L"directory-shift",L"shortcut-shift",L"file-shift-no",L"file-shift-escape",L"multi-shift-no",L"multi-shift-escape",L"files-folders-links-shift",L"card-shift",L"virtual-folder-shift",L"mixed-shift",L"disabled-shift"}){
            std::wstring test=name;bool shift=test.find(L"shift")!=test.npos,card=test==L"card-shift",folder=test==L"virtual-folder-shift",mixed=test==L"mixed-shift",multi=test.starts_with(L"multi");
            Board b;b.id=L"owned-delete";b.pageId=L"page";b.gridColumns=14;b.gridRows=9;b.stepX=b.stepY=96;
            Tile t;t.key=card?L"card:0":folder?L"folder:0":L"item:0";t.name=L"Owned delete fixture";t.target=L"C:\\Owned\\only-fixture.txt";t.isFolder=test==L"directory-shift";if(test==L"shortcut-shift")t.target=L"C:\\Owned\\only-fixture.lnk";if(card)t.card=JsonObject::Parse(LR"({"type":"system.clock","columns":2,"rows":2})");if(folder)t.folder=L"owned-virtual";b.tiles={t};b.positions[t.key]={0,0,2,2};
            if(multi||mixed){auto next=t;next.key=mixed?L"card:1":L"item:1";if(mixed)next.card=JsonObject::Parse(LR"({"type":"system.clock","columns":2,"rows":2})");b.tiles.push_back(next);b.positions[next.key]={3,0,2,2};}
            if(test==L"files-folders-links-shift")for(int i=1;i<3;i++){auto next=t;next.key=L"item:"+std::to_wstring(i);b.tiles.push_back(next);b.positions[next.key]={i*3,0,2,2};}
            app.model.boards={b};app.callbacks.clear();app.pipe.outgoing.clear();
            auto owner=std::make_unique<Window>(app,b.id);auto &w=*owner;app.windows.push_back(std::move(owner));w.width=1000;w.height=700;w.dpi=96;
            w.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_NOREDIRECTIONBITMAP|WS_EX_TOOLWINDOW,L"STATIC",L"Owned delete key target",WS_POPUP,-30000,-30000,1000,700,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);keyCheck(w.hwnd&&!IsWindowVisible(w.hwnd),"Delete key fixture must stay off the input desktop");SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&w));w.Initialize();
            auto keyProc=+[](HWND h,UINT m,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data)->LRESULT{if(m==WM_KEYDOWN)return reinterpret_cast<Window*>(data)->Message(m,wp,lp);return DefSubclassProc(h,m,wp,lp);};SetWindowSubclass(w.hwnd,keyProc,79,reinterpret_cast<DWORD_PTR>(&w));
            for(auto const &item:b.tiles)w.selected.insert(item.key);w.focusKey=t.key;
            BYTE state[256]{};state[VK_SHIFT]=shift?0x80:0;state[VK_LSHIFT]=state[VK_SHIFT];keyCheck(SetKeyboardState(state)!=FALSE,"Could not set the private thread's logical key state");keyCheck(bool(GetKeyState(VK_SHIFT)&0x8000)==shift,"Logical Shift state did not reach the key handler");
            SendMessageW(w.hwnd,WM_KEYDOWN,VK_DELETE,1);
            // Release before the asynchronous Shell reply. Intent must have
            // been captured at keydown, not sampled later in a worker.
            ZeroMemory(state,sizeof(state));SetKeyboardState(state);auto opened=take();bool physical=!card&&!folder&&!mixed;
            if(physical){
                keyCheck(opened.size()==1&&Str(opened[0],L"action")==L"open","Delete key did not request the leased Shell menu");auto pending=app.callbacks.find(static_cast<long long>(Num(opened[0],L"id")));keyCheck(pending!=app.callbacks.end(),"Shell open callback missing");
                JsonObject row=JsonObject::Parse(LR"({"key":"delete","verb":"delete","label":"删除","index":0,"submenu":false,"disabled":false})");if(auto actual=keyReplies.TryLookup(test);actual&&actual.ValueType()==JsonValueType::Object)row=actual.GetObject();row.Insert(L"disabled",JsonValue::CreateBooleanValue(test==L"disabled-shift"));JsonArray rows;rows.Append(row);
                JsonObject response,result;Put(result,L"requestId",Str(opened[0],L"requestId"));result.Insert(L"compact",rows);result.Insert(L"more",JsonArray{});response.Insert(L"ok",JsonValue::CreateBooleanValue(true));response.Insert(L"result",result);auto callback=std::move(pending->second);app.callbacks.erase(pending);callback(response);auto invoked=take();
                auto found=std::find_if(invoked.begin(),invoked.end(),[](auto const &p){return Str(p,L"action")==L"invoke";});
                if(test==L"disabled-shift")keyCheck(found==invoked.end(),"Disabled delete command was invoked");
                else{keyCheck(found!=invoked.end(),"Automatic delete did not invoke the offered command");keyCheck(found->GetNamedArray(L"keys").Size()==b.tiles.size(),"Delete lost a selected file");++keyChecks;if(Bool(*found,L"permanentDelete")!=shift)++missingIntent;JsonObject log;Put(log,L"name",test);log.Insert(L"expectedPermanent",JsonValue::CreateBooleanValue(shift));log.Insert(L"request",*found);keyPackets.Append(log);}
            }else keyCheck(opened.empty(),"Virtual/card/mixed deletion entered the physical Shell route");
            Menus(app).Close(false,true);take();app.callbacks.clear();w.providerState->alive=false;RemoveWindowSubclass(w.hwnd,keyProc,79);SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,0);w.ReleaseSurfaces(false);if(w.target)w.target.Root(nullptr);w.target=nullptr;auto hwnd=w.hwnd;w.hwnd=nullptr;DestroyWindow(hwnd);app.windows.clear();
        }
        keyReport.Insert(L"allPass",JsonValue::CreateBooleanValue(missingIntent==0));
    }catch(std::exception const &e){Put(keyReport,L"error",std::wstring(to_hstring(e.what())));keyReport.Insert(L"allPass",JsonValue::CreateBooleanValue(false));}catch(hresult_error const &e){Put(keyReport,L"error",std::wstring(e.message()));keyReport.Insert(L"allPass",JsonValue::CreateBooleanValue(false));}
    Put(keyReport,L"checks",keyChecks);Put(keyReport,L"missingPermanentIntent",missingIntent);keyReport.Insert(L"packets",keyPackets);Put(keyReport,L"scope",std::wstring(L"Actual owned HWND WM_KEYDOWN, thread-local Shift, delayed leased-menu reply, final App::Request bytes; disconnected peer, no physical key injection or file operation"));std::ofstream(std::filesystem::path(output)/L"delete-keys.json")<<to_string(keyReport.Stringify());
    if(!keyReport.GetNamedBoolean(L"allPass",false))return 1;
}
