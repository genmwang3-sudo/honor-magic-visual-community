#pragma once
#include "native-desktop-corner-geometry.h"
// Tiny fallback masks retain the bottom corners and top pixels not owned by
// an edge-aligned toolbar. Never put an independent mask over a painted bar.
class NativeDesktopCorners {
    friend void CheckV052Feedback(App &,std::filesystem::path const &);
    friend int CheckUiRegressions(std::wstring const &,std::wstring const &);
    struct Corner{HWND window;RECT monitor;int index=-1,radius=0,trim=0;};
    struct Coverage{RECT client{};bool valid=false,framedMaximized=false,systemReported=false;};
    App *runtime=nullptr;
    std::vector<Corner> windows;std::wstring signature;
    HWINEVENTHOOK foregroundHook=nullptr,showHook=nullptr,positionHook=nullptr;
    HWND previousExternal=nullptr;bool queued=false,pendingRaise=false;
    ULONGLONG lastHiddenAt=0;
    static inline NativeDesktopCorners *watcher=nullptr;
    static constexpr UINT RefreshMessage=WM_APP+476;
    static bool Desktop(HWND window){wchar_t name[80]{};GetClassNameW(window,name,80);return !wcscmp(name,L"Progman")||!wcscmp(name,L"WorkerW")||!wcscmp(name,L"MagicCompositionTrialWindow")||!wcscmp(name,L"Shell_TrayWnd")||!wcscmp(name,L"Shell_SecondaryTrayWnd");}
    void Queue(bool raise){
        pendingRaise|=raise;if(queued||windows.empty())return;
        queued=PostMessageW(windows.front().window,RefreshMessage,0,0)!=FALSE;
    }
    static void CALLBACK Changed(HWINEVENTHOOK,DWORD event,HWND window,LONG object,LONG child,DWORD,DWORD){
        auto self=watcher;if(!self||!window||object!=OBJID_WINDOW||child!=CHILDID_SELF||GetAncestor(window,GA_ROOT)!=window)return;
        wchar_t name[80]{};GetClassNameW(window,name,80);if(!wcscmp(name,L"MagicDesktopCornerMask"))return;
        if(event==EVENT_OBJECT_LOCATIONCHANGE&&(ExclusiveFullscreenActive()||self->AnyShellFullscreen()))return;
        DWORD pid=0;GetWindowThreadProcessId(window,&pid);
        self->Queue(event!=EVENT_OBJECT_LOCATIONCHANGE||pid==GetCurrentProcessId());
    }
    bool AnyShellFullscreen() const {
        if(!runtime||!runtime->shell)return false;
        for(auto const &[id,bar]:runtime->shell->bars)if(bar->fullscreenSuppressed)return true;
        return false;
    }
    bool ShellFullscreenSuppressed(RECT const &monitor) const {
        if(!runtime||!runtime->shell)return false;
        for(auto const &[id,bar]:runtime->shell->bars){
            if(!bar->fullscreenSuppressed)continue;
            RECT ref=bar->full;
            if(EqualRect(&ref,&monitor)||MonitorFromRect(&ref,MONITOR_DEFAULTTONEAREST)==MonitorFromRect(&monitor,MONITOR_DEFAULTTONEAREST))return true;
        }
        return false;
    }
    Coverage Foreground(){
        HWND window=GetForegroundWindow();DWORD pid=0;if(window)GetWindowThreadProcessId(window,&pid);
        if(window&&Desktop(window)){previousExternal=nullptr;return {};}
        if(pid==GetCurrentProcessId())window=previousExternal;
        else previousExternal=window;
        Coverage result;if(!window||!IsWindow(window)||!IsWindowVisible(window)||IsIconic(window))return result;
        if(!GetClientRect(window,&result.client))return result;
        MapWindowPoints(window,nullptr,reinterpret_cast<POINT*>(&result.client),2);
        auto style=GetWindowLongPtrW(window,GWL_STYLE);
        result.framedMaximized=IsZoomed(window)&&((style&WS_CAPTION)==WS_CAPTION||(style&WS_THICKFRAME)!=0);
        if(runtime&&runtime->shell)for(auto const &[id,bar]:runtime->shell->bars)if(bar->fullscreenNoticeOwner==window){result.systemReported=true;break;}
        result.valid=result.client.right>result.client.left&&result.client.bottom>result.client.top;return result;
    }
    static bool ExclusiveFullscreenActive(){
        QUERY_USER_NOTIFICATION_STATE state{};
        return SUCCEEDED(SHQueryUserNotificationState(&state))&&
            (state==QUNS_RUNNING_D3D_FULL_SCREEN||state==QUNS_PRESENTATION_MODE);
    }
    void Apply(Coverage const &coverage,bool raise){
        bool exclusiveFullscreen=ExclusiveFullscreenActive();
        ULONGLONG now=GetTickCount64();
        bool debounceHidden=lastHiddenAt!=0&&(now-lastHiddenAt<1500)&&!coverage.valid;
        for(auto &corner:windows){
            bool hidden=exclusiveFullscreen||debounceHidden||ShellFullscreenSuppressed(corner.monitor)||(coverage.valid&&NativeTrueFullscreen(coverage.client,corner.monitor,coverage.framedMaximized,coverage.systemReported));
            if(hidden)lastHiddenAt=now;
            int covered=0;
            if(!hidden&&corner.index>=0&&corner.index<2&&runtime&&runtime->shell)for(auto const &[id,bar]:runtime->shell->bars)covered=std::max(covered,bar->OwnedDesktopCornerRows(corner.monitor,corner.radius));
            if(covered!=corner.trim){
                HRGN region=covered>0&&covered<corner.radius?CreateRectRgn(0,covered,corner.radius,corner.radius):nullptr;
                if(SetWindowRgn(corner.window,region,FALSE)){corner.trim=covered;}else{if(region)DeleteObject(region);covered=corner.trim;}
            }
            hidden|=corner.radius>0&&covered>=corner.radius;
            if(hidden){if(IsWindowVisible(corner.window))ShowWindow(corner.window,SW_HIDE);}
            else if(raise||!IsWindowVisible(corner.window))SetWindowPos(corner.window,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_SHOWWINDOW);
        }
    }
    void Observe(){
        watcher=this;
        foregroundHook=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,Changed,0,0,WINEVENT_OUTOFCONTEXT);
        showHook=SetWinEventHook(EVENT_OBJECT_SHOW,EVENT_OBJECT_SHOW,nullptr,Changed,0,0,WINEVENT_OUTOFCONTEXT);
        positionHook=SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE,nullptr,Changed,0,0,WINEVENT_OUTOFCONTEXT);
    }
    static LRESULT CALLBACK Procedure(HWND window,UINT message,WPARAM w,LPARAM l){
        auto self=reinterpret_cast<NativeDesktopCorners*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if(message==WM_NCCREATE){self=static_cast<NativeDesktopCorners*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
        if(message==WM_NCDESTROY)SetWindowLongPtrW(window,GWLP_USERDATA,0);
        if(message==RefreshMessage&&self){bool raise=self->pendingRaise;self->queued=self->pendingRaise=false;self->Apply(self->Foreground(),raise);return 0;}
        if(message==WM_NCHITTEST)return HTTRANSPARENT;
        if(message==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
        return DefWindowProcW(window,message,w,l);
    }
    static HWND Create(int x,int y,int radius,int corner,NativeDesktopCorners *owner=nullptr){
        static ATOM registered=[](){WNDCLASSW type{};type.lpfnWndProc=Procedure;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"MagicDesktopCornerMask";return RegisterClassW(&type);}();
        if(!registered)return nullptr;
        HWND window=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"MagicDesktopCornerMask",L"",WS_POPUP,x,y,radius,radius,nullptr,nullptr,GetModuleHandleW(nullptr),owner);
        if(!window)return nullptr;
        HDC screen=GetDC(nullptr),memory=screen?CreateCompatibleDC(screen):nullptr;void *bits=nullptr;
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=radius;info.bmiHeader.biHeight=-radius;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
        HBITMAP bitmap=memory?CreateDIBSection(screen,&info,DIB_RGB_COLORS,&bits,nullptr,0):nullptr;bool painted=false;
        if(bitmap&&bits){
            auto previous=SelectObject(memory,bitmap);auto pixels=static_cast<uint32_t*>(bits);
            for(int py=0;py<radius;py++)for(int px=0;px<radius;px++)pixels[py*radius+px]=uint32_t(NativeDesktopCornerGeometry::Alpha(px,py,radius,corner))<<24;
            POINT origin{},position{x,y};SIZE size{radius,radius};BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
            painted=UpdateLayeredWindow(window,screen,&position,&size,memory,&origin,0,&blend,ULW_ALPHA)!=FALSE;
            SelectObject(memory,previous);
        }
        if(bitmap)DeleteObject(bitmap);if(memory)DeleteDC(memory);if(screen)ReleaseDC(nullptr,screen);
        if(!painted){DestroyWindow(window);return nullptr;}
        SetWindowPos(window,HWND_TOPMOST,x,y,radius,radius,SWP_NOACTIVATE);return window;
    }
public:
    explicit NativeDesktopCorners(App *app=nullptr):runtime(app){}
    ~NativeDesktopCorners(){Close();}
    void Refresh(){Queue(false);}
    void Close(){
        if(watcher==this)watcher=nullptr;
        if(foregroundHook)UnhookWinEvent(foregroundHook);if(showHook)UnhookWinEvent(showHook);if(positionHook)UnhookWinEvent(positionHook);
        foregroundHook=showHook=positionHook=nullptr;queued=pendingRaise=false;previousExternal=nullptr;
        for(auto const &corner:windows)if(IsWindow(corner.window))DestroyWindow(corner.window);windows.clear();signature.clear();
    }
    size_t Count()const{return windows.size();}
    void Sync(std::vector<Board> const &boards,JsonObject const &preferences){
        struct Screen{RECT bounds;int radius;};std::vector<Screen> screens;std::wstring key;
        for(auto const &board:boards){
            if(screens.size()>=16)break;
            RECT work{board.x,board.y,board.x+board.width,board.y+board.height};MONITORINFO monitor{sizeof(monitor)};
            if(!GetMonitorInfoW(MonitorFromRect(&work,MONITOR_DEFAULTTONULL),&monitor))continue;
            RECT r=monitor.rcMonitor;
            if(std::any_of(screens.begin(),screens.end(),[&](auto const &s){return EqualRect(&s.bounds,&r)!=FALSE;}))continue;
            int radius=static_cast<int>(std::round(NativeDesktopCornerGeometry::Radius(Num(preferences,L"desktopCornerRadius"),NativeMetrics::FloatingRadius,board.projectionScale>0?board.projectionScale:1,r.right-r.left,r.bottom-r.top)));
            screens.push_back({r,radius});key+=std::to_wstring(r.left)+L":"+std::to_wstring(r.top)+L":"+std::to_wstring(r.right)+L":"+std::to_wstring(r.bottom)+L":"+std::to_wstring(radius)+L";";
        }
        if(key==signature){Apply(Foreground(),true);return;}Close();
        for(auto const &screen:screens)for(int corner=0;corner<4;corner++){
            int x=corner%2?screen.bounds.right-screen.radius:screen.bounds.left,y=corner/2?screen.bounds.bottom-screen.radius:screen.bounds.top;
            auto window=Create(x,y,screen.radius,corner,this);if(!window){Close();return;}windows.push_back({window,screen.bounds,corner,screen.radius});
        }
        signature=key;if(!windows.empty())Observe();Apply(Foreground(),true);
    }
};
