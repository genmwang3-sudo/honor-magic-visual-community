#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <limits>

// Private x64 experimental ABI, never a command channel for foreign actions.
// The target always executes its original minimize/restore exactly once.
namespace MagicMotionR1 {
inline constexpr std::uint32_t Abi=0x00010001, Magic=0x31524d57;
inline constexpr wchar_t SourceProperty[]=L"Magic.WindowMotion.R1.Source";
inline constexpr wchar_t ReceiverProperty[]=L"Magic.WindowMotion.R1.Receiver";
inline constexpr wchar_t BindMessageName[]=L"Magic.WindowMotion.R1.Bind.1";
inline constexpr wchar_t ControlMessageName[]=L"Magic.WindowMotion.R1.Control.1";
inline constexpr wchar_t DetachMessageName[]=L"Magic.WindowMotion.R1.Detach.1";
inline constexpr wchar_t OwnerExitMessageName[]=L"Magic.WindowMotion.R1.OwnerExit.1";
inline constexpr wchar_t NoticeMessageName[]=L"Magic.WindowMotion.R1.Notice.1";
inline constexpr wchar_t SupportedOperations[]=L"minimize",EarlyRestoreScope[]=L"fixture-only";
inline constexpr DWORD LeaseMs=400, GrantMs=1200, WatchdogMs=25;
enum class Operation:LONG {None=0,Minimize=1,Restore=2};
enum class Stage:LONG {Idle=0,Armed=1,Leased=2,Released=3,Rejected=4,RestoreFailed=5,Detached=6};
enum class Outcome:LONG {None=0,Bound=1,Ready=2,Complete=3,Cancelled=4,Expired=5,Policy=6,
    Identity=7,Geometry=8,TimerFailed=9,SuppressFailed=10,NotifyFailed=11,RestoreFailed=12,Destroyed=13,WaitStopFailed=14};
enum class Command:LONG {Release=1,Detach=2};
struct Ticket {
    std::uint64_t epoch=0,sequence=0;
    Operation operation=Operation::None;
    explicit operator bool()const noexcept{return epoch&&sequence&&operation!=Operation::None;}
    bool operator==(Ticket const &)const=default;
};
struct Identity {std::uint64_t hwnd=0,birth=0;DWORD pid=0,tid=0;};
struct Config {
    std::uint32_t magic=Magic,abi=Abi,bytes=0,reserved=0;
    Identity source,receiver;
    std::uint64_t epoch=0;
    ATOM atom=0;
    bool fixturePolicy=false; // Rejected by every non-test DLL.
    BYTE padding[5]{};
};
// Only the coordinator writes a grant while the interlocked stage is Idle.
// Leased/RestoreFailed may only be cleared by the target thread; they must not
// be overwritten by a new preparation or a reverse request.
struct alignas(8) Shared {
    Config config;
    volatile LONG stage=static_cast<LONG>(Stage::Idle);
    volatile LONG command=0;
    alignas(8) volatile LONG64 sequence=0,cancelSequence=0;
    Operation operation=Operation::None;
    DWORD padding=0;
    ULONGLONG deadline=0,leaseDeadline=0;
    RECT outer{},normal{};
    volatile LONG outcome=static_cast<LONG>(Outcome::None),lastRestore=S_OK,lastCleanup=S_OK;
    volatile LONG restorePending=0,bound=0,destroyIntent=0,ownerWaitActive=0,ownerExitNotifyFailed=0;
    alignas(8) volatile LONG64 timerHost=0,leaseSequence=0,timerId=0;
    volatile LONG timerActive=0;
    volatile LONG callbacks=0,accepted=0,rejected=0,releases=0,restoreAttempts=0;
#ifdef MAGIC_WINDOW_MOTION_R1_TESTING
    volatile LONG failTimer=0,failSuppress=0,failRestore=0,failNotice=0,failWaitStop=0;
#else
    LONG fixtureReserved[5]{};
#endif
};
static_assert(sizeof(void*)==8,"r1 currently supports x64 targets only");
static_assert(sizeof(Shared)<4096);
inline LONG Read(volatile LONG const &value)noexcept{return InterlockedCompareExchange(const_cast<volatile LONG*>(&value),0,0);}
inline LONG64 Read64(volatile LONG64 const &value)noexcept{return InterlockedCompareExchange64(const_cast<volatile LONG64*>(&value),0,0);}
inline Stage State(Shared const &value)noexcept{return static_cast<Stage>(Read(value.stage));}
inline void SetStage(Shared &value,Stage stage)noexcept{InterlockedExchange(&value.stage,static_cast<LONG>(stage));}
inline HWND Window(Identity const &value)noexcept{return reinterpret_cast<HWND>(static_cast<UINT_PTR>(value.hwnd));}
inline std::uint64_t Birth(HANDLE process)noexcept{
    FILETIME created{},exited{},kernel{},user{};
    if(!GetProcessTimes(process,&created,&exited,&kernel,&user))return 0;
    return (static_cast<std::uint64_t>(created.dwHighDateTime)<<32)|created.dwLowDateTime;
}
inline Identity Identify(HWND window)noexcept{
    Identity result;result.hwnd=reinterpret_cast<UINT_PTR>(window);
    result.tid=GetWindowThreadProcessId(window,&result.pid);
    if(auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,result.pid)){
        result.birth=Birth(process);CloseHandle(process);
    }
    return result;
}
inline bool WindowMatches(Identity const &value)noexcept{
    DWORD pid=0;return value.hwnd&&IsWindow(Window(value))&&
        GetWindowThreadProcessId(Window(value),&pid)==value.tid&&pid==value.pid;
}
inline bool PolicyAllows()noexcept{
    BOOL client=FALSE;ANIMATIONINFO animation{sizeof(animation)};HIGHCONTRASTW contrast{sizeof(contrast)};
    return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&client,0)&&client&&
        SystemParametersInfoW(SPI_GETANIMATION,sizeof(animation),&animation,0)&&animation.iMinAnimate&&
        SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0)&&
        !(contrast.dwFlags&HCF_HIGHCONTRASTON)&&!GetSystemMetrics(SM_REMOTESESSION);
}
using HookProc=LRESULT(CALLBACK*)(int,WPARAM,LPARAM);
}
