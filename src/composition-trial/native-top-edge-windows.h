#pragma once
#include "native-window-layers.h"
// Placement for known overlays that anchor to the physical top edge instead
// of the work area. Only the window identities below opt into the policy.
struct NativeTopEdgeWindows {
    static constexpr UINT_PTR Timer=78;
    struct Rule {wchar_t const *image,*windowClass,*title;};
    static constexpr Rule Rules[]{
        {L"Hihonornote.exe",L"Chrome_WidgetWin_1",L"HnCollectCenter"}
    };
    struct Placement {DWORD pid=0;RECT original{},requested{};};
    struct Bar {HWND window;RECT bounds;};
    HWND relay=nullptr;
    std::vector<Bar> bars;
    std::map<HWND,Placement> windows;

    static std::optional<RECT> Position(RECT rect,RECT monitor,RECT bar){
        RECT intersection{};
        if(bar.top<monitor.top||bar.bottom>=monitor.bottom||rect.bottom<=monitor.top||
           !IntersectRect(&intersection,&rect,&bar))return std::nullopt;
        LONG y=bar.bottom+std::min(0L,rect.top-monitor.top);
        // A floating bar can only mask the portion inside its own bounds.
        if(bar.top>monitor.top)y=std::max(y,bar.top);
        if(std::max(rect.left,monitor.left)<bar.left||std::min(rect.right,monitor.right)>bar.right)
            y=bar.bottom;
        if(rect.bottom+y-rect.top>monitor.bottom)return std::nullopt;
        OffsetRect(&rect,0,y-rect.top);
        return rect;
    }
    static Rule const *FindRule(HWND window){
        if(!(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST))return nullptr;
        const auto style=GetWindowLongPtrW(window,GWL_STYLE);
        if(style&(WS_CHILD|WS_SYSMENU|WS_THICKFRAME|WS_MINIMIZE|WS_MAXIMIZE))return nullptr;
        wchar_t type[128]{},title[128]{};
        if(!GetClassNameW(window,type,128))return nullptr;
        for(auto const &rule:Rules){
            if(wcscmp(type,rule.windowClass)!=0)continue;
            if(!title[0]&&!GetWindowTextW(window,title,128))return nullptr;
            if(wcscmp(title,rule.title)==0)return &rule;
        }
        return nullptr;
    }
    static DWORD Identify(HWND window){
        auto rule=FindRule(window);
        if(!rule)return 0;
        DWORD pid=0;GetWindowThreadProcessId(window,&pid);
        if(!pid||pid==GetCurrentProcessId())return 0;
        HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
        if(!process)return 0;
        wchar_t path[32768]{};DWORD size=static_cast<DWORD>(std::size(path));
        bool valid=QueryFullProcessImageNameW(process,0,path,&size)!=FALSE;
        CloseHandle(process);
        auto name=wcsrchr(path,L'\\');
        return valid&&name&&_wcsicmp(name+1,rule->image)==0?pid:0;
    }
    static bool Move(HWND window,RECT rect){
        return SetWindowPos(window,nullptr,rect.left,rect.top,0,0,
            SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_ASYNCWINDOWPOS)!=FALSE;
    }
    static void KeepBarAbove(HWND window,HWND bar,RECT covered){
        if(NativeLayerYielded(bar)||!(GetWindowLongPtrW(bar,GWL_EXSTYLE)&WS_EX_TOPMOST))return;
        // Keep any popup already over the handle above the Bar. Unrelated
        // topmost windows elsewhere on the screen are not insertion anchors.
        struct Order {HWND window,bar,after=nullptr;RECT covered;bool below=false;}order{window,bar,nullptr,covered};
        EnumWindows([](HWND current,LPARAM value)->BOOL{
            auto &order=*reinterpret_cast<Order*>(value);
            if(current==order.bar)return FALSE;
            if(current==order.window){order.below=true;return FALSE;}
            RECT rect{},overlap{};
            if(IsWindowVisible(current)&&(GetWindowLongPtrW(current,GWL_EXSTYLE)&WS_EX_TOPMOST)&&
               GetWindowRect(current,&rect)&&IntersectRect(&overlap,&rect,&order.covered))order.after=current;
            return TRUE;
        },reinterpret_cast<LPARAM>(&order));
        if(order.below)SetWindowPos(bar,order.after?order.after:HWND_TOPMOST,0,0,0,0,
            SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
    }
    static void Restore(HWND window,Placement const &state){
        if(EqualRect(&state.original,&state.requested))return;
        RECT actual{};
        if(Identify(window)==state.pid&&GetWindowRect(window,&actual)&&EqualRect(&actual,&state.requested))
            Move(window,state.original);
    }
    void Reset(){
        if(relay)KillTimer(relay,Timer);
        for(auto const &[window,state]:windows)Restore(window,state);
        windows.clear();bars.clear();relay=nullptr;
    }
    void Schedule(){if(relay)SetTimer(relay,Timer,80,nullptr);}
    void Observe(DWORD event,HWND window){
        if(bars.empty()||!window)return;
        auto found=windows.find(window);
        if(event==EVENT_OBJECT_DESTROY||event==EVENT_OBJECT_HIDE){
            if(found!=windows.end()){
                if(event==EVENT_OBJECT_HIDE)Restore(window,found->second);
                windows.erase(found);
            }
            return;
        }
        if((event!=EVENT_OBJECT_SHOW&&event!=EVENT_OBJECT_LOCATIONCHANGE)||!IsWindowVisible(window))return;
        if(found==windows.end()){
            if(windows.size()>=4)return;
            auto pid=Identify(window);if(!pid)return;
            windows.emplace(window,Placement{pid});
        }else{
            RECT rect{};
            if(event==EVENT_OBJECT_LOCATIONCHANGE&&
               (!GetWindowRect(window,&rect)||EqualRect(&rect,&found->second.requested)))return;
        }
        Schedule();
    }
    void SetBars(HWND receiver,std::vector<Bar> bounds){
        if(bounds.empty()){if(!bars.empty())Reset();return;}
        if(std::equal(bounds.begin(),bounds.end(),bars.begin(),bars.end(),[](Bar const &a,Bar const &b){
            return a.window==b.window&&EqualRect(&a.bounds,&b.bounds);
        }))return;
        relay=receiver;bars=std::move(bounds);
        EnumWindows([](HWND window,LPARAM value)->BOOL{
            reinterpret_cast<NativeTopEdgeWindows*>(value)->Observe(EVENT_OBJECT_SHOW,window);return TRUE;
        },reinterpret_cast<LPARAM>(this));
        if(!windows.empty())Schedule();
    }
    void Settle(){
        if(relay)KillTimer(relay,Timer);
        for(auto it=windows.begin();it!=windows.end();){
            auto &[window,state]=*it;
            RECT current{};
            if(Identify(window)!=state.pid||!IsWindowVisible(window)||!GetWindowRect(window,&current)){
                it=windows.erase(it);continue;
            }
            ++it;
            bool placed=EqualRect(&current,&state.requested)!=FALSE;
            RECT base=placed?state.original:current;
            MONITORINFO info{sizeof(info)};
            if(!GetMonitorInfoW(MonitorFromRect(&base,MONITOR_DEFAULTTONULL),&info))continue;
            auto bar=bars.begin();
            std::optional<RECT> position;
            for(;bar!=bars.end();++bar){
                position=Position(base,info.rcMonitor,bar->bounds);
                if(position)break;
            }
            if(!position){if(placed)Restore(window,state);state.original=state.requested={};continue;}
            RECT covered{};
            if(IntersectRect(&covered,&*position,&bar->bounds))KeepBarAbove(window,bar->window,covered);
            // Remember the same request until the app changes its geometry or
            // the bar moves. A self-positioning window must not bounce in a loop.
            if((placed&&EqualRect(&current,&*position))||
               (EqualRect(&base,&state.original)&&EqualRect(&*position,&state.requested)))
                continue;
            state.original=base;state.requested=*position;Move(window,*position);
        }
    }
};
