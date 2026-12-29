#pragma once
struct FolderSortInputProbe{
    static LRESULT CALLBACK Proc(HWND hwnd,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR context){
        if(message==WM_LBUTTONDOWN||message==WM_LBUTTONUP)return reinterpret_cast<Window*>(context)->Message(message,w,l);
        return DefSubclassProc(hwnd,message,w,l);
    }
};
inline std::wstring FolderSortDesktopName(HDESK desktop){wchar_t name[256]{};DWORD bytes=0;if(!desktop||!GetUserObjectInformationW(desktop,UOI_NAME,name,sizeof(name),&bytes))return {};return name;}
inline int CheckFolderSortMenus(std::wstring const &output){
    std::filesystem::create_directories(output);int checks=0,images=0;std::string failure;JsonArray emitted;
    auto desktopName=L"MagicFolderSort-"+std::to_wstring(GetCurrentProcessId());auto desktop=CreateDesktopW(desktopName.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if(!desktop)return 2;
    std::thread run([&]{try{
        check_bool(SetThreadDesktop(desktop));check_hresult(OleInitialize(nullptr));struct Apartment{~Apartment(){winrt::clear_factory_cache();OleUninitialize();}}apartment;
        App app;app.graphics.Start();app.model.synthetic=true;app.model.preferences=JsonObject::Parse(LR"({"windowAnimations":true})");app.model.saverKnown=true;app.model.saverActive=false;app.popupCycles=1;app.model.revision=100;app.model.session=L"owned-sort-session";
        auto expect=[&](bool ok,char const *why){++checks;if(!ok)throw std::runtime_error(std::string(why)+" at "+std::to_string(checks));};
        auto input=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);expect(FolderSortDesktopName(GetThreadDesktop(GetCurrentThreadId()))==desktopName&&!FolderSortDesktopName(input).empty()&&FolderSortDesktopName(input)!=desktopName,"Test desktop is the input desktop");if(input)CloseDesktop(input);
        expect(NativeLucideAssets::Svg.contains(L"list-ordered"),"Sort button asset is not in the existing local library");
        for(auto mode:{L"custom",L"name",L"modified",L"type",L"size",L"manual",L"invalid"}){
            auto data=JsonObject::Parse(LR"({"syntheticIcons":true,"boards":[{"id":"parse","placements":[],"tiles":[{"key":"folder:parse","folderId":"parse","folderSort":{"mode":"custom","lastMode":"size","descending":true,"groupBy":"modified"}}]}]})");auto sort=data.GetNamedArray(L"boards").GetAt(0).GetObject().GetNamedArray(L"tiles").GetAt(0).GetObject().GetNamedObject(L"folderSort");Put(sort,L"mode",std::wstring(mode));Model parsed;parsed.Read(data);auto const &value=parsed.boards[0].tiles[0];
            expect(value.folderSortMode==(std::wstring(mode)==L"manual"||std::wstring(mode)==L"invalid"?L"custom":mode)&&value.folderSortLastMode==L"size"&&value.folderSortDescending&&value.folderGroupBy==L"modified","Folder sort parsing lost fields or accepted an invalid mode");
            Put(sort,L"lastMode",std::wstring(L"custom"));Put(sort,L"groupBy",std::wstring(L"date"));parsed.Read(data);expect(parsed.boards[0].tiles[0].folderSortLastMode==L"name"&&parsed.boards[0].tiles[0].folderGroupBy==L"none","Invalid fallback mode/group was not normalized");
        }
        Board board;board.id=L"owned-sort-board";board.stepX=board.stepY=96;Tile tile;tile.key=L"folder:owned-sort";tile.folder=L"owned-sort";tile.name=L"很长的文件夹名称 / Long folder title 0123456789";
        for(int n=0;n<3;++n){Tile item;item.key=L"item:"+std::to_wstring(n);item.name=L"文件 "+std::to_wstring(n);tile.items.push_back(item);}board.tiles={tile};board.positions[tile.key]={1,1,2,2};app.model.boards={board};
        app.windows.push_back(std::make_unique<Window>(app,board.id));auto &w=*app.windows.back();w.width=1000;w.height=700;w.panelRect={20,20,620,360};w.contentRect={40,84,600,340};w.columns=5;w.folderVisibleRows=2;
        auto c=app.graphics.compositor;w.root=c.CreateContainerVisual();w.pageLayer=c.CreateContainerVisual();w.root.Children().InsertAtTop(w.pageLayer);w.desktop=c.CreateSpriteVisual();w.pageLayer.Children().InsertAtTop(w.desktop);w.folderMotion=c.CreateContainerVisual();w.root.Children().InsertAtTop(w.folderMotion);w.panel=c.CreateSpriteVisual();w.folderMotion.Children().InsertAtTop(w.panel);w.scrim=c.CreateSpriteVisual();w.root.Children().InsertAtBottom(w.scrim);
        w.hwnd=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_NOREDIRECTIONBITMAP|WS_EX_TOOLWINDOW,L"STATIC",L"Owned folder sort",WS_POPUP,100,100,3000,2100,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);expect(w.hwnd&&!IsWindowVisible(w.hwnd),"Source fixture became visible");SetWindowLongPtrW(w.hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&w));w.providerState->hwnd=w.hwnd;SetWindowSubclass(w.hwnd,FolderSortInputProbe::Proc,1,reinterpret_cast<DWORD_PTR>(&w));
        auto &menus=Menus(app);auto &folder=app.model.boards[0].tiles[0];
        auto packets=[&](){std::vector<JsonObject> result;for(auto const &bytes:app.pipe.outgoing){auto packet=JsonObject::Parse(to_hstring(bytes));if(Str(packet,L"op")==L"folder-sort")result.push_back(packet);else expect(Str(packet,L"op")==L"telemetry","Menu emitted an unrelated business action");}app.pipe.outgoing.clear();app.callbacks.clear();return result;};
        auto options=[&](bool expanded){return menus.levels[expanded?0:1].values;};
        auto groupOptions=[&](JsonArray const &rows){for(auto const &value:rows){auto row=value.GetObject();if(Str(row,L"id")==L"folder-sort-group")return row.GetNamedArray(L"children");}return JsonArray{};};
        auto open=[&](bool expanded){
            menus.Close(false,true);w.folderId=expanded?folder.folder:L"";w.focusKey=expanded?folder.items.empty()?L"":folder.items[0].key:folder.key;w.selected={w.focusKey};w.closing=w.dragging=w.renaming=false;
            if(expanded){auto h=NativeFolderSort::Header(w.panelRect);POINT point{LONG(std::lround((h.sort.left+h.sort.right)*w.dpi/192)),LONG(std::lround((h.sort.top+h.sort.bottom)*w.dpi/192))};SendMessageW(w.hwnd,WM_LBUTTONDOWN,0,MAKELPARAM(point.x,point.y));}
            else{NativeDesktopMenu::Open(w,{400,400});menus.Dispatch(0,L"folder-sort");}
            expect(menus.visibleLevels==(expanded?1u:2u),"Actual button/root cascade did not reveal sorting options");return expanded?0u:1u;
        };
        std::vector<std::wstring> actions{L"folder-sort-mode:name",L"folder-sort-mode:modified",L"folder-sort-mode:type",L"folder-sort-mode:size",L"folder-sort-ascending",L"folder-sort-descending",L"folder-sort-mode:custom",L"folder-sort-group:none",L"folder-sort-group:type",L"folder-sort-group:modified"};
        for(float dpi:{96.f,144.f,192.f,288.f}){
            w.dpi=dpi;auto h=NativeFolderSort::Header(w.panelRect);
            expect(h.title.right+10==h.sort.left&&h.sort.right+8==h.close.left&&h.close.right==w.panelRect.right-24,"Header controls lost uniform spacing");
            w.folderId=folder.folder;w.renameKey=folder.key;auto name=w.RenameBounds();expect(memcmp(&name,&h.title,sizeof(name))==0,"Rename area overlaps sort or close");
            for(auto const &mode:{L"custom",L"name",L"modified",L"type",L"size"})for(bool descending:{false,true}){
                folder.folderSortMode=mode;folder.folderSortLastMode=L"size";folder.folderSortDescending=descending;folder.folderGroupBy=L"type";
                JsonArray first;
                for(bool expanded:{false,true}){
                    auto depth=open(expanded);auto rows=options(expanded);if(!expanded)first=rows;else expect(rows.Stringify()==first.Stringify(),"Two entries projected different options or checkmarks");
                    int modeChecks=0,directionChecks=0,groupChecks=0;
                    for(auto const &value:rows){auto row=value.GetObject();auto id=Str(row,L"id");if(id.starts_with(L"folder-sort-mode:")&&Bool(row,L"checked")){++modeChecks;expect(id==std::wstring(L"folder-sort-mode:")+mode,"Wrong active sort mode");}if((id==L"folder-sort-ascending"||id==L"folder-sort-descending")&&Bool(row,L"checked")){++directionChecks;expect((id==L"folder-sort-descending")==descending,"Wrong active direction");}}
                    for(auto const &value:groupOptions(rows))if(Bool(value.GetObject(),L"checked")){++groupChecks;expect(Str(value.GetObject(),L"id")==L"folder-sort-group:type","Wrong active grouping");}
                    expect(modeChecks==1&&directionChecks==(std::wstring(mode)==L"custom"?0:1)&&groupChecks==1,"Radio choices are missing or duplicated");
                    auto before=app.pipe.outgoing.size();auto choose=menus.choose;choose(depth+1,L"folder-sort-group:none");choose(depth,L"folder-sort-mode:forged");expect(app.pipe.outgoing.size()==before,"Unrevealed or undeclared leaf was accepted");packets();
                }
            }
            for(auto const &action:actions){
                JsonObject first{nullptr};
                for(bool expanded:{false,true}){
                    folder.folderSortMode=L"custom";folder.folderSortLastMode=L"size";folder.folderSortDescending=true;folder.folderGroupBy=L"type";app.model.revision=100;
                    auto depth=open(expanded);if(action.starts_with(L"folder-sort-group:")){menus.Dispatch(depth,L"folder-sort-group");++depth;}
                    menus.Dispatch(depth,action);auto requests=packets();expect(requests.size()==1&&menus.visibleLevels==0,"Choice did not emit exactly one request and close the cascade");auto packet=requests[0];
                    expect(Str(packet,L"board")==board.id&&Str(packet,L"folder")==folder.folder&&Num(packet,L"menuRevision")==100&&Num(packet,L"revision")==100,"Sort command lost its target or captured revision");
                    auto expectedMode=action.starts_with(L"folder-sort-mode:")?action.substr(17):action.starts_with(L"folder-sort-group:")?L"custom":L"size";
                    expect(Str(packet,L"mode")==expectedMode,"Direction from custom did not restore lastMode");
                    expect(folder.folderSortMode==L"custom"&&folder.folderGroupBy==L"type"&&folder.items.size()==3,"Renderer optimistically reordered or changed folder data");
                    if(!expanded)first=packet;else for(auto key:{L"op",L"board",L"folder",L"menuRevision",L"mode",L"descending",L"groupBy"})expect(packet.Lookup(key).Stringify()==first.Lookup(key).Stringify(),"Two entries emitted different commands");
                    JsonObject record;Put(record,L"entry",std::wstring(expanded?L"expanded":L"collapsed"));Put(record,L"action",action);record.Insert(L"request",packet);emitted.Append(record);
                }
            }
            // Real physical anchor conversion; the menu independently selects
            // its target monitor DPI and clamps to that monitor's work area.
            open(true);auto header=NativeFolderSort::Header(w.panelRect);POINT expected{LONG(std::lround(header.sort.right*dpi/96)),LONG(std::lround((header.sort.bottom+6)*dpi/96))};ClientToScreen(w.hwnd,&expected);
            expect(menus.origin.x==expected.x&&menus.origin.y==expected.y&&menus.rootAlignX==L"End","Expanded menu anchor ignored source DPI or button edge");
            auto popupBounds=menus.levels[0].popup->ContentScreenRect();MONITORINFO monitor{sizeof(monitor)};expect(GetMonitorInfoW(MonitorFromPoint(menus.origin,MONITOR_DEFAULTTONEAREST),&monitor)&&popupBounds.left>=monitor.rcWork.left&&popupBounds.right<=monitor.rcWork.right&&popupBounds.top>=monitor.rcWork.top&&popupBounds.bottom<=monitor.rcWork.bottom,"Sort popup escaped target work area");
            for(bool dark:{false,true}){
                auto &popup=*menus.levels[0].popup;popup.dark=dark;popup.dpi=dpi;popup.materialPreview=true;
                auto suffix=std::wstring(dark?L"dark-":L"light-")+std::to_wstring(int(dpi));
                AppearancePng(app.graphics,output+L"/sort-menu-"+suffix+L".png",popup.width,popup.height,dpi,[&](auto dc){NativePaint p(dc,app.graphics,dark);p.Fill({0,0,popup.width,popup.height},D2D1::ColorF(dark?0x27333f:0xb4d9f1));popup.PaintContext(dc);});++images;
                Preview70Theme::systemDark=dark;AppearancePng(app.graphics,output+L"/folder-header-"+suffix+L".png",600,110,dpi,[&](auto dc){NativePaint p(dc,app.graphics,dark);p.Fill({0,0,600,110},D2D1::ColorF(dark?0x27333f:0xb4d9f1));w.PaintFolder(dc);});++images;
            }
            menus.Close(false,true);packets();
        }
        w.dpi=96;Preview70Theme::systemDark=false;
        for(bool expanded:{false,true}){
            auto depth=open(expanded);auto stale=menus.choose;auto currentDepth=open(expanded);auto before=app.pipe.outgoing.size();stale(depth,L"folder-sort-mode:name");expect(menus.visibleLevels>0&&app.pipe.outgoing.size()==before,"Old menu generation operated a newer cascade");
            app.model.revision=101;menus.Dispatch(currentDepth,L"folder-sort-mode:modified");auto old=packets();expect(old.size()==1&&Num(old[0],L"menuRevision")==100&&Num(old[0],L"revision")==101,"Transport revision replaced old menu snapshot");JsonObject record;Put(record,L"entry",std::wstring(expanded?L"expanded-stale":L"collapsed-stale"));record.Insert(L"request",old[0]);emitted.Append(record);app.model.revision=100;
        }
        auto items=folder.items;folder.items.clear();auto empty=open(true);menus.Dispatch(empty,L"folder-sort-mode:name");expect(packets().size()==1,"Empty folder cannot configure future sorting");folder.items=items;
        w.folderId.clear();w.focusKey=folder.key;w.selected={folder.key};w.dragging=true;NativeDesktopMenu::Open(w,{400,400});menus.Dispatch(0,L"folder-sort");expect(menus.visibleLevels==1&&packets().empty(),"Disabled sorting entry opened or submitted");menus.Close(false,true);w.dragging=false;
        open(true);auto before=app.pipe.outgoing.size();w.closing=true;menus.Dispatch(0,L"folder-sort-mode:name");expect(app.pipe.outgoing.size()==before,"Closing folder accepted sorting");w.closing=false;menus.Close(false,true);
        // Removal after opening must not retarget a different folder or parent.
        open(true);folder.folder=L"replacement-folder";menus.Dispatch(0,L"folder-sort-mode:name");expect(packets().empty(),"Removed target was silently retargeted");folder.folder=L"owned-sort";
        // The shared cascade keeps a retiring child while its replacement enters.
        app.popupCycles=0;open(true);auto header=NativeFolderSort::Header(w.panelRect);POINT click{LONG((header.sort.left+header.sort.right)/2),LONG((header.sort.top+header.sort.bottom)/2)},screen=click;ClientToScreen(w.hwnd,&screen);
        auto &popup=*menus.levels[0].popup;expect(NativePopup::Proc(popup.hwnd,WM_NCHITTEST,0,MAKELPARAM(screen.x,screen.y))==HTTRANSPARENT,"Menu shadow gutter intercepts the originating button release");
        SendMessageW(w.hwnd,WM_LBUTTONUP,0,MAKELPARAM(click.x,click.y));expect(menus.visibleLevels==1&&packets().empty()&&!w.pressed&&!w.dragging,"Button release closed the menu or started a file gesture");
        open(false);auto parent=menus.levels[0].popup.get();menus.levels[0].values.Append(NativeFolderSort::Row(L"other-submenu",L"其它检查菜单",true,false,L"submenu"));auto alternate=menus.levels[0].values.GetAt(menus.levels[0].values.Size()-1).GetObject();JsonArray child;child.Append(NativeFolderSort::Row(L"owned-no-op",L"无操作",true));alternate.Insert(L"children",child);
        auto oldChild=menus.levels[1].popup.get();menus.Dispatch(0,L"other-submenu");expect(parent==menus.levels[0].popup.get()&&menus.visibleLevels==2&&menus.levels[1].popup.get()!=oldChild&&!menus.retiring.empty()&&menus.retiring.back()->dismissing&&menus.levels[1].popup->opening,"Sibling submenu did not reuse parallel native exit/entry motion");
        expect(bool(menus.retiring.back()->popupRoot.TryGetAnimationController(L"Opacity"))&&bool(menus.levels[1].popup->popupRoot.TryGetAnimationController(L"Opacity")),"Parallel fade graphs are missing");
        menus.Close(false,true);expect(!menus.visibleLevels&&menus.retiring.empty(),"Immediate teardown retained retiring menus");packets();
        RemoveWindowSubclass(w.hwnd,FolderSortInputProbe::Proc,1);DestroyWindow(w.hwnd);w.hwnd=nullptr;app.menus.reset();app.windows.clear();
        input=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);expect(!FolderSortDesktopName(input).empty()&&FolderSortDesktopName(input)!=desktopName,"Input desktop changed during checks");if(input)CloseDesktop(input);
        std::ofstream(std::filesystem::path(output)/L"sort-commands.json")<<to_string(emitted.Stringify());
    }catch(hresult_error const &e){failure="HRESULT "+std::to_string(e.code().value)+" "+to_string(e.message());}catch(std::exception const &e){failure=e.what();}});
    run.join();CloseDesktop(desktop);if(!failure.empty()){std::ofstream(std::filesystem::path(output)/L"failure.txt")<<failure;return 1;}
    std::ofstream(std::filesystem::path(output)/L"checks.json")<<"{\"allPass\":true,\"checks\":"<<checks<<",\"images\":"<<images<<",\"commands\":"<<emitted.Size()<<",\"userDesktopActivated\":false,\"backendConnected\":false,\"scope\":\"Actual declaration/cascade dispatch and expanded button WM_LBUTTONDOWN on an unswitched private desktop; own data and native geometry gallery only\"}";return 0;
}
