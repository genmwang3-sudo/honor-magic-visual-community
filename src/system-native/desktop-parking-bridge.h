#pragma once
#include "desktop-shortcut.h"
#include "desktop-parking-group.h"
#include "desktop-parking-compat.h"

namespace magic::system::parking {
struct Bridge {
    using Identity=DesktopShortcutWindows::Identity;
    using Destination=GUID;
    struct Ticket { Identity id;std::wstring marker; };
    DesktopShortcutWindows windows;
    Shell shell;
    DesktopIsolationInput const* intent=nullptr;
    ULONGLONG queued=0;
    bool submitted=false;
    std::atomic<ULONGLONG>* lateOutbound=nullptr;
    std::uint64_t Now()const{return GetTickCount64();}
    bool Open(Identity const&id,GUID const&destination){
        // Never move a target which the bounded Dock snapshot cannot represent.
        if(id.image.size()<=4||id.image.size()>1024||_wcsicmp(id.image.c_str()+id.image.size()-4,L".exe")){
            id.Trace(L"image_ineligible",queued);return false;
        }
        GUID observed{};
        return ProbeDesktopOnceMore([&]() -> std::optional<bool>{
            shell=Shell{};
            bool opened=shell.Open(id.hwnd,destination,bool(id.delegated));
            if(observed!=GUID_NULL&&shell.source!=observed){id.Trace(L"source_changed",queued);return false;}
            observed=shell.source;
            if(opened)return true;
            id.Trace(shell.retryable?L"shell_not_ready":L"view_ineligible",queued);
            if(shell.retryable)return {};
            return false;
        },[&]{
            return Eligible(id);
        },[&]{id.Trace(L"shell_retry",queued);Sleep(8);});
    }
    bool SameSource(Identity const&id,Bridge const&other,Ticket const&ticket)const{
        return shell.source==other.shell.source&&shell.destination==other.shell.destination&&
            id.shell==ticket.id.shell&&id.shellPid==ticket.id.shellPid&&
            ticket.id.shellProcess&&WaitForSingleObject(ticket.id.shellProcess->value,0)==WAIT_TIMEOUT;
    }
    static void Release(Identity const&id){DesktopShortcutWindows{}.Release(id);}
    bool Validated()const{return shell.validated;}
    bool Live(Ticket const&t)const{return windows.Live(t.id);}
    mutable DesktopPreflight preflight;
    bool SameSession(Ticket const&t)const{
        MONITORINFO info{sizeof(info)};
        return Live(t)&&GetShellWindow()==t.id.shell&&t.id.shellProcess&&
            WaitForSingleObject(t.id.shellProcess->value,0)==WAIT_TIMEOUT&&
            GetMonitorInfoW(t.id.monitor,&info)&&EqualRect(&info.rcMonitor,&t.id.bounds)&&
            MonitorFromWindow(t.id.hwnd,MONITOR_DEFAULTTONULL)==t.id.monitor;
    }
    template<class Read> bool Verify(Ticket const&t,const wchar_t* failure,Read read)const{
        if(submitted)return read(nullptr);
        bool ok=preflight.Check(read,[&]{return InputValid()&&SameSession(t)&&Eligible(t.id);},
            [&]{t.id.Trace(L"preflight_retry",queued);Sleep(8);});
        if(!ok)t.id.Trace(failure,queued);
        return ok;
    }
    bool Context(Ticket const&t)const{
        if(!SameSession(t)){if(!submitted)t.id.Trace(L"session_changed",queued);return false;}
        return Verify(t,L"current_unconfirmed",[&](bool* transient){return shell.SameDesktop(transient);});
    }
    bool AtOrigin(Ticket const&t)const{
        return Verify(t,L"origin_unconfirmed",[&](bool* transient){return shell.At(t.id.hwnd,shell.source,true,transient);});
    }
    bool AtParking(Ticket const&t)const{return shell.At(t.id.hwnd,shell.destination,false);}
    static DWORD CurrentInput(DesktopIsolationInput const* stamp){
        return stamp?stamp->Current([]{
            LASTINPUTINFO last{sizeof(last)};
            return GetLastInputInfo(&last)?last.dwTime:DWORD(0);
        }):0;
    }
    bool InputValid()const{return CurrentInput(intent)&&Now()-queued<250;}
    bool Eligible(Identity const&id)const{
        auto reject=[&](const wchar_t* reason){id.Trace(reason,queued);return false;};
        if(!InputValid())return reject(L"input_expired");
        if(!windows.ContextValid(id))return reject(L"target_changed");
        if(!windows.DesktopForeground())return reject(L"desktop_lost");
        if(windows.Iconic(id)||!windows.CoversDesktop(id))return reject(L"residual_changed");
        if(!IsWindowEnabled(id.hwnd)||(GetWindowLongPtrW(id.hwnd,GWL_EXSTYLE)&WS_EX_TOOLWINDOW))
            return reject(L"target_disabled");
        return InputValid()||reject(L"input_expired");
    }
    std::optional<Ticket> Prepare(Identity const&id)const{
        wchar_t origin[40]{},dest[40]{};
        if(!Eligible(id)||!StringFromGUID2(shell.source,origin,40)||!StringFromGUID2(shell.destination,dest,40))return {};
        return Ticket{id,id.property+L".Return."+origin+L"."+dest};
    }
    // The owner retains the original icon and cookie before handing off. One
    // receipt on the same HWND survives broker exit until the window dies. It
    // carries only the phase and the origin/parking pair, never an app title.
    bool RetainDock(Ticket const&t)const{return Live(t);}
    void ReleaseDock(Ticket const&)const{}
    template<class P> bool WriteJournal(Ticket const&t,P phase)const{
        // Only the authorized helper can write the real journal on a high
        // window. The broker retains its own in-memory ticket and verifies OS state.
        if(t.id.delegated)return Live(t);
        auto value=reinterpret_cast<HANDLE>(1+static_cast<UINT_PTR>(phase));
        return Live(t)&&SetPropW(t.id.hwnd,t.marker.c_str(),value)&&GetPropW(t.id.hwnd,t.marker.c_str())==value;
    }
    bool EraseJournal(Ticket const&t)const{
        if(t.id.delegated)return Live(t);
        return Live(t)&&RemovePropW(t.id.hwnd,t.marker.c_str())!=nullptr;
    }
    bool Delegate(Ticket const&t,bool back){
        using Events=DesktopShortcutEvents;
        auto const&id=t.id;
        auto input=CurrentInput(intent);
        if(!id.events||!input||!Live(t)){
            id.Trace(L"relay_invalidated",queued);return false;
        }
        Events::Transfer call;
        call.queued=queued;call.input=input;call.window=id.hwnd;call.pid=id.pid;call.thread=id.thread;
        call.created=(ULONGLONG(id.created.dwHighDateTime)<<32)|id.created.dwLowDateTime;
        call.receipt=reinterpret_cast<UINT_PTR>(id.cookie);
        call.image=id.image;call.windowClass=id.windowClass;call.back=back;
        call.origin=shell.source;call.reserved=shell.destination;call.alive=id.delegated;
        // A key-up can legitimately advance the validated input stamp while
        // the event reader is busy. Refresh only the same chord, at claim time.
        bool claimed=false;
        auto result=id.events->Submit(std::move(call),[stamp=intent]{
            return CurrentInput(stamp);
        },lateOutbound,&claimed);
        if(!back)submitted=result!=Events::Outcome::Declined;
        id.Trace(result==Events::Outcome::Declined?(Now()-queued>=250?L"relay_expired":claimed?L"helper_declined":L"relay_unclaimed"):result==Events::Outcome::Uncertain?
                 L"helper_uncertain":back?L"return_submitted":L"move_submitted",queued);
        return result==Events::Outcome::Submitted;
    }
    bool MoveToParking(Ticket const&t){
        if(!AtOrigin(t)||!Context(t))return false;
        // If either check had to wait, verify both again without a pause
        // before the only outbound call. A new desktop is never a fallback.
        if(preflight.used&&(!AtOrigin(t)||!Context(t)))return false;
        if(!t.id.delegated&&!shell.MovableFrom(t.id.hwnd,true)){t.id.Trace(L"view_changed",queued);return false;}
        if(!Eligible(t.id))return false;
        if(t.id.delegated)return Delegate(t,false);
        submitted=true;
        auto hr=shell.manager->Move(shell.view.get(),shell.parking.get());
        t.id.Trace(SUCCEEDED(hr)?L"move_submitted":L"move_uncertain",queued);
        return SUCCEEDED(hr);
    }
    bool Suppressed(Ticket const&t)const{
        DWORD cloak=0;
        if(!Live(t)||GetForegroundWindow()==t.id.hwnd||
           FAILED(DwmGetWindowAttribute(t.id.hwnd,DWMWA_CLOAKED,&cloak,sizeof(cloak)))||!(cloak&DWM_CLOAKED_SHELL))return false;
        auto const&r=t.id.bounds;
        for(auto p:{POINT{(r.left+r.right)/2,(r.top+r.bottom)/2},POINT{r.left+2,r.top+2},POINT{r.right-3,r.bottom-3}})
            if(GetAncestor(WindowFromPoint(p),GA_ROOT)==t.id.hwnd)return false;
        return true;
    }
    template<class R> bool BindReturnIntent(Ticket const&t,R reason)const{
        // On shutdown only unwind on the unchanged original desktop.
        // The event reader is already stopped at shutdown. High-integrity
        // receipts are unwound once on the authenticated helper's close frame.
        if(t.id.delegated&&reason==R::Exit)return false;
        return Context(t)&&(reason==R::Exit||InputValid());
    }
    bool MoveToOrigin(Ticket const&t){
        if((!t.id.delegated&&!shell.MovableFrom(t.id.hwnd,false))||!Context(t)||!AtParking(t)||!Suppressed(t)||!InputValid())return false;
        if(t.id.delegated)return Delegate(t,true);
        submitted=true;
        auto hr=shell.manager->Move(shell.view.get(),shell.original.get());
        t.id.Trace(SUCCEEDED(hr)?L"return_submitted":L"return_uncertain",queued);
        return SUCCEEDED(hr);
    }
    bool Restored(Ticket const&t)const{
        return windows.ContextValid(t.id)&&IsWindowVisible(t.id.hwnd)&&!IsIconic(t.id.hwnd)&&AtOrigin(t);
    }
    // Deliberately no remove/create/switch methods on our Shell interface.
    bool OwnsParking(Ticket const&)const{return false;}
    bool ParkingSafeToRemove(Ticket const&)const{return false;}
    bool RemoveParking(Ticket const&)const{return false;}
};
using Flow=DesktopIsolationCandidate<Bridge>;
}
