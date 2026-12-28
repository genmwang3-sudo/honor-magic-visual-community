#pragma once
#include "native-outside-pointer.h"
#define MAGIC_FOREGROUND_FOLDER_HOST 1

// An ordinary, unowned tool window. Only its folder panel (and the bounded
// cover-to-panel morph) has an input region; the desktop is never raised.
inline HWND Window::BackendWindow()const{
    if(!foregroundFolder)return hwnd;
    auto source=Live(folderDesktop);return FolderHostValid()&&source?source->hwnd:nullptr;
}
inline bool Window::FolderHostValid()const{
    if(!foregroundFolder)return true;
    auto source=Live(folderDesktop);auto board=app.model.Find(boardId);
    return !folderHostRetiring&&source&&!source->foregroundFolder&&source->boardId==boardId&&
        IsWindowVisible(source->hwnd)&&!IsIconic(source->hwnd)&&!app.stageDesktopHidden&&board&&
        app.model.workspaceVersion==folderHostWorkspace&&board->pageId==folderHostPage&&
        std::any_of(board->tiles.begin(),board->tiles.end(),[&](auto const &tile){return tile.folder==folderId;});
}
inline bool Window::FolderHostFamily(HWND window)const{
    if(!window)return false;
    if(window==hwnd||IsChild(hwnd,window)||window==renameHost||(renameHost&&IsChild(renameHost,window)))return true;
    return app.menus&&app.menus->Family(window);
}
inline void Window::RetireFolderHost(bool deferHide){
    if(!foregroundFolder||std::exchange(folderHostRetiring,true))return;
    if(folderOutside)folderOutside->Stop();
    // WM_ACTIVATE(WA_INACTIVE) is delivered before USER32 has activated the
    // clicked window. Hiding the still-active HWND here clears focus inside
    // that transition. Let the existing deferred drain hide/destroy it after
    // the activation stack returns; input and drawing already reject retirement.
    folderHostHidePending=deferHide;
    if(!deferHide&&renameHost)ShowWindow(renameHost,SW_HIDE);
    if(hwnd){if(GetCapture()==hwnd&&!dragging)ReleaseCapture();if(!deferHide)ShowWindow(hwnd,SW_HIDE);}
    app.folderHostDrainPending=true;app.QueueRenderWork();
}
inline void Window::FolderHostRegion(bool animated){
    if(!foregroundFolder||!hwnd||folderHostRetiring||folderId.empty())return;
    auto area=panelRect;
    if(animated)if(auto board=app.model.Find(boardId))for(auto const &tile:board->tiles)if(tile.folder==folderId){
        auto cover=RootBounds(tile.key);area={std::min(area.left,cover.left),std::min(area.top,cover.top),std::max(area.right,cover.right),std::max(area.bottom,cover.bottom)};break;
    }
    float scale=dpi/96;int pad=static_cast<int>(std::ceil(16*scale));
    auto region=CreateRectRgn(std::max(0,int(std::floor(area.left*scale))-pad),std::max(0,int(std::floor(area.top*scale))-pad),
        std::min(int(std::ceil(width*scale)),int(std::ceil(area.right*scale))+pad),std::min(int(std::ceil(height*scale)),int(std::ceil(area.bottom*scale))+pad));
    if(!region)throw_last_error();if(!SetWindowRgn(hwnd,region,TRUE)){DeleteObject(region);throw_last_error();}
}
inline void Window::ObserveFolderOutside(){
    if(!foregroundFolder||!hwnd||folderHostRetiring||folderHostOpening||!folderObserveOutside)return;
    if(!folderOutside)folderOutside=std::make_unique<NativeOutsidePointer>();
    if(folderOutside->hook&&NativeOutsidePointer::owner==folderOutside.get())return;
    auto token=providerState;
    folderOutside->Start(hwnd,WM_APP+184,[token](POINT point){auto view=Live(token);return !view||view->FolderHostFamily(WindowFromPoint(point));});
}
inline std::optional<LRESULT> Window::FolderHostMessage(UINT message,WPARAM w,LPARAM l){
    if(!foregroundFolder)return {};
    // The pointer observer runs before the outside click's own activation.
    // Use the same bounded closing motion as the close button, rather than
    // hiding the active tool window ahead of its pending input target.
    if(message==WM_APP+184){if(folderOutside&&folderOutside->Accept(w)){folderOutside->Stop();if(!closing)CloseFolder();}return 0;}
    if(message==WM_ACTIVATE&&!folderHostOpening){if(LOWORD(w)==WA_INACTIVE&&!FolderHostFamily(reinterpret_cast<HWND>(l)))RetireFolderHost(true);else if(LOWORD(w)!=WA_INACTIVE)ObserveFolderOutside();}
    if(message==WM_ACTIVATEAPP&&!w&&!folderHostOpening)RetireFolderHost(true);
    if(message==WM_CLOSE){CloseFolder();return 0;}
    if(message==WM_DISPLAYCHANGE||message==WM_DPICHANGED||(message==WM_SIZE&&w==SIZE_MINIMIZED)||
       (message==WM_SHOWWINDOW&&!w&&!folderHostOpening)||message==WM_WTSSESSION_CHANGE){RetireFolderHost();return 0;}
    if(message==WM_SHOWWINDOW){everShown=w!=0;if(w)InvalidateRect(hwnd,nullptr,FALSE);return 0;}
    if(message==WM_DESTROY&&folderOutside)folderOutside->Stop();
    if(folderHostRetiring&&message==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
    if(folderHostRetiring&&(message==WM_PAINT||message==WM_CONTEXTMENU||
        (message>=WM_MOUSEFIRST&&message<=WM_MOUSELAST)||(message>=WM_KEYFIRST&&message<=WM_KEYLAST))){
        if(message==WM_PAINT){PAINTSTRUCT paint{};BeginPaint(hwnd,&paint);EndPaint(hwnd,&paint);}return 0;
    }
    return {};
}
inline void App::OpenFolderHost(Window &source,std::wstring const &key){
    auto desktop=source.foregroundFolder?Live(source.folderDesktop):&source;
    auto board=desktop?model.Find(desktop->boardId):nullptr;if(!board||stopping)return;
    for(auto const &view:windows)if(view->foregroundFolder)view->RetireFolderHost();
    pendingFolderDesktop=desktop->providerState;pendingFolderKey=key;pendingFolderPage=board->pageId;pendingFolderWorkspace=model.workspaceVersion;
    pendingFolderForeground=GetForegroundWindow();pendingFolderForegroundPid=0;if(pendingFolderForeground)GetWindowThreadProcessId(pendingFolderForeground,&pendingFolderForegroundPid);
    folderHostDrainPending=true;QueueRenderWork();
}
inline void App::CloseFolderHosts(){
    pendingFolderDesktop.reset();pendingFolderKey.clear();
    for(auto const &view:windows)if(view->foregroundFolder)view->RetireFolderHost();
}
inline void App::FlushFolderHosts(BOOL (WINAPI *activate)(HWND),bool observePointer,HWND (WINAPI *foreground)()){
    if(!folderHostDrainPending||mutatingFolderHosts)return;
    if(NativeRenderScope::busy){QueueRenderWork();return;}
    if(windowDispatchDepth)return;
    // Hiding can pump the same callbacks as creation/destruction. Fence that
    // phase too, without self-posting drains while OLE still owns a view.
    bool heldByOle=false;
    struct Mutation {App &app;bool &held;Mutation(App &v,bool &blocked):app(v),held(blocked){app.mutatingFolderHosts=true;}~Mutation(){app.mutatingFolderHosts=false;if((app.folderHostDrainPending&&!held)||app.powerPolicyPending||!app.deferredRenderPackets.empty())app.QueueRenderWork();}} mutation(*this,heldByOle);
    // Hide after activation returns, even if an OLE source must retain its
    // HWND until drag return. Snapshot tokens before any USER32 reentrancy.
    std::vector<std::shared_ptr<ProviderState>> hide;
    for(auto const &view:windows)if(view->foregroundFolder&&view->folderHostHidePending)hide.push_back(view->providerState);
    for(auto const &token:hide)if(auto view=Live(token);view&&std::exchange(view->folderHostHidePending,false)){
        if(view->renameHost)ShowWindow(view->renameHost,SW_HIDE);ShowWindow(view->hwnd,SW_HIDE);
    }
    // A view is referenced by the in-process OLE source/receiver until return.
    // Its existing gesture cleanup queues the next drain; no resident timer.
    // A destroyed drag source cannot clear its flag through Live(). Wait for
    // the actual OLE loop and live views, never for a dead provider.
    if(dragImage||std::any_of(windows.begin(),windows.end(),[](auto const &v){return v->dragging&&v->providerState->alive;})){heldByOle=true;return;}
    for(auto const &view:windows)if(view->foregroundFolder&&(!view->FolderHostValid()||stopping))view->RetireFolderHost();
    for(auto const &view:windows)if(view->foregroundFolder&&view->folderHostRetiring&&view->hwnd){if(menus)menus->Close();DestroyWindow(view->hwnd);}
    std::erase_if(windows,[](auto const &view){return !view->hwnd&&(view->foregroundFolder||!view->providerState->alive);});
    folderHostDrainPending=false;
    auto source=Live(std::exchange(pendingFolderDesktop,{}));auto key=std::exchange(pendingFolderKey,{});
    if(!source||stopping||!IsWindowVisible(source->hwnd)||IsIconic(source->hwnd)||stageDesktopHidden)return;
    auto contextCurrent=[&](HWND host=nullptr){DWORD pid=0;auto current=foreground();if(host&&current==host)return true;if(current)GetWindowThreadProcessId(current,&pid);return current==pendingFolderForeground&&pid==pendingFolderForegroundPid;};
    if(!contextCurrent())return;
    auto board=model.Find(source->boardId);if(!board||board->pageId!=pendingFolderPage||model.workspaceVersion!=pendingFolderWorkspace)return;
    auto tile=std::find_if(board->tiles.begin(),board->tiles.end(),[&](auto const &t){return t.key==key&&!t.folder.empty();});if(tile==board->tiles.end())return;
    auto view=std::make_unique<Window>(*this,source->boardId);auto host=view.get();host->foregroundFolder=true;host->folderHostOpening=true;host->folderObserveOutside=observePointer;
    host->folderDesktop=source->providerState;host->folderHostPage=board->pageId;host->folderHostWorkspace=model.workspaceVersion;
    // Inserting before Create keeps every WM_CREATE/WM_DESTROY path owned.
    windows.push_back(std::move(view));host->Create(0);host->OpenFolderContents(key);
    // Loading the first frame can pump messages. Recheck immediately before
    // showing, and never ignore a real deactivation during Show/activation.
    if(!contextCurrent()){host->RetireFolderHost();return;}
    host->FolderHostRegion(true);host->folderHostOpening=false;ShowWindow(host->hwnd,SW_SHOWNORMAL);
    if(host->folderHostRetiring||!contextCurrent(host->hwnd)){host->RetireFolderHost();return;}
    BOOL granted=activate(host->hwnd);
    if(!granted||host->folderHostRetiring||!host->FolderHostValid()){host->RetireFolderHost();return;}
    SetFocus(host->hwnd);if(observePointer)host->ObserveFolderOutside();
}
