#pragma once
#include "../window-motion-r1/protocol.h"
#include <memory>
#include <filesystem>
#include <atomic>
#include <vector>
#pragma comment(lib,"advapi32.lib")

namespace NativeWindowMotionR1 {
using namespace MagicMotionR1;
inline constexpr wchar_t ConsentProperty[]=L"Magic.WindowMotion.R1.AllowSystemManaged";
inline constexpr UINT_PTR ConsentValue=0x31524d57;
inline std::wstring ProcessPath(HANDLE process){wchar_t value[32768]{};DWORD size=32768;return QueryFullProcessImageNameW(process,0,value,&size)?std::wstring(value,size):L"";}
inline DWORD Integrity(HANDLE process){
    HANDLE token=nullptr;if(!OpenProcessToken(process,TOKEN_QUERY,&token))return 0;
    DWORD size=0;GetTokenInformation(token,TokenIntegrityLevel,nullptr,0,&size);std::vector<BYTE> bytes(size);
    bool ok=size&&GetTokenInformation(token,TokenIntegrityLevel,bytes.data(),size,&size);CloseHandle(token);
    if(!ok)return 0;auto label=reinterpret_cast<TOKEN_MANDATORY_LABEL*>(bytes.data());
    auto count=*GetSidSubAuthorityCount(label->Label.Sid);return count?*GetSidSubAuthority(label->Label.Sid,count-1):0;
}
inline bool SameUser(HANDLE other){
    HANDLE a=nullptr,b=nullptr;
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&a)||!OpenProcessToken(other,TOKEN_QUERY,&b)){if(a)CloseHandle(a);return false;}
    DWORD sa=0,sb=0;GetTokenInformation(a,TokenUser,nullptr,0,&sa);GetTokenInformation(b,TokenUser,nullptr,0,&sb);
    std::vector<BYTE> aa(sa),bb(sb);bool ok=sa&&sb&&GetTokenInformation(a,TokenUser,aa.data(),sa,&sa)&&GetTokenInformation(b,TokenUser,bb.data(),sb,&sb)&&
        EqualSid(reinterpret_cast<TOKEN_USER*>(aa.data())->User.Sid,reinterpret_cast<TOKEN_USER*>(bb.data())->User.Sid);
    CloseHandle(a);CloseHandle(b);return ok;
}
struct Binding {
    HANDLE process=nullptr,mapping=nullptr,exclusive=nullptr;Shared *data=nullptr;
    HMODULE dll=nullptr;HHOOK cbt=nullptr,messages=nullptr;ATOM atom=0;
    Ticket taken{};bool semaphoreHeld=false;
    ~Binding(){
        Detach();
        if(cbt)UnhookWindowsHookEx(cbt);if(messages)UnhookWindowsHookEx(messages);
        if(data){
            if(!Read(data->bound)&&GetPropW(MagicMotionR1::Window(data->config.source),SourceProperty)==reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(atom)))RemovePropW(MagicMotionR1::Window(data->config.source),SourceProperty);
            UnmapViewOfFile(data);
        }
        if(atom)GlobalDeleteAtom(atom);if(mapping)CloseHandle(mapping);if(process)CloseHandle(process);
        if(semaphoreHeld)ReleaseSemaphore(exclusive,1,nullptr);if(exclusive)CloseHandle(exclusive);if(dll)FreeLibrary(dll);
    }
    bool Live()const noexcept{
        return data&&process&&WaitForSingleObject(process,0)==WAIT_TIMEOUT&&Birth(process)==data->config.source.birth&&
            WindowMatches(data->config.source)&&WindowMatches(data->config.receiver)&&
            GetPropW(MagicMotionR1::Window(data->config.receiver),ReceiverProperty)==reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(data->config.epoch))&&GetPropW(MagicMotionR1::Window(data->config.source),SourceProperty)==reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(atom));
    }
    bool Post(Command command,Ticket ticket)noexcept{
        if(!data||ticket.epoch!=data->config.epoch||ticket.sequence!=static_cast<std::uint64_t>(Read64(data->sequence))||ticket.operation!=data->operation)return false;
        InterlockedExchange(&data->command,static_cast<LONG>(command));
        if(command==Command::Release)InterlockedExchange64(&data->cancelSequence,static_cast<LONG64>(ticket.sequence));
        auto host=reinterpret_cast<HWND>(static_cast<UINT_PTR>(Read64(data->timerHost)));
        return host&&PostMessageW(host,RegisterWindowMessageW(command==Command::Detach?DetachMessageName:ControlMessageName),static_cast<WPARAM>(ticket.epoch),static_cast<LPARAM>(ticket.sequence));
    }
    Ticket Current()const noexcept{return data?Ticket{data->config.epoch,static_cast<std::uint64_t>(Read64(data->sequence)),data->operation}:Ticket{};}
    void ReleaseExclusive()noexcept{if(semaphoreHeld){semaphoreHeld=false;ReleaseSemaphore(exclusive,1,nullptr);}}
    void StopHooks()noexcept{if(cbt){UnhookWindowsHookEx(cbt);cbt=nullptr;}if(messages){UnhookWindowsHookEx(messages);messages=nullptr;}}
    bool Detach()noexcept{
        if(!data)return true;
        InterlockedExchange64(&data->cancelSequence,Read64(data->sequence));
        return Post(Command::Detach,Current());
    }
    bool Complete(Ticket ticket)noexcept{
        // Returns only whether a release request was queued, NOT setter success.
        // Inspect restorePending/lastRestore/Stage for the target acknowledgement.
        // Never accept a naked sequence: callbacks may outlive Unbind/Rebind.
        return ticket&&ticket==taken&&Post(Command::Release,ticket);
    }
};
struct Bridge {
    std::atomic<DWORD> requestedPid=0;std::atomic<bool> enabled=false;bool fixturePolicy=false;HWND receiver=nullptr;
    std::shared_ptr<Binding> binding;
    std::wstring result=L"disabled";
    inline static std::atomic<std::uint64_t> nextEpoch=0;
    static std::uint64_t AllocateEpoch()noexcept{
        auto previous=nextEpoch.load();
        while(previous!=std::numeric_limits<std::uint64_t>::max())if(nextEpoch.compare_exchange_weak(previous,previous+1))return previous+1;
        return 0; // Permanently exhausted; never wrap and reuse an old epoch.
    }
    static UINT NoticeMessage(){static const UINT value=RegisterWindowMessageW(NoticeMessageName);return value;}
    void ConfigureEnvironment(HWND value){
        receiver=value;wchar_t active[8]{},pid[24]{};
        if(GetEnvironmentVariableW(L"MAGIC_WINDOW_MOTION_R1",active,8)!=1||wcscmp(active,L"1"))return;
        if(!GetEnvironmentVariableW(L"MAGIC_WINDOW_MOTION_R1_TARGET_PID",pid,24))return;
        wchar_t *end=nullptr;auto parsed=wcstoul(pid,&end,10);
        if(!parsed||!end||*end)return;
        enabled=true;requestedPid=parsed;result=L"awaiting-consenting-owned-target";
    }
    // Fixture-only provider selection is accepted solely by the TESTING DLL,
    // on a non-input desktop, with the same self-owned EXE for both processes.
    void ConfigureOwnedFixture(HWND value,DWORD pid,bool allowFixturePolicy){receiver=value;requestedPid=pid;enabled=pid!=0;fixturePolicy=allowFixturePolicy;result=L"owned-fixture";}
    bool Matches(HWND source)const noexcept{DWORD pid=0;return enabled&&requestedPid&&GetWindowThreadProcessId(source,&pid)&&pid==requestedPid;}
    bool Ready()const noexcept{return binding&&binding->data&&Read(binding->data->bound)&&binding->Live();}
    bool Bind(HWND source){
        if(!Matches(source)||!receiver)return false;
        if(!IsWindowEnabled(source)||IsZoomed(source)||!NativeWindowMotion::TopLevelCandidate(source,IsIconic(source)!=FALSE,false)){result=L"window-unsupported";return false;}
        if(binding){if(MagicMotionR1::Window(binding->data->config.source)==source&&binding->Live())return Ready();result=L"binding-busy";return false;}
        auto candidate=std::make_shared<Binding>();
        auto sourceId=Identify(source),receiverId=Identify(receiver);
        candidate->process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,sourceId.pid);
        if(!candidate->process||!sourceId.birth||sourceId.pid==GetCurrentProcessId()||!sourceId.tid||!receiverId.birth){result=L"identity";return false;}
        DWORD ownSession=0,targetSession=0;
        if(!ProcessIdToSessionId(GetCurrentProcessId(),&ownSession)||!ProcessIdToSessionId(sourceId.pid,&targetSession)||ownSession!=targetSession||!SameUser(candidate->process)){result=L"user-session";return false;}
        auto targetIntegrity=Integrity(candidate->process),ownIntegrity=Integrity(GetCurrentProcess());
        if(targetIntegrity!=SECURITY_MANDATORY_MEDIUM_RID||ownIntegrity!=SECURITY_MANDATORY_MEDIUM_RID){result=L"integrity-unsupported-no-elevation";return false;}
        USHORT machine=0,native=0;
        if(!IsWow64Process2(candidate->process,&machine,&native)||machine!=IMAGE_FILE_MACHINE_UNKNOWN||native!=IMAGE_FILE_MACHINE_AMD64){result=L"bitness";return false;}
        // First-stage set-only DWM gate: only the same self-owned executable or
        // the separately built sibling fixture may consent. Ordinary third-party
        // applications are refused even if an environment PID is supplied.
        auto targetPath=std::filesystem::path(ProcessPath(candidate->process));
        auto ownPath=std::filesystem::path(ProcessPath(GetCurrentProcess()));
        bool ownTarget=_wcsicmp(targetPath.c_str(),ownPath.c_str())==0||
            (_wcsicmp(targetPath.parent_path().c_str(),ownPath.parent_path().c_str())==0&&_wcsicmp(targetPath.filename().c_str(),L"MagicMotionR1Target.exe")==0);
        if(!ownTarget||GetPropW(source,ConsentProperty)!=reinterpret_cast<HANDLE>(ConsentValue)){result=L"system-managed-consent-required";return false;}
        if(GetPropW(source,SourceProperty)){result=L"source-already-bound";return false;}
        if(!(fixturePolicy||PolicyAllows())){result=L"system-policy";return false;}
        std::wstring lock=L"Local\\MagicWindowMotionR1."+std::to_wstring(sourceId.pid)+L"."+std::to_wstring(sourceId.birth)+L"."+std::to_wstring(sourceId.tid);
        candidate->exclusive=CreateSemaphoreW(nullptr,1,1,lock.c_str());
        if(!candidate->exclusive||WaitForSingleObject(candidate->exclusive,0)!=WAIT_OBJECT_0){result=L"thread-already-bound";return false;}
        candidate->semaphoreHeld=true;
        auto epoch=AllocateEpoch();if(!epoch){enabled=false;result=L"epoch-exhausted";return false;}
        GUID guid{};if(FAILED(CoCreateGuid(&guid))){result=L"nonce";return false;}
        wchar_t nonce[64]{};StringFromGUID2(guid,nonce,64);
        std::wstring name=L"Local\\MagicWindowMotionR1."+std::wstring(nonce);
        candidate->mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),name.c_str());
        if(!candidate->mapping||GetLastError()==ERROR_ALREADY_EXISTS){result=L"mapping";return false;}
        candidate->data=static_cast<Shared*>(MapViewOfFile(candidate->mapping,FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(Shared)));
        if(!candidate->data){result=L"mapping-view";return false;}
        new(candidate->data) Shared{};candidate->atom=GlobalAddAtomW(name.c_str());
        candidate->data->config={Magic,Abi,sizeof(Shared),0,sourceId,receiverId,epoch,candidate->atom,fixturePolicy,{}};
        auto library=ownPath.parent_path()/L"MagicWindowMotionR1.dll";
        candidate->dll=LoadLibraryExW(library.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!candidate->dll){result=L"hook-dll-missing";return false;}
        auto cbt=reinterpret_cast<HOOKPROC>(GetProcAddress(candidate->dll,"MagicMotionR1Cbt"));
        auto messages=reinterpret_cast<HOOKPROC>(GetProcAddress(candidate->dll,"MagicMotionR1Messages"));
        if(!cbt||!messages||!candidate->atom){result=L"hook-abi";return false;}
        if(!SetPropW(receiver,ReceiverProperty,reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(epoch)))||
            !SetPropW(source,SourceProperty,reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(candidate->atom)))){result=L"nonce-property";return false;}
        candidate->cbt=SetWindowsHookExW(WH_CBT,cbt,candidate->dll,sourceId.tid);
        candidate->messages=SetWindowsHookExW(WH_GETMESSAGE,messages,candidate->dll,sourceId.tid);
        if(!candidate->cbt||!candidate->messages||!PostMessageW(source,RegisterWindowMessageW(BindMessageName),candidate->atom,static_cast<LPARAM>(epoch))){result=L"hook-install";return false;}
        binding=std::move(candidate);result=L"binding";return false; // Asynchronous target acknowledgement.
    }
    Ticket Arm(Operation operation,RECT const &normal,RECT const *expectedOuter=nullptr){
#ifndef MAGIC_WINDOW_MOTION_R1_TESTING
        if(operation!=Operation::Minimize){result=L"unsupported-operation";return {};}
#else
        if(operation!=Operation::Minimize&&!(operation==Operation::Restore&&fixturePolicy)){result=L"unsupported-operation";return {};}
#endif
        if(!enabled||!Ready()){result=L"not-bound";return {};}
        auto &s=*binding->data;
        if(Read(s.restorePending)||State(s)==Stage::Leased||State(s)==Stage::RestoreFailed){result=L"release-pending";return {};}
        auto state=State(s);
        if(state==Stage::Armed){result=L"already-armed";return {};}
        if(InterlockedCompareExchange(&s.stage,static_cast<LONG>(Stage::Idle),static_cast<LONG>(state))!=static_cast<LONG>(state))return {};
        RECT outer{};WINDOWPLACEMENT placement{sizeof(placement)};
        if(!GetWindowRect(MagicMotionR1::Window(s.config.source),&outer)||!GetWindowPlacement(MagicMotionR1::Window(s.config.source),&placement)||!EqualRect(&normal,&placement.rcNormalPosition)||
           (expectedOuter&&!EqualRect(expectedOuter,&outer))){result=L"prepare-geometry";return {};}
        auto sequence=static_cast<std::uint64_t>(Read64(s.sequence));if(sequence==std::numeric_limits<std::uint64_t>::max()){result=L"sequence-exhausted";return {};}
        s.operation=operation;s.normal=normal;s.outer=outer;s.deadline=GetTickCount64()+GrantMs;
        InterlockedExchange64(&s.sequence,static_cast<LONG64>(sequence+1));InterlockedExchange64(&s.cancelSequence,0);
        InterlockedExchange(&s.command,0);InterlockedExchange(&s.outcome,static_cast<LONG>(Outcome::None));
        binding->taken={};SetStage(s,Stage::Armed);result=L"armed";return binding->Current();
    }
    Ticket TakeReady(WPARAM epoch,LPARAM sequence){
        if(!binding||!binding->data)return {};
        auto &s=*binding->data;auto current=binding->Current();
        if(epoch!=current.epoch||static_cast<std::uint64_t>(sequence)!=current.sequence||binding->taken||State(s)!=Stage::Leased||
           Read(s.outcome)!=static_cast<LONG>(Outcome::Ready)||!Read(s.restorePending)||!binding->Live())return {};
        binding->taken=current;result=L"ready";return current;
    }
    void Cancel()noexcept{if(binding){auto ticket=binding->Current();if(ticket)binding->Post(Command::Release,ticket);}}
    void Disable()noexcept{enabled=false;if(binding){binding->Detach();binding->StopHooks();}result=L"disabled-awaiting-release";}
    void DropDetached()noexcept{
        if(binding&&WaitForSingleObject(binding->process,0)==WAIT_OBJECT_0){
            // The verified old process is gone. Its HWND attributes, waits and
            // windows no longer exist; this is NOT a successful FALSE setter.
            auto &s=*binding->data;InterlockedExchange(&s.restorePending,0);InterlockedExchange(&s.bound,0);InterlockedExchange(&s.timerActive,0);InterlockedExchange(&s.ownerWaitActive,0);InterlockedExchange64(&s.timerHost,0);
            InterlockedExchange(&s.outcome,static_cast<LONG>(Outcome::Destroyed));SetStage(s,Stage::Detached);
        }
        if(binding&&State(*binding->data)==Stage::Detached&&!Read(binding->data->bound)){binding->ReleaseExclusive();if(GetPropW(receiver,ReceiverProperty)==reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(binding->data->config.epoch)))RemovePropW(receiver,ReceiverProperty);binding.reset();result=L"disabled";}}
    ~Bridge(){Disable();if(receiver&&binding&&GetPropW(receiver,ReceiverProperty)==reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(binding->data->config.epoch)))RemovePropW(receiver,ReceiverProperty);}
};
}
