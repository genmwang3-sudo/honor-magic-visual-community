#pragma once
#define MAGIC_DESKTOP_GENERIC_ELIGIBILITY 1
#include <windows.h>
#include <atomic>
#include <memory>
#include <functional>
#include <optional>
#include <string>
#include "../shared/foreground-fullscreen.h"
#include "../shared/desktop-show-intent.h"
#include "desktop-shortcut-events.h"

namespace magic::system {
// This is an observer. The Win and D events always continue to Windows.
struct DesktopShortcutChord {
    bool dDown=false;
    // A release can be lost when the foreground moves across integrity levels.
    // A fresh Win edge may clear the latch, never generate a shortcut.
    void Reconcile(bool stillDown){if(!stillDown)dDown=false;}
    static bool Fresh(ULONGLONG now,ULONGLONG handled,DWORD input,bool windows,bool d,bool modified){
        return windows&&d&&!modified&&input&&static_cast<DWORD>(now)-input<=90&&
            (!handled||(now>handled&&now-handled>400));
    }
    bool Observe(DWORD key,bool down,bool up,bool injected,bool windows,bool modified){
        if(injected||key!='D')return false;
        if(up){dDown=false;return false;}
        if(!down)return false;
        bool first=!dDown;dDown=true;
        return first&&windows&&!modified;
    }
};
struct DesktopShortcutInput {
    DWORD time=0;
    bool invalidated=false;
    void Begin(DWORD current){time=current;invalidated=false;}
    void Release(DWORD previous,DWORD current){
        if(previous!=time)invalidated=true;
        time=current;
    }
    bool Matches(DWORD current)const{return time&&!invalidated&&time==current;}
};
struct DesktopShortcutPress {
    HWND foreground=nullptr;
    DWORD pid=0,thread=0;
    HMONITOR monitor=nullptr;
    RECT bounds{};
    ULONGLONG at=0;
    bool fullscreen=false,valid=true;
    static DesktopShortcutPress Capture(HWND window=GetForegroundWindow()){
        DesktopShortcutPress press;
        press.at=GetTickCount64();
        press.foreground=window;
        press.thread=GetWindowThreadProcessId(press.foreground,&press.pid);
        MONITORINFO info{sizeof(info)};
        RECT client{};
        press.monitor=MonitorFromWindow(press.foreground,MONITOR_DEFAULTTONULL);
        // Only non-messaging geometry reads here. No process/COM/DWM work or
        // waiting inside the low-level keyboard callback.
        if(press.monitor&&GetMonitorInfoW(press.monitor,&info)&&GetClientRect(press.foreground,&client)){
            MapWindowPoints(press.foreground,nullptr,reinterpret_cast<POINT*>(&client),2);
            press.bounds=info.rcMonitor;
            auto style=GetWindowLongPtrW(press.foreground,GWL_STYLE);
            press.fullscreen=IsWindowVisible(press.foreground)&&!IsIconic(press.foreground)&&
                magic::shell::NativeTrueFullscreen(client,press.bounds,
                    IsZoomed(press.foreground)&&(style&WS_CAPTION)==WS_CAPTION);
        }
        return press;
    }
};
// Captured by the existing WinEvent callback, before its queued consumer reads
// today's foreground. No titles, COM, user input or third-party messages.
struct DesktopShortcutForeground {
    HWND window=nullptr;DWORD pid=0,thread=0;RECT bounds{};
    ULONGLONG at=0,marker=0;unsigned serial=0;bool valid=false;
    // The previous receipt must have actually owned foreground at observation.
    // No title, key history or process scan. The stamp only validates this handoff.
    bool observed=false;
    DWORD showInput=0;
    // A release may reach the existing hook before the queued foreground
    // message is consumed. Carry forward only a contiguous release, never a
    // second press, a different input or a stale receipt.
    void AdvanceRelease(DWORD previous,DWORD current,bool release){
        showInput=release&&showInput&&showInput==previous&&current-static_cast<DWORD>(at)<=90?current:0;
    }
    bool Follows(DesktopShortcutForeground const &prior,ULONGLONG now)const{
        return valid&&observed&&prior.valid&&prior.observed&&serial>1&&prior.serial==serial-1&&
            window&&prior.window&&window!=prior.window&&prior.pid&&prior.thread&&prior.at&&
            at>=prior.at&&now>=at&&now-at<=90;
    }
    static DesktopShortcutForeground Capture(HWND window,DWORD timestamp){
        DesktopShortcutForeground value;value.window=window;
        auto now=GetTickCount64();DWORD age=static_cast<DWORD>(now)-timestamp;
        if(!timestamp||age>90||now<age)return value;
        value.at=now-age;value.thread=GetWindowThreadProcessId(window,&value.pid);
        value.marker=MagicDesktopShowRead(window);
        value.valid=value.thread&&value.pid&&GetWindowRect(window,&value.bounds);
        return value;
    }
};
struct DesktopShortcutWindows {
    struct Process {
        HANDLE value=nullptr;
        explicit Process(HANDLE handle):value(handle){}
        ~Process(){if(value)CloseHandle(value);}
    };
    struct Identity {
        HWND hwnd=nullptr;DWORD pid=0,thread=0;
        std::shared_ptr<Process> process,shellProcess;
        FILETIME created{};
        HWND shell=nullptr;DWORD shellPid=0;
        HMONITOR monitor=nullptr;
        RECT bounds{};
        UINT restore=SW_RESTORE;
        std::wstring image,property,windowClass;
        HANDLE cookie=nullptr;
        DesktopShortcutEvents* events=nullptr;
        // For a high-integrity target only its authenticated owner can attach
        // a property. Before handoff, destroy/create events invalidate the request.
        std::shared_ptr<std::atomic_bool> delegated;
        void Trace(const wchar_t* stage,ULONGLONG since=0)const{
            if(events)events->Record(stage,pid,since);
        }
    };
    std::function<bool(Identity const&)> isolate;
    DesktopShortcutEvents* diagnostics=nullptr;
    static bool Delegatable(std::optional<DWORD> own,std::optional<DWORD> target,bool enabled){
        return enabled&&own&&target&&*own==SECURITY_MANDATORY_MEDIUM_RID&&*target==SECURITY_MANDATORY_HIGH_RID;
    }
    inline static unsigned long long serial=0;
    DesktopShortcutInput chordInput;
    bool UnchangedChordInput()const{
        LASTINPUTINFO input{sizeof(input)};
        return GetLastInputInfo(&input)&&chordInput.Matches(input.dwTime);
    }
    bool RestoreContext()const{return DesktopForeground()||UnchangedChordInput();}
    static bool HasClass(HWND window,wchar_t const *expected){
        wchar_t value[256]{};
        return GetClassNameW(window,value,256)&&!wcscmp(value,expected);
    }
    static bool TargetApplication(std::wstring const &image,std::wstring const &windowClass){
        auto slash=image.find_last_of(L"\\/");
        auto name=slash==std::wstring::npos?image:image.substr(slash+1);
        // Eligibility is structural, never an application allowlist.
        return !name.empty()&&!windowClass.empty()&&windowClass!=L"Progman"&&windowClass!=L"WorkerW"&&
            windowClass!=L"Shell_TrayWnd"&&windowClass!=L"Shell_SecondaryTrayWnd"&&
            windowClass!=L"MagicCompositionTrialWindow"&&windowClass!=L"MagicCompositionNativeBar";
    }
    static std::optional<DWORD> Integrity(HANDLE process){
        HANDLE token=nullptr;
        if(!OpenProcessToken(process,TOKEN_QUERY,&token))return {};
        struct Token{HANDLE value;~Token(){CloseHandle(value);}} owner{token};
        DWORD length=0;
        GetTokenInformation(token,TokenIntegrityLevel,nullptr,0,&length);
        if(!length||length>4096)return {};
        alignas(TOKEN_MANDATORY_LABEL) BYTE buffer[4096]{};
        if(!GetTokenInformation(token,TokenIntegrityLevel,buffer,sizeof(buffer),&length))return {};
        auto sid=reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buffer)->Label.Sid;
        if(!IsValidSid(sid))return {};
        auto count=*GetSidSubAuthorityCount(sid);
        return count?std::optional<DWORD>(*GetSidSubAuthority(sid,count-1)):std::nullopt;
    }
    static bool AllowedIntegrity(std::optional<DWORD> own,std::optional<DWORD> target){
        return own&&target&&*target<=*own;
    }
    static bool Desktop(HWND window){
        auto shell=GetShellWindow();
        DWORD shellPid=0;
        if(!window||!shell||!GetWindowThreadProcessId(shell,&shellPid))return false;
        // Match the actual Explorer desktop ancestry, not a translated title or
        // a foreign top-level window with a desktop-looking class.
        for(unsigned depth=0;window&&depth<12;++depth,window=GetParent(window)){
            DWORD pid=0;GetWindowThreadProcessId(window,&pid);
            if(window==shell)return true;
            if(pid==shellPid&&HasClass(window,L"WorkerW")&&
                FindWindowExW(window,nullptr,L"SHELLDLL_DefView",nullptr))return true;
            if(pid!=shellPid&&!HasClass(window,L"MagicCompositionTrialWindow"))return false;
        }
        return false;
    }
    bool OriginDesktop(DesktopShortcutPress const &press)const{
        DWORD pid=0;
        return press.valid&&GetWindowThreadProcessId(press.foreground,&pid)==press.thread&&pid==press.pid&&Desktop(press.foreground);
    }
    bool DesktopForeground()const{return Desktop(GetForegroundWindow());}
    HWND Foreground()const{return GetForegroundWindow();}
    std::optional<Identity> Capture(DesktopShortcutPress const &press)const{
        DWORD cloaked=0;
        auto style=GetWindowLongPtrW(press.foreground,GWL_STYLE),ex=GetWindowLongPtrW(press.foreground,GWL_EXSTYLE);
        wchar_t windowClass[256]{};
        auto reject=[&](wchar_t const* stage)->std::optional<Identity>{
            if(diagnostics)diagnostics->Record(stage,press.pid,press.at);
            return {};
        };
        if(!press.valid||!press.fullscreen||!press.thread||!press.pid)return {};
        if(Desktop(press.foreground))return reject(L"desktop_at_press");
        if(GetAncestor(press.foreground,GA_ROOT)!=press.foreground||!IsWindowEnabled(press.foreground)||
            (style&WS_DISABLED)||(ex&(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE)))return reject(L"window_ineligible");
        if(IsIconic(press.foreground))return reject(L"windows_minimized");
        if(!IsWindowVisible(press.foreground))return reject(L"window_hidden");
        if(FAILED(DwmGetWindowAttribute(press.foreground,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))))
            return reject(L"cloak_unavailable");
        if(cloaked)return reject(L"window_cloaked");
        DWORD pid=0;
        if(!GetClassNameW(press.foreground,windowClass,256)||
            GetWindowThreadProcessId(press.foreground,&pid)!=press.thread||pid!=press.pid)return reject(L"identity_changed");
        Identity id;
        id.hwnd=press.foreground;id.pid=pid;id.thread=press.thread;id.monitor=press.monitor;id.bounds=press.bounds;
        id.process=std::make_shared<Process>(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid));
        if(!id.process->value){if(diagnostics)diagnostics->Record(L"process_unavailable",pid);return {};}
        auto ownLevel=Integrity(GetCurrentProcess()),targetLevel=Integrity(id.process->value);
        id.events=diagnostics;
        if(!AllowedIntegrity(ownLevel,targetLevel)){
            if(!Delegatable(ownLevel,targetLevel,diagnostics&&diagnostics->enabled.load())){
                id.Trace(L"integrity_ineligible");return {};
            }
            id.delegated=std::make_shared<std::atomic_bool>(true);
        }
        wchar_t image[32768]{};DWORD length=32768;
        FILETIME exit{},kernel{},user{};
        if(!QueryFullProcessImageNameW(id.process->value,0,image,&length)||
            !TargetApplication(std::wstring(image,length),windowClass)||
            !GetProcessTimes(id.process->value,&id.created,&exit,&kernel,&user))return reject(L"process_ineligible");
        id.image.assign(image,length);id.windowClass=windowClass;
        id.shell=GetShellWindow();GetWindowThreadProcessId(id.shell,&id.shellPid);
        if(id.shellPid)id.shellProcess=std::make_shared<Process>(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,id.shellPid));

        MONITORINFO info{sizeof(info)};
        WINDOWPLACEMENT placement{sizeof(placement)};
        if(!GetMonitorInfoW(id.monitor,&info)||!EqualRect(&info.rcMonitor,&id.bounds)||
            MonitorFromWindow(id.hwnd,MONITOR_DEFAULTTONULL)!=id.monitor)return reject(L"monitor_changed");
        if(!magic::shell::WindowCoversMonitor(id.hwnd,id.bounds))return reject(L"coverage_changed");
        if(!GetWindowPlacement(id.hwnd,&placement))return reject(L"placement_unavailable");
        id.restore=placement.showCmd==SW_SHOWMAXIMIZED?SW_SHOWMAXIMIZED:SW_RESTORE;
        auto cookie=++serial;
        id.property=L"MagicCommunity.WinD."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64())+L"."+std::to_wstring(cookie);
        id.cookie=reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(cookie));
        // A window property belongs to the HWND object and disappears on
        // destruction, including same-process/same-thread numeric HWND reuse.
        if(!id.delegated&&!SetPropW(id.hwnd,id.property.c_str(),id.cookie)){id.Trace(L"identity_unavailable");return {};}
        id.Trace(id.delegated?L"candidate_high":L"candidate",press.at);
        return id;
    }
    bool Live(Identity const &id)const{
        DWORD pid=0;
        FILETIME created{},exit{},kernel{},user{};
        return id.process&&id.process->value&&WaitForSingleObject(id.process->value,0)==WAIT_TIMEOUT&&
            GetWindowThreadProcessId(id.hwnd,&pid)==id.thread&&pid==id.pid&&
            GetProcessTimes(id.process->value,&created,&exit,&kernel,&user)&&CompareFileTime(&created,&id.created)==0&&
            (id.delegated?id.delegated->load():GetPropW(id.hwnd,id.property.c_str())==id.cookie)&&HasClass(id.hwnd,id.windowClass.c_str());
    }
    bool Iconic(Identity const &id)const{return IsIconic(id.hwnd)!=FALSE;}
    bool IntentCurrent()const{return UnchangedChordInput();}
    bool ContextValid(Identity const &id)const{
        DWORD cloaked=0;MONITORINFO info{sizeof(info)};
        return Live(id)&&SUCCEEDED(DwmGetWindowAttribute(id.hwnd,DWMWA_CLOAKED,&cloaked,sizeof(cloaked)))&&!cloaked&&
            GetMonitorInfoW(id.monitor,&info)&&EqualRect(&id.bounds,&info.rcMonitor)&&
            MonitorFromWindow(id.hwnd,MONITOR_DEFAULTTONULL)==id.monitor;
    }
    bool Suppressed(Identity const &id)const{
        WINDOWPLACEMENT placement{sizeof(placement)};
        if(!ContextValid(id)||!Iconic(id)||!GetWindowPlacement(id.hwnd,&placement)||
            placement.showCmd!=SW_SHOWMINIMIZED||Foreground()==id.hwnd)return false;
        // IsIconic and ShowWindowAsync acceptance alone are not visibility evidence.
        // These USER32 samples do not prove a stale exclusive-GPU frame is gone.
        for(auto point:{POINT{(id.bounds.left+id.bounds.right)/2,(id.bounds.top+id.bounds.bottom)/2},
            POINT{id.bounds.left+2,id.bounds.top+2},POINT{id.bounds.right-3,id.bounds.bottom-3}})
            if(GetAncestor(WindowFromPoint(point),GA_ROOT)==id.hwnd)return false;
        return !CoversDesktop(id);
    }
    bool Restored(Identity const &id)const{
        return ContextValid(id)&&!Iconic(id)&&IsWindowVisible(id.hwnd)&&
            GetAncestor(Foreground(),GA_ROOT)==id.hwnd&&magic::shell::WindowCoversMonitor(id.hwnd,id.bounds);
    }
    bool Witness(Identity const &id,DesktopShortcutForeground const &event)const{
        DWORD pid=0;RECT rect{};
        if(!event.valid||!ContextValid(id)||!id.shellProcess||!id.shellProcess->value||
            WaitForSingleObject(id.shellProcess->value,0)!=WAIT_TIMEOUT||GetShellWindow()!=id.shell||
            GetWindowThreadProcessId(event.window,&pid)!=event.thread||pid!=event.pid||
            !GetWindowRect(event.window,&rect)||!EqualRect(&rect,&event.bounds)||!Desktop(event.window))return false;
        POINT center{(id.bounds.left+id.bounds.right)/2,(id.bounds.top+id.bounds.bottom)/2};
        if(!PtInRect(&rect,center))return false;
        if(pid==id.shellPid)return true;
        // A promoted transparent renderer can itself be the desktop foreground.
        // The renderer may receive focus before WINDOWPOS publishes its marker.
        // A physical chord receipt plus the exact view/game/Explorer sandwich
        // is independent evidence. Never infer intent from focus alone.
        if(!HasClass(event.window,L"MagicCompositionTrialWindow"))return false;
        bool tagged=event.marker&&MagicDesktopShowRead(event.window)==event.marker&&
            MagicDesktopShowFresh(event.marker,MagicDesktopShowNow());
        if(!tagged){
            if(!event.showInput||!IntentCurrent()||event.window!=Foreground()||
               !ResidualBehindView(id,event.window))return false;
            id.Trace(L"view_residual_verified",event.at);
            return true;
        }
        Process process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid));
        wchar_t own[32768]{},image[32768]{};DWORD length=32768;
        DWORD ownLength=GetModuleFileNameW(nullptr,own,32768);
        if(!process.value||WaitForSingleObject(process.value,0)!=WAIT_TIMEOUT||!ownLength||ownLength>=32768||
            !QueryFullProcessImageNameW(process.value,0,image,&length))return false;
        std::wstring expected(own,ownLength);auto slash=expected.find_last_of(L"\\/");
        if(slash==expected.npos)return false;expected.resize(slash+1);expected+=L"MagicDesktopComposition.exe";
        return SameImageFile(expected,image)&&MonitorFromWindow(event.window,MONITOR_DEFAULTTONULL)==id.monitor;
    }
    bool TargetWitness(Identity const &id,DesktopShortcutForeground const &event)const{
        DWORD pid=0;RECT rect{};
        return event.valid&&event.window==id.hwnd&&ContextValid(id)&&
            GetWindowThreadProcessId(event.window,&pid)==event.thread&&pid==event.pid&&
            event.pid==id.pid&&event.thread==id.thread&&GetWindowRect(event.window,&rect)&&
            EqualRect(&rect,&event.bounds);
    }
    bool MinimizeReclaim(Identity const &id)const{
        // Called only with a fresh exact-window desktop witness and a two-attempt
        // cohort budget. Never activate, restack, inject or retry indefinitely.
        return !id.delegated&&IntentCurrent()&&ContextValid(id)&&Foreground()==id.hwnd&&
            IsWindowEnabled(id.hwnd)&&!(GetWindowLongPtrW(id.hwnd,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)&&
            magic::shell::WindowCoversMonitor(id.hwnd,id.bounds)&&ShowWindowAsync(id.hwnd,SW_MINIMIZE);
    }
    bool RecoverOnExit(Identity const &id)const{
        // Unwind only our confirmed receipt in its still-visible desktop context.
        // A manual desktop/application switch wins; never activate across it.
        return !id.delegated&&ContextValid(id)&&Iconic(id)&&DesktopForeground()&&ShowWindowAsync(id.hwnd,id.restore);
    }

    static bool SameFileObject(std::wstring const &expected,wchar_t const *actual,DWORD flags=FILE_ATTRIBUTE_NORMAL){
        Process first(CreateFileW(expected.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,flags,nullptr));
        Process second(CreateFileW(actual,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,flags,nullptr));
        if(first.value==INVALID_HANDLE_VALUE)first.value=nullptr;
        if(second.value==INVALID_HANDLE_VALUE)second.value=nullptr;
        if(!first.value||!second.value)return false;
        BY_HANDLE_FILE_INFORMATION a{},b{};
        if(GetFileInformationByHandle(first.value,&a)&&GetFileInformationByHandle(second.value,&b)&&
            (a.nFileIndexHigh||a.nFileIndexLow)&&(b.nFileIndexHigh||b.nFileIndexLow))
            return a.dwVolumeSerialNumber==b.dwVolumeSerialNumber&&
                a.nFileIndexHigh==b.nFileIndexHigh&&a.nFileIndexLow==b.nFileIndexLow;
        wchar_t left[32768]{},right[32768]{};
        DWORD l=GetFinalPathNameByHandleW(first.value,left,32768,FILE_NAME_NORMALIZED);
        DWORD r=GetFinalPathNameByHandleW(second.value,right,32768,FILE_NAME_NORMALIZED);
        return l&&l<32768&&r&&r<32768&&!_wcsicmp(left,right);
    }
    static bool SameImageFile(std::wstring const &expected,wchar_t const *actual){
        std::wstring path(actual);auto a=expected.find_last_of(L"\\/"),b=path.find_last_of(L"\\/");
        if(a==expected.npos||b==path.npos||_wcsicmp(expected.c_str()+a+1,path.c_str()+b+1))return false;
        auto parent=path.substr(0,b);auto sibling=expected.substr(0,a);
        // A hard link outside this installation is the same file but not a
        // renderer in our directory. Resolve directory identity separately.
        return SameFileObject(sibling,parent.c_str(),FILE_FLAG_BACKUP_SEMANTICS)&&SameFileObject(expected,actual);
    }
    bool ResidualBehindView(Identity const &id,HWND view)const{
        if(!view||view==id.hwnd||!HasClass(view,L"MagicCompositionTrialWindow")||
            !IsWindowVisible(view)||IsIconic(view)||!IsWindowEnabled(view))return false;
        if(!IsWindowEnabled(id.hwnd)||(GetWindowLongPtrW(id.hwnd,GWL_EXSTYLE)&WS_EX_TOOLWINDOW))return false;
        DWORD viewCloaked=0;
        if(FAILED(DwmGetWindowAttribute(view,DWMWA_CLOAKED,&viewCloaked,sizeof(viewCloaked)))||viewCloaked)return false;
        HWND owner=GetWindow(view,GW_OWNER);
        if(!owner||!Desktop(owner)||MonitorFromWindow(view,MONITOR_DEFAULTTONULL)!=id.monitor)return false;
        DWORD viewPid=0;DWORD viewThread=GetWindowThreadProcessId(view,&viewPid);
        if(!viewThread||!viewPid)return false;
        Process process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,viewPid));
        if(!process.value||WaitForSingleObject(process.value,0)!=WAIT_TIMEOUT)return false;
        wchar_t own[32768]{},image[32768]{};DWORD length=32768;
        DWORD ownLength=GetModuleFileNameW(nullptr,own,32768);
        if(!ownLength||ownLength>=32768||!QueryFullProcessImageNameW(process.value,0,image,&length))return false;
        std::wstring sibling(own,ownLength);auto slash=sibling.find_last_of(L"\\/");
        if(slash==sibling.npos)return false;sibling.resize(slash+1);sibling+=L"MagicDesktopComposition.exe";
        if(!SameImageFile(sibling,image))return false;
        FILETIME created{},exit{},kernel{},user{};
        if(!GetProcessTimes(process.value,&created,&exit,&kernel,&user))return false;
        RECT surface{},overlap{};
        if(!GetWindowRect(view,&surface)||!IntersectRect(&overlap,&surface,&id.bounds))return false;
        if(!ResidualOrder(view,id.hwnd,owner,[](HWND h){return GetWindow(h,GW_HWNDNEXT);},
            [&](HWND h){
                if(!IsWindowVisible(h)||IsIconic(h))return false;
                DWORD cloaked=0;
                if(FAILED(DwmGetWindowAttribute(h,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))))return true;
                if(cloaked)return false;
                RECT bounds{};
                return !GetWindowRect(h,&bounds)||IntersectRect(&overlap,&surface,&bounds)!=FALSE;
            }))return false;
        DWORD samePid=0;FILETIME sameCreated{};MONITORINFO sameMonitor{sizeof(sameMonitor)};
        RECT sameSurface{};DWORD sameCloaked=0;
        return Live(id)&&IsWindowVisible(id.hwnd)&&!IsIconic(id.hwnd)&&IsWindowEnabled(id.hwnd)&&!(GetWindowLongPtrW(id.hwnd,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)&&
            GetMonitorInfoW(id.monitor,&sameMonitor)&&EqualRect(&sameMonitor.rcMonitor,&id.bounds)&&
            MonitorFromWindow(id.hwnd,MONITOR_DEFAULTTONULL)==id.monitor&&magic::shell::WindowCoversMonitor(id.hwnd,id.bounds)&&
            IsWindowVisible(view)&&!IsIconic(view)&&IsWindowEnabled(view)&&
            GetWindowRect(view,&sameSurface)&&EqualRect(&surface,&sameSurface)&&
            SUCCEEDED(DwmGetWindowAttribute(view,DWMWA_CLOAKED,&sameCloaked,sizeof(sameCloaked)))&&!sameCloaked&&
            GetWindowThreadProcessId(view,&samePid)==viewThread&&samePid==viewPid&&
            GetWindow(view,GW_OWNER)==owner&&Desktop(owner)&&
            MonitorFromWindow(view,MONITOR_DEFAULTTONULL)==id.monitor&&
            WaitForSingleObject(process.value,0)==WAIT_TIMEOUT&&
            GetProcessTimes(process.value,&sameCreated,&exit,&kernel,&user)&&
            CompareFileTime(&created,&sameCreated)==0;
    }
    // A window below the game cannot obscure it. Keep walking to the real
    // wallpaper owner, but only test for obstructions between view and game.
    template<class Next,class Obstructs>
    static bool ResidualOrder(HWND view,HWND target,HWND owner,Next next,Obstructs obstructs){
        if(!view||!target||!owner||view==target||view==owner||target==owner)return false;
        HWND seen[2048];unsigned count=0;bool found=false;
        for(HWND below=next(view);below;below=next(below)){
            if(count==2048||below==view)return false;
            for(unsigned prior=0;prior<count;++prior)if(seen[prior]==below)return false;
            seen[count++]=below;
            if(below==owner)return found;
            if(below==target){found=true;continue;}
            if(!found&&obstructs(below))return false;
        }
        return false;
    }
    bool CoversDesktop(Identity const &id)const{
        MONITORINFO info{sizeof(info)};
        POINT center{(id.bounds.left+id.bounds.right)/2,(id.bounds.top+id.bounds.bottom)/2};
        if(!Live(id)||!GetMonitorInfoW(id.monitor,&info)||!EqualRect(&id.bounds,&info.rcMonitor)||
            MonitorFromWindow(id.hwnd,MONITOR_DEFAULTTONULL)!=id.monitor||
            !magic::shell::WindowCoversMonitor(id.hwnd,id.bounds))return false;
        auto hit=GetAncestor(WindowFromPoint(center),GA_ROOT);
        return hit==id.hwnd||ResidualBehindView(id,hit);
    }
    bool Minimize(Identity const &id)const{
        if(id.delegated||!IntentCurrent()||!ContextValid(id)||!DesktopForeground()||!CoversDesktop(id))return false;
        // The bounded layer walk may have raced a new user foreground. Recheck
        // the exact target and native desktop immediately before enqueuing.
        MONITORINFO info{sizeof(info)};
        return IntentCurrent()&&ContextValid(id)&&DesktopForeground()&&Live(id)&&IsWindowEnabled(id.hwnd)&&
            GetMonitorInfoW(id.monitor,&info)&&EqualRect(&info.rcMonitor,&id.bounds)&&
            MonitorFromWindow(id.hwnd,MONITOR_DEFAULTTONULL)==id.monitor&&
            magic::shell::WindowCoversMonitor(id.hwnd,id.bounds)&&ShowWindowAsync(id.hwnd,SW_MINIMIZE);
    }
    bool Restore(Identity const &id)const{
        return !id.delegated&&ContextValid(id)&&Live(id)&&Iconic(id)&&RestoreContext()&&ShowWindowAsync(id.hwnd,id.restore);
    }
    void Release(Identity const &id)const{
        if(id.delegated){id.delegated->store(false);return;}
        if(GetPropW(id.hwnd,id.property.c_str())==id.cookie)RemovePropW(id.hwnd,id.property.c_str());
    }
};
// Platform substitution exercises the same transition code without sending
// keyboard input, changing audio or touching a third-party window.
template<class Platform=DesktopShortcutWindows> struct DesktopShortcutRepair {
    using Identity=typename Platform::Identity;
    enum class Phase{Idle,AwaitDesktop,ConfirmMinimize,Owned,AwaitRestore,ConfirmRestore,Uncertain,NativeSettling};
    using Foreground=DesktopShortcutForeground;
    Platform platform;
    std::optional<Identity> target;
    std::optional<Foreground> handoff;
    Phase phase=Phase::Idle;
    ULONGLONG settleAt=0,until=0,pressedAt=0,witnessAt=0,suppressedAt=0;
    unsigned attempts=0;
    bool restoreWanted=false,minimizeQueued=false,suppressionSeen=false,deferredLayerCheck=false;
    std::atomic<unsigned long long> minimized{0},restored{0};
    ~DesktopShortcutRepair(){Close();}
    bool ContextValid()const{
        if constexpr(requires{platform.ContextValid(*target);})return platform.ContextValid(*target);
        return true;
    }
    bool IntentCurrent()const{
        if constexpr(requires{platform.IntentCurrent();})return platform.IntentCurrent();
        return true;
    }
    bool Suppressed()const{
        if constexpr(requires{platform.Suppressed(*target);})return platform.Suppressed(*target);
        return platform.Iconic(*target); // Compatibility for the original deterministic driver.
    }
    bool Restored()const{
        if constexpr(requires{platform.Restored(*target);})return platform.Restored(*target);
        return !platform.Iconic(*target);
    }
    void Clear(){
        if(target)platform.Release(*target);
        target.reset();handoff.reset();phase=Phase::Idle;restoreWanted=minimizeQueued=deferredLayerCheck=false;settleAt=until=pressedAt=witnessAt=suppressedAt=0;attempts=0;suppressionSeen=false;
    }
    void Close(){
        if(target&&minimizeQueued&&platform.Live(*target)){
            if constexpr(requires{platform.RecoverOnExit(*target);})
                if((phase==Phase::Owned||phase==Phase::Uncertain||phase==Phase::ConfirmMinimize)&&Suppressed())
                    (void)platform.RecoverOnExit(*target);
        }
        Clear();
    }
    void Timeout(){
        if constexpr(requires{platform.Suppressed(*target);}){
            // A queued foreign async request cannot be cancelled. Retain its exact
            // receipt without polling so late success is not silently forgotten.
            if(target&&minimizeQueued&&platform.Live(*target)){phase=Phase::Uncertain;settleAt=until=0;return;}
        }
        Clear();
    }
    bool NeedsTimer()const{return phase!=Phase::Idle&&phase!=Phase::Owned&&phase!=Phase::Uncertain;}
    bool ReclaimInputWindow(ULONGLONG now)const{
        // Owned has no timer, but releasing this very Win+D chord is still part
        // of its short witness. Other input continues to invalidate the receipt.
        return target&&!restoreWanted&&attempts<2&&
            (phase==Phase::AwaitDesktop||phase==Phase::NativeSettling||phase==Phase::ConfirmMinimize||phase==Phase::Owned)&&
            witnessAt&&witnessAt>=pressedAt&&now>=witnessAt&&now-witnessAt<=90&&
            now>=pressedAt&&now-pressedAt<=300;
    }
    bool FreshWitness(ULONGLONG now)const{return ReclaimInputWindow(now)&&IntentCurrent();}
    bool Reclaim(ULONGLONG now,bool targetActivation=false){
        if(handoff||!target||restoreWanted||attempts>=2||(attempts&&(!targetActivation||!suppressionSeen))||!FreshWitness(now)||!ContextValid()||
            platform.Foreground()!=target->hwnd||platform.Iconic(*target)||!platform.CoversDesktop(*target))return false;
        if constexpr(requires{platform.MinimizeReclaim(*target);}){
            if(platform.MinimizeReclaim(*target)){
                ++attempts;minimizeQueued=true;suppressionSeen=false;phase=Phase::ConfirmMinimize;until=now+700;return true;
            }
        }
        return false;
    }
    // A Windows show-desktop transition can arrive without a low-level D edge.
    // Only the adjacent, still-fullscreen foreground is eligible. The fallback
    // may queue a verified isolation but must never force a minimize or restore.
    bool RecoverTransition(Foreground const &prior,Foreground const &event,DesktopShortcutPress const &press,ULONGLONG now){
        if(target||phase!=Phase::Idle||!event.showInput||!event.Follows(prior,now)||
            !press.valid||!press.fullscreen||press.foreground!=prior.window||press.pid!=prior.pid||
            press.thread!=prior.thread||platform.Foreground()!=event.window||!platform.DesktopForeground()||
            !IntentCurrent())return false;
        auto id=platform.Capture(press);
        if(!id)return false;
        if(!platform.Witness(*id,event)||platform.Iconic(*id)||!IntentCurrent()){
            platform.Release(*id);return false;
        }
        target=std::move(id);handoff=event;
        phase=Phase::AwaitDesktop;pressedAt=event.at;settleAt=now;until=event.at+250;
        Trace(event.marker||event.window==GetShellWindow()?L"foreground_handoff":L"verified_layer_handoff");
        Tick(now);
        return true;
    }
    void ObserveForeground(Foreground const &event,ULONGLONG now){
        if(!target||!event.valid||now<event.at||now-event.at>90||event.at<pressedAt)return;
        if constexpr(requires{platform.Witness(*target,event);}){
            if((phase==Phase::AwaitDesktop||phase==Phase::ConfirmMinimize||phase==Phase::Owned||
                phase==Phase::NativeSettling)&&platform.Witness(*target,event)){
                witnessAt=event.at;
                // Real foreground may already have returned to the original
                // fullscreen target before this earlier desktop event is read.
                if(Reclaim(now))return;
            }
        }
        if constexpr(requires{platform.TargetWitness(*target,event);}){
            // A second request requires actual suppression observed after the
            // first enqueue and a later exact-target foreground callback. A
            // title/location callback while ShowWindowAsync is pending cannot
            // spend this budget or issue a concurrent duplicate.
            if(suppressionSeen&&event.at>=suppressedAt&&platform.TargetWitness(*target,event)&&Reclaim(now,true))return;
        }
        Observe(EVENT_SYSTEM_FOREGROUND,event.window,now);
    }
    void Press(DesktopShortcutPress const &press,ULONGLONG now){
        if(target&&(!platform.Live(*target)||!ContextValid()))Clear();
        if(target&&phase==Phase::Owned&&!platform.Iconic(*target)){Clear();}
        if(phase==Phase::AwaitDesktop||phase==Phase::NativeSettling){Clear();return;}
        if(phase==Phase::ConfirmRestore){Clear();return;}
        if(phase==Phase::ConfirmMinimize){
            if(!platform.OriginDesktop(press)){Timeout();return;}
            restoreWanted=!restoreWanted;settleAt=press.at+160;return;
        }
        if(phase==Phase::Uncertain){
            if(!platform.OriginDesktop(press)||!Suppressed()){Clear();return;}
            phase=Phase::AwaitRestore;settleAt=press.at;return;
        }
        if(phase==Phase::Owned||phase==Phase::AwaitRestore){
            if(!platform.OriginDesktop(press)){Clear();return;}
            phase=phase==Phase::Owned?Phase::AwaitRestore:Phase::Owned;
            settleAt=press.at+160;return;
        }
        if(!press.valid||now<press.at||now-press.at>400){
            if constexpr(requires{platform.diagnostics;})if(platform.diagnostics)
                platform.diagnostics->Record(press.valid?L"press_expired":L"window_replaced",press.pid,press.at);
            return;
        }
        target=platform.Capture(press);
        if constexpr(requires{platform.diagnostics;}){
            if(!target&&platform.diagnostics)platform.diagnostics->Record(press.fullscreen?L"capture_declined":L"not_fullscreen",press.pid,press.at);
        }
        if(target){phase=Phase::AwaitDesktop;pressedAt=press.at;settleAt=press.at+160;until=press.at+800;}
    }
    void Trace(const wchar_t* stage)const{
        if constexpr(requires{target->Trace(stage,pressedAt);})if(target)target->Trace(stage,pressedAt);
    }
    void Tick(ULONGLONG now){
        if(!target)return;
        if(!platform.Live(*target)||!ContextValid()){Clear();return;}
        if(phase==Phase::AwaitDesktop){
            if(now>=until||!IntentCurrent()){Trace(now>=until?L"desktop_timeout":L"input_changed");Clear();return;}
            if(now<settleAt)return;
            if constexpr(requires{platform.Witness(*target,*handoff);}){
                if(handoff&&(platform.Foreground()!=handoff->window||!platform.Witness(*target,*handoff)||
                    platform.Iconic(*target))){Trace(L"handoff_changed");Clear();return;}
            }
            if(platform.Iconic(*target)){
                Trace(L"windows_minimized");
                if(FreshWitness(now)&&Suppressed()){suppressionSeen=true;suppressedAt=now;phase=Phase::NativeSettling;until=witnessAt+90;return;}
                Clear();return;
            }
            if(!platform.DesktopForeground()){
                if(platform.Foreground()!=target->hwnd){Trace(L"foreground_changed");Clear();}
                return;
            }
            if(!platform.CoversDesktop(*target)){
                // Explorer can report desktop foreground before the transparent
                // composition view has settled in the Z order. Use at most the
                // original settle time; never move without a new positive hit.
                if(!deferredLayerCheck&&now<pressedAt+160){
                    deferredLayerCheck=true;settleAt=pressedAt+160;Trace(L"layers_settling");return;
                }
                Trace(L"no_residual");Clear();return;
            }
            Trace(L"residual");
            // Only after Windows has shown the desktop AND a fullscreen window
            // still covers it. A queued transaction owns the identity cookie.
            if constexpr(requires{platform.isolate(*target);}){
                if(platform.isolate&&IntentCurrent()&&platform.isolate(*target)){
                    target.reset();Clear();return;
                }
            }
            if(handoff){Trace(L"handoff_declined");Clear();return;}
            if(!platform.Minimize(*target)){Clear();return;}
            ++attempts;minimizeQueued=true;phase=Phase::ConfirmMinimize;until=now+700;
        }else if(phase==Phase::NativeSettling){
            if(now>=until||!IntentCurrent()){Clear();return;}
            // Wait only for an exact-target foreground receipt, at most 90ms.
            // An unminimized sample alone never authorizes a second request.
        }else if(phase==Phase::ConfirmMinimize){
            if(Suppressed()){
                suppressionSeen=true;suppressedAt=now;
                ++minimized;
                phase=restoreWanted?Phase::AwaitRestore:Phase::Owned;
                if(restoreWanted)Tick(now);
            }else if(now>=until||(!platform.DesktopForeground()&&platform.Foreground()!=target->hwnd))Timeout();
        }else if(phase==Phase::AwaitRestore){
            if(!platform.Iconic(*target)){Clear();return;}
            if(now<settleAt)return;
            if(!platform.RestoreContext()||!platform.Restore(*target)){Timeout();return;}
            phase=Phase::ConfirmRestore;until=now+700;
        }else if(phase==Phase::ConfirmRestore){
            if(Restored()){++restored;Clear();}
            else if(now>=until||!platform.RestoreContext())Timeout();
        }
    }
    // now is supplied by the relay, never by a delayed WinEvent timestamp.
    // A proven foreground transition removes the fixed settle delay; the timer
    // remains only a bounded fallback if Windows did not deliver that event.
    void Observe(DWORD event,HWND window,ULONGLONG now=0){
        if(!target)return;
        if(window==target->hwnd&&(event==EVENT_OBJECT_CREATE||event==EVENT_OBJECT_DESTROY)){Clear();return;}
        if(!platform.Live(*target)||!ContextValid()){Clear();return;}
        if(window==target->hwnd&&event==EVENT_SYSTEM_MINIMIZESTART&&now&&phase==Phase::ConfirmMinimize){Tick(now);return;}
        if(window==target->hwnd&&event==EVENT_SYSTEM_MINIMIZEEND&&!platform.Iconic(*target)){
            if(phase==Phase::ConfirmRestore&&Restored())++restored;
            Clear();return;
        }
        if(event==EVENT_SYSTEM_FOREGROUND&&window==platform.Foreground()&&platform.Desktop(window)){
            if(now&&(phase==Phase::AwaitDesktop||phase==Phase::AwaitRestore)){
                if(!deferredLayerCheck||phase==Phase::AwaitRestore)settleAt=now;
                Tick(now);
            }
            return;
        }
        if(event!=EVENT_SYSTEM_FOREGROUND||window!=platform.Foreground())return;
        if(window==target->hwnd&&phase==Phase::ConfirmRestore&&Restored()){++restored;Clear();return;}
        if((phase==Phase::AwaitRestore||phase==Phase::ConfirmRestore)&&platform.RestoreContext()){
            if(now&&phase==Phase::AwaitRestore){settleAt=now;Tick(now);}
            return;
        }
        if(window==target->hwnd&&(phase==Phase::AwaitDesktop||phase==Phase::ConfirmMinimize))return;
        if(phase==Phase::Uncertain)return; // Explicit action/destroy closes the receipt.
        if(minimizeQueued&&(phase==Phase::ConfirmMinimize||phase==Phase::ConfirmRestore)){Timeout();return;}
        Clear();
    }
};
}
