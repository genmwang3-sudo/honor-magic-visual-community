#pragma once
// Disconnected model and private-desktop HWNDs only. No Shell drop, real input,
// files, clipboard or live desktop state are used by this fixture.
inline int CheckMixedSelection(std::wstring const &output){
    std::filesystem::create_directories(output);int checks=0;std::string phase;JsonArray commands;
    auto expect=[&](bool ok,char const *message){++checks;if(!ok){std::ofstream file(std::filesystem::path(output)/L"failure.txt");file<<checks<<" "<<phase<<" "<<message;throw std::runtime_error(message);}};
    App app;app.graphics.Start();app.model.synthetic=true;app.model.desktopRuntime=true;
    app.model.session=L"owned-mixed";app.model.revision=12;app.model.preferences=JsonObject{};app.model.cardData=JsonObject{};
    app.model.saverKnown=true;app.model.saverActive=true;
    #include "native-delete-key-checks.inc"
    for(float dpi:{96.f,144.f,192.f,288.f}){
        Board source;source.id=L"source";source.pageId=L"source-page";source.gridColumns=20;source.gridRows=14;source.stepX=source.stepY=96;
        Tile file;file.key=L"item:file";file.name=L"File";file.target=L"C:/Owned/file.txt";
        Tile folder;folder.key=L"folder:folder";folder.folder=L"folder";folder.name=L"Folder";folder.items={file};
        Tile card;card.key=L"card:card";card.card=JsonObject::Parse(LR"({"type":"system.clock","columns":3,"rows":2})");
        source.tiles={file,folder,card};source.positions={{file.key,{0,0,1,1}},{folder.key,{2,0,2,3}},{card.key,{5,0,3,2}}};
        app.model.boards={source};auto owned=std::make_unique<Window>(app,source.id);auto &w=*owned;app.windows.push_back(std::move(owned));w.dpi=dpi;w.width=1920;w.height=1344;
        w.root=app.graphics.compositor.CreateContainerVisual();w.marquee=true;w.pressedPoint={0,0};w.MarqueePreview(790,300);
        expect(w.selected==std::set<std::wstring>{file.key,folder.key,card.key},"Marquee did not select files, folders and cards together");
        w.marquee=false;w.MarqueePreview();w.root=nullptr;
        w.hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"Owned mixed drop",WS_POPUP,-30000,-30000,1920,1344,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        w.providerState->hwnd=w.hwnd;SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&w));
        expect(w.hwnd&&!IsWindowVisible(w.hwnd),"Mixed drop host became a visible desktop");
        for(auto const &anchor:{file.key,folder.key,card.key}){
            phase=winrt::to_string(anchor)+" dpi="+std::to_string(dpi);w.selected={file.key,folder.key,card.key};
            auto payload=w.DragPayload(anchor);auto keys=payload.GetNamedArray(L"keys");
            expect(keys.Size()==3,"Mixed selection was filtered by the anchor type");
            std::set<std::wstring> actual;for(auto const &key:keys)actual.insert(std::wstring(key.GetString()));
            expect(actual==w.selected&&Str(payload,L"anchor")==anchor,"The whole selection or its anchor changed");
            auto placements=payload.GetNamedArray(L"placements");expect(placements.Size()==3,"Mixed geometry was omitted");
            for(auto const &value:placements){auto row=value.GetObject();auto expected=source.positions.at(Str(row,L"key"));expect(Num(row,L"x")==expected.x&&Num(row,L"y")==expected.y&&Num(row,L"w")==expected.w&&Num(row,L"h")==expected.h,"Captured member dimensions or relative position changed");}
            expect(w.DragFiles(payload).empty(),"Mixed gesture exported a partial file list");
            com_ptr<TrialData> data;data.attach(new TrialData(payload,w.DragFiles(payload)));
            FORMATETC fileFormat{CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL},privateFormat{DragFormat(),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
            expect(data->QueryGetData(&fileFormat)!=S_OK&&data->QueryGetData(&privateFormat)==S_OK,"Mixed OLE data advertised files or lost the private group format");
            expect(w.DropContainerTarget(payload,250,50)==nullptr,"Mixed gesture entered a folder or physical file transfer");
            w.folderId=folder.folder;w.panelRect={20,20,850,500};w.contentRect={40,90,830,480};
            expect(!w.CanDrop(payload,400,200,false),"Mixed group could be partially inserted into a folder");w.folderId.clear();
            auto origin=source.positions.at(anchor);float x=(origin.x+2)*96.f,y=(origin.y+5)*96.f;
            auto plan=w.DropPlaces(payload,x,y,false);expect(plan.size()==3&&w.CanDrop(payload,x,y,false),"Mixed placement was rejected or reduced to its anchor");
            auto anchorIndex=std::find_if(keys.begin(),keys.end(),[&](auto const &value){return std::wstring(value.GetString())==anchor;})-keys.begin();
            auto destination=plan[anchorIndex];
            for(UINT i=0;i<keys.Size();++i){auto rect=source.positions.at(std::wstring(keys.GetAt(i).GetString()));expect(plan[i].x-destination.x==rect.x-origin.x&&plan[i].y-destination.y==rect.y-origin.y&&plan[i].w==rect.w&&plan[i].h==rect.h,"Drop plan lost group geometry");}
            POINT pointer{static_cast<LONG>(std::lround(x*dpi/96)),static_cast<LONG>(std::lround(y*dpi/96))};ClientToScreen(w.hwnd,&pointer);
            DWORD effect=0;w.Drop(payload,{pointer.x,pointer.y},&effect,0,DROPEFFECT_MOVE);
            expect(effect==DROPEFFECT_MOVE&&!app.pipe.outgoing.empty(),"Mixed release did not dispatch a layout move");
            auto request=JsonObject::Parse(winrt::to_hstring(app.pipe.outgoing.back()));auto sent=request.GetNamedObject(L"drag");
            expect(Str(request,L"op")==L"move"&&Str(request,L"destinationFolder").empty()&&sent.GetNamedArray(L"keys").Size()==3&&Str(sent,L"anchor")==anchor,"Serialized move lost members or became a file transaction");
            expect(w.pendingDragKeys==w.selected,"Pending feedback hid only part of the group");commands.Append(request);
            auto callback=std::move(app.callbacks.at(app.nextId));app.callbacks.erase(app.nextId);callback(JsonObject::Parse(LR"({"ok":false})"));
            bool unchanged=app.model.boards[0].positions.size()==source.positions.size();
            for(auto const &[key,rect]:source.positions){auto current=app.model.boards[0].positions.at(key);unchanged=unchanged&&current.x==rect.x&&current.y==rect.y&&current.w==rect.w&&current.h==rect.h;}
            expect(w.pendingDragKeys.empty()&&unchanged,"Rejected move changed the source layout or left hidden members");
            app.pipe.outgoing.clear();app.callbacks.clear();
        }
        w.selected={file.key};auto files=w.DragPayload(file.key);auto paths=w.DragFiles(files);
        expect(paths==std::vector<std::wstring>{file.target},"Ordinary file drag lost its Windows format");
        com_ptr<TrialData> fileData;fileData.attach(new TrialData(files,paths));FORMATETC format{CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
        expect(fileData->QueryGetData(&format)==S_OK,"Ordinary file drag no longer advertised CF_HDROP");
        for(bool virtualEntry:{false,true}){
            Tile missing=file;missing.key=L"item:missing";missing.target.clear();missing.isVirtual=virtualEntry;app.model.boards[0].tiles.push_back(missing);w.selected={file.key,missing.key};
            expect(w.DragFiles(w.DragPayload(file.key)).empty(),"Invalid or virtual file member was silently omitted from external data");app.model.boards[0].tiles.pop_back();
        }
        w.selected.clear();for(int i=0;i<20;++i){Tile extra;extra.key=L"card:many-"+std::to_wstring(i);extra.card=card.card;app.model.boards[0].tiles.push_back(extra);app.model.boards[0].positions[extra.key]={i,8,1,1};w.selected.insert(extra.key);}
        expect(w.DragPayload(L"card:many-0").GetNamedArray(L"keys").Size()==20,"Visual capture limit truncated business group members");
        w.providerState->alive=false;DestroyWindow(w.hwnd);w.hwnd=nullptr;app.windows.clear();app.pipe.outgoing.clear();app.callbacks.clear();
    }
    std::ofstream packets(std::filesystem::path(output)/L"commands.json");packets<<winrt::to_string(commands.Stringify());
    std::ofstream report(std::filesystem::path(output)/L"checks.json");report<<"{\"allPass\":true,\"checks\":"<<checks<<",\"connectedAdapter\":false,\"realInputSent\":false,\"realFileOperations\":false}";return 0;
}
