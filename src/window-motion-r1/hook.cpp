#include "protocol.h"
#include <dwmapi.h>
#include <new>
#include <string>
#include <utility>

using namespace MagicMotionR1;
namespace {
HMODULE module=nullptr;
thread_local struct Remote *remote=nullptr;
thread_local UINT_PTR nextTimerId=0;
UINT BindMessage(){static const UINT id=RegisterWindowMessageW(BindMessageName);return id;}
UINT ControlMessage(){static const UINT id=RegisterWindowMessageW(ControlMessageName);return id;}
UINT DetachMessage(){static const UINT id=RegisterWindowMessageW(DetachMessageName);return id;}
UINT OwnerExitMessage(){static const UINT id=RegisterWindowMessageW(OwnerExitMessageName);return id;}
UINT NoticeMessage(){static const UINT id=RegisterWindowMessageW(NoticeMessageName);return id;}
constexpr wchar_t ConsentProperty[]=L"Magic.WindowMotion.R1.AllowSystemManaged";
constexpr UINT_PTR ConsentValue=0x31524d57;
std::wstring ImagePath(HANDLE process){wchar_t path[32768]{};DWORD n=32768;return QueryFullProcessImageNameW(process,0,path,&n)?std::wstring(path,n):L"";}
bool FixtureAllowed(HANDLE owner){
#ifdef MAGIC_WINDOW_MOTION_R1_TESTING
    wchar_t own[32768]{},sourceDesk[256]{},inputDesk[256]{};DWORD n=0;
    auto input=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
    bool isolated=input&&GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,sourceDesk,sizeof(sourceDesk),&n)&&
        GetUserObjectInformationW(input,UOI_NAME,inputDesk,sizeof(inputDesk),&n)&&wcscmp(sourceDesk,inputDesk)!=0;
    if(input)CloseDesktop(input);
    return isolated&&GetModuleFileNameW(nullptr,own,32768)&&_wcsicmp(own,ImagePath(owner).c_str())==0;
#else
    (void)owner;return false;
#endif
}
struct Remote {
    HANDLE mapping=nullptr,owner=nullptr,ownerWait=nullptr;Shared *shared=nullptr;HWND host=nullptr,waitHost=nullptr;
    UINT ownerExitMessage=0;std::uint64_t waitEpoch=0;
    UINT_PTR timerId=0;Ticket ticket{};ULONGLONG leaseUntil=0;
    bool restoreNeeded=false,detaching=false,fixture=false;
    bool StopOwnerWait()noexcept{
        // Only host cleanup calls this after registration succeeds, never CBT
        // or GETMESSAGE. The callback only posts one message, so waiting for its
        // in-flight completion cannot wait on this UI thread or foreign IPC.
        if(!ownerWait)return true;
#ifdef MAGIC_WINDOW_MOTION_R1_TESTING
        if(Read(shared->failWaitStop)){InterlockedExchange(&shared->lastCleanup,E_FAIL);Notify(Outcome::WaitStopFailed);return false;}
#endif
        if(!UnregisterWaitEx(ownerWait,INVALID_HANDLE_VALUE)){
            InterlockedExchange(&shared->lastCleanup,HRESULT_FROM_WIN32(GetLastError()));Notify(Outcome::WaitStopFailed);return false;
        }
        ownerWait=nullptr;InterlockedExchange(&shared->ownerWaitActive,0);InterlockedExchange(&shared->lastCleanup,S_OK);return true;
    }
    static VOID CALLBACK OwnerExited(PVOID context,BOOLEAN)noexcept{
        auto self=static_cast<Remote*>(context);
        if(!PostMessageW(self->waitHost,self->ownerExitMessage,static_cast<WPARAM>(self->waitEpoch),0))
            InterlockedExchange(&self->shared->ownerExitNotifyFailed,1);
    }
    ~Remote(){if(timerId&&host)KillTimer(host,timerId);if(host)DestroyWindow(host);if(shared)UnmapViewOfFile(shared);if(mapping)CloseHandle(mapping);if(owner)CloseHandle(owner);}
    bool Live()const noexcept{
        if(!shared||!owner||WaitForSingleObject(owner,0)!=WAIT_TIMEOUT)return false;
        auto const &c=shared->config;
        return c.source.pid==GetCurrentProcessId()&&c.source.tid==GetCurrentThreadId()&&
            c.source.birth==Birth(GetCurrentProcess())&&WindowMatches(c.source)&&WindowMatches(c.receiver)&&
            GetPropW(Window(c.source),SourceProperty)==reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(c.atom))&&
            GetPropW(Window(c.source),ConsentProperty)==reinterpret_cast<HANDLE>(ConsentValue)&&
            GetPropW(Window(c.receiver),ReceiverProperty)==reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(c.epoch));
    }
    bool SourceLive()const noexcept{
        auto const &c=shared->config;
        return c.source.pid==GetCurrentProcessId()&&c.source.tid==GetCurrentThreadId()&&
            WindowMatches(c.source)&&GetPropW(Window(c.source),SourceProperty)==reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(c.atom));
    }
    bool Notify(Outcome outcome)noexcept{
        InterlockedExchange(&shared->outcome,static_cast<LONG>(outcome));
#ifdef MAGIC_WINDOW_MOTION_R1_TESTING
        if(Read(shared->failNotice))return false;
#endif
        return PostMessageW(Window(shared->config.receiver),NoticeMessage(),static_cast<WPARAM>(shared->config.epoch),
            static_cast<LPARAM>(ticket.sequence))!=FALSE;
    }
    void StopTimer()noexcept{
        if(timerId&&host)KillTimer(host,std::exchange(timerId,0));
        InterlockedExchange(&shared->timerActive,0);InterlockedExchange64(&shared->timerId,0);
    }
    // Failed FALSE writes retain explicit responsibility. No retry timer is
    // left behind; one later Release/Detach is one explicit retry.
    bool Release(Outcome reason)noexcept{
        StopTimer();
        if(restoreNeeded){
            if(!SourceLive()){
                // HCBT_DESTROYWND itself is only a request. Count the old
                // attribute lifecycle as ended only after the HWND is gone,
                // never when another CBT hook may still veto destruction.
                if(Read(shared->destroyIntent)&&!WindowMatches(shared->config.source)){
                    restoreNeeded=false;InterlockedExchange(&shared->restorePending,0);
                    SetStage(*shared,detaching?Stage::Detached:Stage::Released);Notify(Outcome::Destroyed);return true;
                }
                InterlockedExchange(&shared->lastRestore,E_HANDLE);
                InterlockedExchange(&shared->restorePending,1);
                SetStage(*shared,Stage::RestoreFailed);Notify(Outcome::Identity);return false;
            }
            BOOL value=FALSE;HRESULT result;
            InterlockedIncrement(&shared->restoreAttempts);
#ifdef MAGIC_WINDOW_MOTION_R1_TESTING
            result=Read(shared->failRestore)?E_FAIL:DwmSetWindowAttribute(Window(shared->config.source),DWMWA_TRANSITIONS_FORCEDISABLED,&value,sizeof(value));
#else
            result=DwmSetWindowAttribute(Window(shared->config.source),DWMWA_TRANSITIONS_FORCEDISABLED,&value,sizeof(value));
#endif
            InterlockedExchange(&shared->lastRestore,result);
            if(FAILED(result)){
                InterlockedExchange(&shared->restorePending,1);SetStage(*shared,Stage::RestoreFailed);Notify(Outcome::RestoreFailed);return false;
            }
            restoreNeeded=false;InterlockedExchange(&shared->restorePending,0);InterlockedIncrement(&shared->releases);
        }
        SetStage(*shared,detaching?Stage::Detached:Stage::Released);Notify(reason);return true;
    }
    void Reject(Outcome why)noexcept{InterlockedIncrement(&shared->rejected);SetStage(*shared,Stage::Rejected);Notify(why);}
    bool Check()noexcept{
        if(!timerId)return false;
        if(!Live()||GetTickCount64()>=leaseUntil||Read64(shared->cancelSequence)==static_cast<LONG64>(ticket.sequence))
            Release(!Live()?Outcome::Identity:GetTickCount64()>=leaseUntil?Outcome::Expired:Outcome::Cancelled);
        return owner&&WaitForSingleObject(owner,0)!=WAIT_TIMEOUT&&!restoreNeeded;
    }
    void Destroyed()noexcept{
        InterlockedExchange(&shared->destroyIntent,1);
        Release(Outcome::Destroyed); // Setter failure remains pending until actual destruction is verified.
    }
    void MinMax(WPARAM w,LPARAM l)noexcept{
        if(!shared||Window(shared->config.source)!=reinterpret_cast<HWND>(w))return;
        InterlockedIncrement(&shared->callbacks);
        if(State(*shared)!=Stage::Armed)return;
        auto code=static_cast<UINT>(LOWORD(l));
        Operation requested=(code==SW_MINIMIZE||code==SW_SHOWMINIMIZED||code==SW_FORCEMINIMIZE)?Operation::Minimize:
            (code==SW_RESTORE||code==SW_SHOWNORMAL)?Operation::Restore:Operation::None;
        Ticket next{shared->config.epoch,static_cast<std::uint64_t>(Read64(shared->sequence)),shared->operation};
        if(requested==Operation::None)return;
        if(requested==Operation::Restore){
#ifndef MAGIC_WINDOW_MOTION_R1_TESTING
            ticket=next;Reject(Outcome::Policy);return; // Production supports early minimize only.
#else
            if(!fixture){ticket=next;Reject(Outcome::Policy);return;}
#endif
        }
        if(requested!=next.operation){ticket=next;Reject(Outcome::Cancelled);return;}
        if(!Live()){ticket=next;Reject(Outcome::Identity);return;}
        if(Read64(shared->cancelSequence)==static_cast<LONG64>(next.sequence)||GetTickCount64()>=shared->deadline){ticket=next;Reject(Outcome::Expired);return;}
        if(!(fixture||PolicyAllows())){ticket=next;Reject(Outcome::Policy);return;}
        HWND source=Window(shared->config.source);
        auto style=GetWindowLongPtrW(source,GWL_EXSTYLE);
        if(!IsWindowEnabled(source)||GetWindow(source,GW_OWNER)||(style&(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT))||
            ((requested==Operation::Minimize)&&(!IsWindowVisible(source)||IsIconic(source)||IsZoomed(source)))||
            ((requested==Operation::Restore)&&!IsIconic(source))){ticket=next;Reject(Outcome::Identity);return;}
        RECT actual{};WINDOWPLACEMENT placement{sizeof(placement)};
        if(!GetWindowRect(source,&actual)||!GetWindowPlacement(source,&placement)||!EqualRect(&actual,&shared->outer)||!EqualRect(&placement.rcNormalPosition,&shared->normal)){
            ticket=next;Reject(Outcome::Geometry);return;
        }
        if(InterlockedCompareExchange(&shared->stage,static_cast<LONG>(Stage::Leased),static_cast<LONG>(Stage::Armed))!=static_cast<LONG>(Stage::Armed))return;
        ticket=next;
        if(nextTimerId==std::numeric_limits<UINT_PTR>::max()){Reject(Outcome::TimerFailed);return;}
#ifdef MAGIC_WINDOW_MOTION_R1_TESTING
        auto timer=Read(shared->failTimer)?0:SetTimer(host,++nextTimerId,WatchdogMs,nullptr);
#else
        auto timer=SetTimer(host,++nextTimerId,WatchdogMs,nullptr);
#endif
        if(!timer){Reject(Outcome::TimerFailed);return;}
        timerId=timer;InterlockedExchange64(&shared->timerId,static_cast<LONG64>(timer));InterlockedExchange(&shared->timerActive,1);
        if(timer!=nextTimerId){StopTimer();Reject(Outcome::TimerFailed);return;}
        restoreNeeded=true;InterlockedExchange(&shared->restorePending,1);
        BOOL disable=TRUE;HRESULT result;
#ifdef MAGIC_WINDOW_MOTION_R1_TESTING
        result=Read(shared->failSuppress)?E_FAIL:DwmSetWindowAttribute(source,DWMWA_TRANSITIONS_FORCEDISABLED,&disable,sizeof(disable));
#else
        result=DwmSetWindowAttribute(source,DWMWA_TRANSITIONS_FORCEDISABLED,&disable,sizeof(disable));
#endif
        if(FAILED(result)){Release(Outcome::SuppressFailed);return;}
        InterlockedExchange64(&shared->leaseSequence,static_cast<LONG64>(next.sequence));
        leaseUntil=GetTickCount64()+LeaseMs;shared->leaseDeadline=leaseUntil;
        if(!Live()||Read64(shared->cancelSequence)==static_cast<LONG64>(next.sequence)){Release(Outcome::Cancelled);return;}
        if(!Notify(Outcome::Ready)){Release(Outcome::NotifyFailed);return;}
        InterlockedIncrement(&shared->accepted);
    }
    static LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM w,LPARAM l)noexcept{
        auto self=reinterpret_cast<Remote*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if(message==WM_NCCREATE){self=static_cast<Remote*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
        try{
            if(self&&message==WM_TIMER){
                if(w==self->timerId&&self->Check()){
                    if(self->SourceLive())RemovePropW(Window(self->shared->config.source),SourceProperty);
                    if(!self->StopOwnerWait())return 0;InterlockedExchange(&self->shared->bound,0);InterlockedExchange64(&self->shared->timerHost,0);
                    SetStage(*self->shared,Stage::Detached);remote=nullptr;self->host=nullptr;DestroyWindow(window);delete self;
                }
                return 0;
            }
            if(self&&message==OwnerExitMessage()){
                if(w!=self->shared->config.epoch)return 0;
                self->detaching=true;
                if(self->Release(Outcome::Identity)){
                    if(self->SourceLive())RemovePropW(Window(self->shared->config.source),SourceProperty);
                    if(!self->StopOwnerWait())return 0;InterlockedExchange(&self->shared->bound,0);InterlockedExchange64(&self->shared->timerHost,0);SetStage(*self->shared,Stage::Detached);
                    remote=nullptr;self->host=nullptr;DestroyWindow(window);delete self;
                }
                return 0;
            }
            if(self&&(message==ControlMessage()||message==DetachMessage())){
                if(w!=self->shared->config.epoch)return 0;
                auto sequence=static_cast<std::uint64_t>(l);
                if(sequence!=static_cast<std::uint64_t>(Read64(self->shared->sequence)))return 0;
                self->detaching=message==DetachMessage(); // The queued command cannot be overwritten by a later callback.
                if(self->Release(self->detaching?Outcome::Cancelled:Outcome::Complete)&&self->detaching){
                    if(self->SourceLive())RemovePropW(Window(self->shared->config.source),SourceProperty);
                    if(!self->StopOwnerWait())return 0;InterlockedExchange(&self->shared->bound,0);InterlockedExchange64(&self->shared->timerHost,0);
                    self->Notify(Outcome::Cancelled); // Final detach ack follows resource-state publication.
                    remote=nullptr;self->host=nullptr;DestroyWindow(window);delete self;
                }
                return 0;
            }
        }catch(...){if(self)self->Release(Outcome::Cancelled);}
        return DefWindowProcW(window,message,w,l);
    }
};
void Bind(HWND source,ATOM atom,std::uint64_t epoch){
    if(remote){if(remote->shared->config.epoch==epoch)return;return;} // No parallel binding on one target thread.
    if(GetPropW(source,SourceProperty)!=reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(atom))||
       GetPropW(source,ConsentProperty)!=reinterpret_cast<HANDLE>(ConsentValue))return;
    wchar_t name[256]{};if(!GlobalGetAtomNameW(atom,name,256))return;
    auto state=new(std::nothrow) Remote;if(!state)return;
    state->mapping=OpenFileMappingW(FILE_MAP_READ|FILE_MAP_WRITE,FALSE,name);
    if(state->mapping)state->shared=static_cast<Shared*>(MapViewOfFile(state->mapping,FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(Shared)));
    if(!state->shared){delete state;return;}
    auto const &c=state->shared->config;
    if(c.magic!=Magic||c.abi!=Abi||c.bytes!=sizeof(Shared)||c.epoch!=epoch||c.atom!=atom||Window(c.source)!=source||
        c.source.pid!=GetCurrentProcessId()||c.source.tid!=GetCurrentThreadId()||c.source.birth!=Birth(GetCurrentProcess())){delete state;return;}
    state->owner=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,c.receiver.pid);
    if(!state->owner||Birth(state->owner)!=c.receiver.birth||!state->Live()||
       (c.fixturePolicy&&!FixtureAllowed(state->owner))){delete state;return;}
    state->fixture=c.fixturePolicy;
    // A crashed coordinator must never unload a module while this target has
    // a WndProc/WM_TIMER callback into it. The small module stays inert until
    // the opted-in target exits; detaching releases every active resource.
    HMODULE pinned=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&Remote::WindowProc),&pinned)){delete state;return;}
    WNDCLASSW wc{};wc.lpfnWndProc=Remote::WindowProc;wc.hInstance=module;wc.lpszClassName=L"MagicWindowMotionR1Lease";
    RegisterClassW(&wc);
    state->host=CreateWindowExW(0,wc.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,module,state);
    if(!state->host){delete state;return;}
    state->waitHost=state->host;state->waitEpoch=c.epoch;state->ownerExitMessage=OwnerExitMessage();
    HANDLE registration=nullptr;
    if(!RegisterWaitForSingleObject(&registration,state->owner,Remote::OwnerExited,state,INFINITE,WT_EXECUTEONLYONCE)){delete state;return;}
    state->ownerWait=registration;
    InterlockedExchange(&state->shared->ownerWaitActive,1);
    remote=state;InterlockedExchange64(&state->shared->timerHost,reinterpret_cast<LONG64>(state->host));
    InterlockedExchange(&state->shared->bound,1);state->Notify(Outcome::Bound);
}
}
extern "C" __declspec(dllexport) LRESULT CALLBACK MagicMotionR1Cbt(int code,WPARAM w,LPARAM l)noexcept{
    if(code>=0)try{
        if(remote&&code==HCBT_MINMAX)remote->MinMax(w,l);
        else if(remote&&code==HCBT_DESTROYWND&&reinterpret_cast<HWND>(w)==Window(remote->shared->config.source))remote->Destroyed();
    }catch(...){if(remote)remote->Release(Outcome::Cancelled);}
    return CallNextHookEx(nullptr,code,w,l); // Never block, delay for IPC, or replay native actions.
}
extern "C" __declspec(dllexport) LRESULT CALLBACK MagicMotionR1Messages(int code,WPARAM w,LPARAM l)noexcept{
    if(code==HC_ACTION&&w==PM_REMOVE)try{
        auto message=reinterpret_cast<MSG*>(l);
        if(message&&message->message==BindMessage())Bind(message->hwnd,static_cast<ATOM>(message->wParam),static_cast<std::uint64_t>(message->lParam));
    }catch(...){}
    return CallNextHookEx(nullptr,code,w,l);
}
BOOL APIENTRY DllMain(HMODULE value,DWORD reason,LPVOID){if(reason==DLL_PROCESS_ATTACH){module=value;DisableThreadLibraryCalls(value);}return TRUE;}
