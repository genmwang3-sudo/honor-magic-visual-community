#pragma once
#include "native-window-layers.h"
#include "native-tray-menu-position.h"
#include <tlhelp32.h>
// Observe the invoked tray application and its known delegated menu. Keep
// the originating bar visible while the application owns the interaction.
// An off-screen menu can be fitted after its toolkit finishes positioning it.
// The application still owns its size, focus, contents, and Z order.
struct NativeTrayMenuAnchor {
    HWINEVENTHOOK showHook=nullptr,moveHook=nullptr,endHook=nullptr,menuHook=nullptr;
    enum class Source { Popup, Bar };
    UINT_PTR expiry=0,repair=0;HWND owner=nullptr,root=nullptr,host=nullptr;DWORD pid=0;bool yielded=false,restoreTopmost=false;
    POINT anchor{};RECT work{},monitorArea{};bool above=false,discover=false,holdPopupAfterDiscovery=false;
    int discoveryAttempts=0;
    DWORD menuHelper=0;
    HWINEVENTHOOK helperEvents=nullptr;
    HWND barHost=nullptr;
    POINT callbackPoint{},savedCursor{};
    UINT_PTR cursorTimer=0;
    bool HoldsBar(HWND window){
        if(!window||barHost!=window)return false;
        if(!menus.empty()&&std::none_of(menus.begin(),menus.end(),[&](HWND menu){
            DWORD process=0;GetWindowThreadProcessId(menu,&process);
            return IsWindowVisible(menu)&&MenuWindow(menu,process);
        })){Reset();return false;}
        return true;
    }
    static POINT LowerPoint(POINT point, RECT area, UINT dpi, bool rightAligned){
        if(IsRectEmpty(&area))return point;
        // Leave room near the tray for the initial upward-opening menu.
        // The observed full menu bounds are fitted after toolkit placement.
        const LONG room=MulDiv(128,static_cast<int>(dpi),96);
        const LONG minimumY=std::min(area.bottom-1,area.top+room);
        point.y=std::clamp(point.y,minimumY,area.bottom-1);
        const LONG inset=rightAligned?MulDiv(176,static_cast<int>(dpi),96):0;
        const LONG minimumX=std::min(area.right-1,area.left+inset);
        point.x=std::clamp(point.x,minimumX,area.right-1);
        return point;
    }
    void ReleaseCursor(){
        if(!cursorTimer)return;
        KillTimer(nullptr,cursorTimer);cursorTimer=0;
        POINT now{};
        if(GetCursorPos(&now)&&now.x==callbackPoint.x&&now.y==callbackPoint.y)SetCursorPos(savedCursor.x,savedCursor.y);
    }
    static void CALLBACK CursorTimeout(HWND,UINT,UINT_PTR id,DWORD){
        if(current&&id==current->cursorTimer)current->ReleaseCursor();
    }
    void PrepareLowerPoint(RECT hitArea){
        const UINT dpi=host?GetDpiForWindow(host):0;
        callbackPoint=LowerPoint(anchor,work,dpi?dpi:96,menuHelper!=0);
        RECT clip{};
        if((callbackPoint.x==anchor.x&&callbackPoint.y==anchor.y)||!GetCursorPos(&savedCursor)||!PtInRect(&hitArea,savedCursor)||
           !GetClipCursor(&clip)||!PtInRect(&clip,callbackPoint)||(GetAsyncKeyState(VK_LBUTTON)&0x8000)||
           (GetAsyncKeyState(VK_RBUTTON)&0x8000))return;
        // Legacy tray clients and delegated menus can read the physical pointer.
        // Limit the handoff to this explicit upper-edge context gesture.
        cursorTimer=SetTimer(nullptr,0,700,CursorTimeout);
        if(cursorTimer&&!SetCursorPos(callbackPoint.x,callbackPoint.y)){KillTimer(nullptr,cursorTimer);cursorTimer=0;}
    }
    static DWORD HonorMenuHelper(DWORD iconPid){
        HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
        if(snapshot==INVALID_HANDLE_VALUE)return 0;
        PROCESSENTRY32W item{sizeof(item)};DWORD parent=0;
        std::vector<std::pair<DWORD,DWORD>> candidates;
        if(Process32FirstW(snapshot,&item))do{
            if(item.th32ProcessID==iconPid&&!_wcsicmp(item.szExeFile,L"PCManagerTray.exe"))parent=item.th32ParentProcessID;
            if(!_wcsicmp(item.szExeFile,L"MBAMessageCenter.exe"))candidates.emplace_back(item.th32ParentProcessID,item.th32ProcessID);
        }while(Process32NextW(snapshot,&item));
        CloseHandle(snapshot);
        for(auto [owner,helper]:candidates)if(parent&&owner==parent)return helper;
        return 0;
    }
    bool MenuWindow(HWND window,DWORD actual)const{
        if(actual==pid)return MenuClass(window);
        wchar_t name[48]{};
        return menuHelper&&actual==menuHelper&&GetClassNameW(window,name,48)&&wcscmp(name,L"DuiMenuWnd")==0;
    }
    std::vector<HWND> menus;
    std::map<HWND,bool> leased;
    std::set<HWND> corrected,retried,preexisting;
    struct Placement {
        RECT bounds{};
        ULONGLONG until=0;
    };
    std::map<HWND,Placement> placements;
    static inline NativeTrayMenuAnchor *current=nullptr;
    ~NativeTrayMenuAnchor(){Reset();}
    void Reset(){
        ReleaseCursor();barHost=nullptr;menuHelper=0;
        if(helperEvents)UnhookWinEvent(helperEvents);helperEvents=nullptr;
        if(expiry)KillTimer(nullptr,expiry);expiry=0;
        if(repair)KillTimer(nullptr,repair);repair=0;discover=false;discoveryAttempts=0;holdPopupAfterDiscovery=false;
        if(showHook)UnhookWinEvent(showHook);if(moveHook)UnhookWinEvent(moveHook);
        if(endHook)UnhookWinEvent(endHook);
        if(menuHook)UnhookWinEvent(menuHook);
        if(NativeLayerYieldHost()==host)NativeLayerYieldHost()=nullptr;
        for(auto const &[window,topmost]:leased){NativeLayerYieldWindows().erase(window);DWORD actual=0;GetWindowThreadProcessId(window,&actual);if(topmost&&actual==GetCurrentProcessId())SetWindowPos(window,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);}
        leased.clear();corrected.clear();retried.clear();preexisting.clear();placements.clear();showHook=moveHook=endHook=menuHook=nullptr;owner=root=host=nullptr;pid=0;menus.clear();yielded=restoreTopmost=false;
        if(current==this)current=nullptr;
    }
    void HostClosed(HWND window){if(window&&host==window)Reset();}
    void HostPressed(HWND window){
        if(window==host&&holdPopupAfterDiscovery&&!expiry&&menus.empty())Reset();
    }
    bool Lease(HWND window,RECT const *area=nullptr){
        DWORD actual=0;GetWindowThreadProcessId(window,&actual);if(actual!=GetCurrentProcessId())return false;if(leased.contains(window))return true;
        if(area){wchar_t name[128]{};GetClassNameW(window,name,128);RECT bounds{},overlap{};if(!IsWindowVisible(window)||!NativeLayerChrome(name)||!GetWindowRect(window,&bounds)||!IntersectRect(&overlap,&bounds,area))return false;}
        bool topmost=(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0;
        if(!SetWindowPos(window,HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER))return false;
        leased[window]=topmost;NativeLayerYieldWindows().insert(window);return true;
    }
    static void CALLBACK Expire(HWND,UINT,UINT_PTR id,DWORD){
        if(!current||current->expiry!=id)return;
        KillTimer(nullptr,id);current->expiry=0;
        // Discovery has a deadline. A custom context menu can remain open
        // without reporting any of the menu events or styles we recognize.
        // Keep the tray behind it until the user returns to or closes the tray.
        if(current->menus.empty()&&!current->holdPopupAfterDiscovery)current->Reset();
    }
    void ScheduleRepair(bool afterPlacement=false,UINT delay=64){
        if(repair&&afterPlacement){KillTimer(nullptr,repair);repair=0;}
        if(!repair)repair=SetTimer(nullptr,0,delay,Repair);
    }
    static void CALLBACK Repair(HWND,UINT,UINT_PTR id,DWORD){
        auto self=current;
        if(!self||self->repair!=id)return;
        KillTimer(nullptr,id);self->repair=0;
        auto observed=self->menus;
        for(HWND window:observed)self->Place(window,true);
        if(!self->discover||!self->menus.empty()||self->discoveryAttempts>=2)return;
        // MENUPOPUPSTART sometimes refers to the invoker HWND. Check
        // for a newly visible menu from just this tray icon's process.
        ++self->discoveryAttempts;
        EnumWindows([](HWND window,LPARAM value)->BOOL{
            auto anchor=reinterpret_cast<NativeTrayMenuAnchor*>(value);
            anchor->Place(window);return TRUE;
        },reinterpret_cast<LPARAM>(self));
        if(self->menus.empty()&&self->discoveryAttempts<2)self->ScheduleRepair(false,128);
    }
    static void CALLBACK Event(HWINEVENTHOOK,DWORD event,HWND window,LONG object,LONG child,DWORD,DWORD){
        if(!current)return;
        if(event!=EVENT_SYSTEM_MENUPOPUPSTART&&event!=EVENT_OBJECT_SHOW&&event!=EVENT_OBJECT_HIDE&&event!=EVENT_OBJECT_DESTROY&&event!=EVENT_OBJECT_LOCATIONCHANGE)return;
        if(event==EVENT_SYSTEM_MENUPOPUPSTART){
            current->Place(window);
            if(current->discover&&current->menus.empty()&&current->discoveryAttempts<2)current->ScheduleRepair();
            return;
        }
        if(object!=OBJID_WINDOW||child!=CHILDID_SELF)return;
        if(event==EVENT_OBJECT_HIDE||event==EVENT_OBJECT_DESTROY){
            auto &menus=current->menus;auto found=std::find(menus.begin(),menus.end(),window);
            current->preexisting.erase(window);
            if(found!=menus.end()){menus.erase(found);current->corrected.erase(window);current->retried.erase(window);current->placements.erase(window);if(menus.empty())current->Reset();else current->root=menus.front();}return;
        }
        current->Place(window);
    }
    static bool MenuStyle(std::wstring const &value,LONG_PTR style,LONG_PTR extended){
        if(value==L"#32768")return true;
        // Qt's native popup class can carry ordinary window style bits.
        if(value.starts_with(L"Qt")&&(value.ends_with(L"QWindowPopupDropShadow")||
            value.ends_with(L"QWindowPopupSaveBits")||value.ends_with(L"QWindowPopup")))return true;
        if(value.find(L"ToolTip")!=value.npos||value.find(L"Tooltip")!=value.npos||value.find(L"Shadow")!=value.npos)return false;
        // QQ/Electron's frameless menu may carry WS_CAPTION and no WS_POPUP.
        // Its transient topmost, non-resizable, no-system-menu surface differs
        // from the normal Chrome_WidgetWin_1 application window.
        if(value==L"Chrome_WidgetWin_1")return ((extended&WS_EX_TOPMOST)||(style&WS_POPUP))&&!(style&WS_SYSMENU);
        if(value==L"tooltips_class32"||value==L"SysShadow")return false;
        return (style&WS_POPUP)&&!(style&WS_SYSMENU)&&(!(style&(WS_CAPTION|WS_THICKFRAME))||(extended&(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE)));
    }
    static bool MenuClass(HWND window){
        wchar_t name[128]{};
        return GetClassNameW(window,name,128)&&
            MenuStyle(name,GetWindowLongPtrW(window,GWL_STYLE),GetWindowLongPtrW(window,GWL_EXSTYLE));
    }
    // Pure geometry shared with isolated checks. Never resize a third-party
    // popup: the application owns its scrolling and command hit rectangles.
    static POINT Position(RECT rect,RECT area,POINT trigger,bool above,bool anchorRoot){
        LONG width=rect.right-rect.left,height=rect.bottom-rect.top;
        LONG y=anchorRoot?(above?trigger.y-height:trigger.y):rect.top;
        return {std::clamp(rect.left,area.left,std::max(area.left,area.right-width)),
                std::clamp(y,area.top,std::max(area.top,area.bottom-height))};
    }
    static RECT AvailableArea(RECT work,RECT monitor,RECT bar,bool above,Source source){
        RECT overlap{};
        if(source!=Source::Bar||!IntersectRect(&overlap,&monitor,&bar))return work;
        auto area=work;
        if(above)area.bottom=std::min(work.bottom,bar.top);
        else area.top=std::max(work.top,bar.bottom);
        return area.bottom>area.top?area:work;
    }
    void Place(HWND window,bool settled=false){
        DWORD liveOwner=0;GetWindowThreadProcessId(owner,&liveOwner);
        if(!pid||liveOwner!=pid||!window||preexisting.contains(window))return;
        DWORD actual=0;GetWindowThreadProcessId(window,&actual);
        if(!IsWindowVisible(window)||!MenuWindow(window,actual))return;
        RECT rect{};if(!GetWindowRect(window,&rect)||rect.right<=rect.left||rect.bottom<=rect.top)return;
        bool fresh=std::find(menus.begin(),menus.end(),window)==menus.end();
        if(fresh&&menus.size()>=16)return;if(!root)root=window;if(fresh)menus.push_back(window);
        if(fresh){
            // Discover siblings only after a menu is observed. An ordinary
            // left-click activation must not demote unrelated bars/popups.
            struct Overlap{NativeTrayMenuAnchor *self;RECT menu;} overlap{this,rect};
            EnumWindows([](HWND window,LPARAM data)->BOOL{
                auto &item=*reinterpret_cast<Overlap*>(data);
                if(window!=item.self->barHost)item.self->Lease(window,&item.menu);
                return TRUE;
            },reinterpret_cast<LPARAM>(&overlap));
            struct Family{std::vector<HWND> const &menus;HWND lowest=nullptr;}family{menus};
            EnumWindows([](HWND window,LPARAM data)->BOOL{auto &family=*reinterpret_cast<Family*>(data);if(std::find(family.menus.begin(),family.menus.end(),window)!=family.menus.end()&&IsWindowVisible(window))family.lowest=window;return TRUE;},reinterpret_cast<LPARAM>(&family));
            // A normal window is already below an application's topmost menu.
            // Inserting it after that menu could make it topmost again.
            if(family.lowest&&!(GetWindowLongPtrW(family.lowest,GWL_EXSTYLE)&WS_EX_TOPMOST)){
                for(auto const &[chrome,_]:leased){
                    DWORD chromePid=0;GetWindowThreadProcessId(chrome,&chromePid);
                    if(chromePid==GetCurrentProcessId())SetWindowPos(chrome,family.lowest,0,0,0,0,
                        SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
                }
            }
        }
        RECT visible=rect,frame{};
        if(SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_EXTENDED_FRAME_BOUNDS,&frame,sizeof(frame)))&&
            frame.right>frame.left&&frame.bottom>frame.top)UnionRect(&visible,&rect,&frame);
        bool clippedVertically=visible.top<work.top||visible.bottom>work.bottom;
        if(cursorTimer&&!clippedVertically){
            RECT hit=visible;
            int tolerance=std::max(6,MulDiv(8,GetDpiForWindow(window),96));
            InflateRect(&hit,tolerance,tolerance);
            if(PtInRect(&hit,callbackPoint))ReleaseCursor();
        }
        // Clipping alone misses a root menu opened far away but still on-screen.
        // Scope reanchoring to this explicit context gesture's observed root;
        // nearby menus, submenus, and non-context activations keep their origin.
        UINT dpi=host?GetDpiForWindow(host):GetDpiForWindow(window);
        bool distantRoot=discover&&window==root&&NativeTrayMenuPosition::Distant(visible,anchor,dpi);
        auto position=distantRoot?NativeTrayMenuPosition::AtAnchor(visible,work,anchor,above):
            Position(visible,work,anchor,above,discover&&window==root&&clippedVertically);
        int dx=position.x-visible.left,dy=position.y-visible.top;
        if(!dx&&!dy)return;
        auto &placement = placements[window];
        const auto now = GetTickCount64();
        if (!placement.until) placement.until = now + 3000;
        if (now >= placement.until) return;
        const bool changed = corrected.contains(window) && !EqualRect(&placement.bounds, &visible);
        // Toolkit size and position changes settle through the existing timer.
        // An unchanged rejected placement keeps its single retry.
        if (changed && !settled) {
            ScheduleRepair(true);
            return;
        }
        if (changed) {
            corrected.erase(window);
            retried.erase(window);
        }
        bool first = corrected.insert(window).second;
        if (!first && (!settled || !retried.insert(window).second)) return;
        placement.bounds = visible;
        // Delegated HONOR menus use the same measured bounds and bounded repair.
        SetWindowPos(window,nullptr,rect.left+dx,rect.top+dy,0,0,
            SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_ASYNCWINDOWPOS);
        if(first)ScheduleRepair(true);
    }
    bool Contains(POINT point)const{
        for(HWND window:menus){DWORD process=0;GetWindowThreadProcessId(window,&process);RECT rect{};
            if(MenuWindow(window,process)&&IsWindowVisible(window)&&GetWindowRect(window,&rect)&&PtInRect(&rect,point))return true;
        }
        // WinEvent delivery can lag the first click. Check only the actual hit
        // window's root and clicked process, without enumerating from the hook.
        HWND hit=GetAncestor(WindowFromPoint(point),GA_ROOT);DWORD process=0;if(hit)GetWindowThreadProcessId(hit,&process);
        return hit&&!preexisting.contains(hit)&&IsWindowVisible(hit)&&MenuWindow(hit,process);
    }
    bool Arm(HWND iconOwner,POINT trigger,bool openAbove,RECT bar,HWND panel=nullptr,
             Source source=Source::Popup,bool context=false,bool lowerMenu=false){
        Reset();DWORD process=0;if(!IsWindow(iconOwner)||!GetWindowThreadProcessId(iconOwner,&process)||!process)return false;
        MONITORINFO screen{sizeof(screen)};if(!GetMonitorInfoW(MonitorFromPoint(trigger,MONITOR_DEFAULTTONEAREST),&screen))return false;
        owner=iconOwner;pid=process;callbackPoint=anchor=trigger;above=openAbove;monitorArea=screen.rcMonitor;host=panel;
        if(context&&source==Source::Bar)barHost=panel;
        work=context?AvailableArea(screen.rcWork,monitorArea,bar,above,source):screen.rcWork;
        // A tall list is not an exclusion zone for another application's menu.
        // Fit against the monitor, while our chrome temporarily yields below it.
        if(work.bottom<=work.top){Reset();return false;}
        current=this;
        showHook=SetWinEventHook(EVENT_OBJECT_SHOW,EVENT_OBJECT_SHOW,nullptr,Event,pid,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        moveHook=SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE,nullptr,Event,pid,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        endHook=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_HIDE,nullptr,Event,pid,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        menuHook=SetWinEventHook(EVENT_SYSTEM_MENUPOPUPSTART,EVENT_SYSTEM_MENUPOPUPSTART,nullptr,Event,pid,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        expiry=SetTimer(nullptr,0,3000,Expire);
        const bool useLower=context&&lowerMenu&&!above;
        // The anchor is input to the callback. It must work even when a
        // protected application does not expose all four observation hooks.
        if(!expiry||(!useLower&&(!showHook||!moveHook||!endHook||!menuHook))){Reset();return false;}
        discover=context;
        if(useLower){
            menuHelper=HonorMenuHelper(pid);
            if(menuHelper)helperEvents=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_LOCATIONCHANGE,nullptr,Event,menuHelper,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        }
        if(discover){
            EnumWindows([](HWND window,LPARAM value)->BOOL{
                auto anchor=reinterpret_cast<NativeTrayMenuAnchor*>(value);
                DWORD pid=0;GetWindowThreadProcessId(window,&pid);
                if((pid==anchor->pid||(anchor->menuHelper&&pid==anchor->menuHelper))&&IsWindowVisible(window))anchor->preexisting.insert(window);
                return TRUE;
            },reinterpret_cast<LPARAM>(this));
            ScheduleRepair();
        }
        DWORD hostPid=0;if(host)GetWindowThreadProcessId(host,&hostPid);
        // Yield only our own panel. Never promote or change the style of an
        // external menu, including elevated applications and custom toolkits.
        if(useLower)PrepareLowerPoint(bar);
        if(hostPid==GetCurrentProcessId()&&host!=barHost){
            restoreTopmost=(GetWindowLongPtrW(host,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0;
            yielded=Lease(host);
            if(yielded)NativeLayerYieldHost()=host;
            holdPopupAfterDiscovery=yielded&&context&&source==Source::Popup;
        }
        return true;
    }
};
inline NativeTrayMenuAnchor &TrayMenuAnchor(){static NativeTrayMenuAnchor anchor;return anchor;}
