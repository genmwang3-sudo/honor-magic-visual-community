#pragma once
// Owned data and hidden windows only. No real input, application launch or desktop takeover.
inline int CheckNov08Features(std::wstring const &output){
    std::filesystem::create_directories(output);App app;app.graphics.Start();app.model.synthetic=true;
    int checks=0;auto check=[&](bool pass,char const *name){if(!pass){std::ofstream failure(std::filesystem::path(output)/L"failure.txt");failure<<name;throw std::runtime_error(name);}++checks;std::ofstream trace(std::filesystem::path(output)/L"progress.txt");trace<<checks<<" "<<name;};
    app.model.Read(JsonObject::Parse(LR"({"revision":1,"components":true,"syntheticIcons":true,"boards":[{"id":"owned","pageId":"p1","projection":{"originX":0,"originY":0,"stepX":96,"stepY":96},"placements":[{"key":"folder:f","x":1,"y":1,"w":2,"h":2}],"tiles":[{"key":"folder:f","name":"Owned folder","folderId":"f","showItemCount":false,"showFolderName":false,"items":[{"key":"item:app","name":"App","target":"C:/Owned/app.exe"},{"key":"item:dir","name":"Folder","target":"C:/Owned/folder","isFolder":true}]}]}]})"));
    app.windows.push_back(std::make_unique<Window>(app,L"owned"));auto &window=*app.windows.back();window.width=800;window.height=600;window.dpi=96;window.root=app.graphics.compositor.CreateContainerVisual();window.pageLayer=app.graphics.compositor.CreateContainerVisual();window.root.Children().InsertAtTop(window.pageLayer);
    window.hwnd=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"Owned feature fixture",WS_POPUP,0,0,800,600,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    window.everShown=true;check(window.hwnd!=nullptr,"hidden fixture window");auto tile=window.Find(L"folder:f");check(tile&&!tile->showItemCount&&!tile->showFolderName&&tile->DesktopCaption().empty(),"hidden name and count survive native snapshot");
    window.Select(L"folder:f");NativeDesktopMenu menu(window,{});JsonArray rows;menu.Extras(rows);
    auto countLabel=[&]{for(auto const &v:rows)if(Str(v.GetObject(),L"id")==L"folder-count")return Str(v.GetObject(),L"label");return std::wstring{};};
    check(countLabel()==L"显示文件数量","hidden count menu action");app.model.boards[0].tiles[0].showItemCount=true;rows.Clear();menu.Extras(rows);check(countLabel()==L"隐藏文件数量","visible count menu action");
    for(float scale:{1.f,1.5f,2.f})for(int i:{0,1}){
        window.dpi=96*scale;auto cover=window.CoverLayout(*tile,window.RootBounds(tile->key));auto cell=cover.Cell(i);float x=(cell.left+cell.right)/2,y=(cell.top+cell.bottom)/2;LPARAM point=MAKELPARAM(static_cast<int>(x*scale),static_cast<int>(y*scale));
        window.pressed=true;window.pressedKey=tile->key;auto before=app.nextId;
        window.Message(WM_LBUTTONUP,0,point);check(app.nextId==before,"single click opened preview child");
        window.Message(WM_LBUTTONDBLCLK,0,point);check(app.nextId==before+1,"double click did not issue exactly one child action");
        check(window.folderId.empty(),"child double click expanded the container");window.Message(WM_LBUTTONUP,0,point);check(app.nextId==before+1,"double-click release launched twice");
    }
    // Honor signed-out rows must be absent, rather than disabled but visible.
    NativePopup user(app);user.kind=L"@magic/user-menu";user.width=370;user.height=600;user.packet=JsonObject::Parse(LR"({"data":{},"account":{"username":"Fixture","honorSignedIn":false}})");user.BuildRows();
    check(std::none_of(user.rows.begin(),user.rows.end(),[](auto const &r){return r.id==L"account";}),"signed-out account entry visible");
    auto media=JsonObject::Parse(LR"({"available":true,"hasSession":true,"id":"one","status":4,"title":"Title","lyricsText":"Shared lyric"})");check(NativeMediaDisplayLine(media)==L"Shared lyric","card did not render shared lyric");Put(media,L"status",5.);check(NativeMediaDisplayLine(media)==L"Title","paused card retained lyric");Put(media,L"status",4.);Put(media,L"lyricsText",std::wstring{});check(NativeMediaDisplayLine(media)==L"Title","missing lyric lost title fallback");
    std::vector<HMONITOR> monitors;EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR h,HDC,LPRECT,LPARAM v)->BOOL{reinterpret_cast<std::vector<HMONITOR>*>(v)->push_back(h);return TRUE;},reinterpret_cast<LPARAM>(&monitors));
    for(auto target:monitors){MONITORINFO info{sizeof(info)};GetMonitorInfoW(target,&info);POINT anchor{(info.rcWork.left+info.rcWork.right)/2,(info.rcWork.top+info.rcWork.bottom)/2};
        check(NativeStartMenuMonitor(anchor,false,window.hwnd)==target,"button did not use clicked monitor");check(NativeStartMenuMonitor(anchor,true,nullptr)==target,"missing foreground did not use pointer fallback");
        check(NativeStartMenuMonitor(anchor,true,window.hwnd)==MonitorFromWindow(window.hwnd,MONITOR_DEFAULTTONULL),"Win key did not follow foreground monitor");
        check(NativeStartMenuMonitor(anchor,true,GetDesktopWindow())==target,"desktop was treated as foreground application");
    }
    NativeShell shell(app,false);NativeBar bar(app,shell,L"owned",false);bar.hwnd=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"Owned motion fixture",WS_POPUP,0,0,800,36,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    bar.toolbarRoot=app.graphics.compositor.CreateContainerVisual();bar.barHost=app.graphics.compositor.CreateContainerVisual();bar.barHost.Children().InsertAtTop(bar.toolbarRoot);bar.width=800;bar.height=36;bar.dpi=96;bar.visible=true;app.model.saverKnown=true;app.model.saverActive=false;app.model.preferences=JsonObject{};
    auto visual=app.graphics.compositor.CreateSpriteVisual();visual.Size({800,36});visual.Brush(app.graphics.compositor.CreateColorBrush({255,255,255,255}));bar.toolbarRoot.Children().InsertAtTop(visual);
    bool enabled=NativeFeedbackMotion(app.model);for(int i=0;i<10;i++){bar.RevealToolbarDesktop();check(bar.occlusionAnimating==enabled,"desktop reveal motion policy mismatch");bar.FinishToolbarOcclusion();check(!bar.occlusionAnimating&&!bar.dockDissolve.Active()&&bar.dockDissolve.maskBytes==0&&bar.dockDissolve.layerBytes==0,"desktop reveal resources retained");}
    app.model.preferences.Insert(L"windowAnimations",JsonValue::CreateBooleanValue(false));bar.RevealToolbarDesktop();check(!bar.occlusionAnimating,"disabled motion still animated");
    JsonObject report;report.Insert(L"allPass",JsonValue::CreateBooleanValue(true));Put(report,L"checks",checks);Put(report,L"monitorCount",static_cast<double>(monitors.size()));report.Insert(L"visibleWindowsCreated",JsonValue::CreateBooleanValue(false));report.Insert(L"realApplicationActions",JsonValue::CreateBooleanValue(false));
    std::ofstream file(std::filesystem::path(output)/L"checks.json");file<<to_string(report.Stringify());return 0;
}
