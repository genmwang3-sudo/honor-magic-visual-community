#pragma once
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Normative UI-parent <-> injector contract. Win64 quantities are decimal
// strings on the wire. This is not a general XAML/property execution protocol.
namespace MagicWindowsStartStyle {
inline constexpr wchar_t Protocol[]=L"Magic.WindowsStartStyle/1";
inline constexpr std::uint32_t Abi=1;
inline constexpr std::size_t FrameLimit=16*1024,NonceLength=32,SlotLimit=2,NodeLimit=4096;
inline constexpr wchar_t InjectorName[]=L"MagicStartStyleInjector.exe";
inline constexpr wchar_t TapPrefix[]=L"MagicWindowsStartStyleTap-";
inline constexpr wchar_t TestInjectorName[]=L"MagicStartStyleInjectorTest.exe";
inline constexpr wchar_t TestTapPrefix[]=L"MagicWindowsStartStyleTapTest-";
#ifdef MAGIC_START_STYLE_SOURCE_COMMIT
inline constexpr wchar_t SourceCommit[]=MAGIC_START_STYLE_SOURCE_COMMIT;
static_assert(std::size(SourceCommit)==41);
inline std::wstring TapFileName(){
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
    return std::wstring(TestTapPrefix)+SourceCommit+L".dll";
#else
    return std::wstring(TapPrefix)+SourceCommit+L".dll";
#endif
}
#else
std::wstring TapFileName()=delete;
#endif
inline constexpr wchar_t FixtureParentName[]=L"MagicStartStyleChecks.exe";
inline constexpr wchar_t FixtureHostName[]=L"MagicStartStyleOwnHost.exe";
inline constexpr wchar_t PipePrefix[]=L"Magic.WindowsStartStyle.Parent.";
inline constexpr wchar_t TapPipePrefix[]=L"Magic.WindowsStartStyle.Tap.";

enum class Operation { Query,Apply,Clear,Stop };
enum class Level { Medium,High };
enum class Phase { Idle,NoTarget,Attaching,Attached,Applying,Applied,Restoring,Cleared,Stopping,Stopped,Unsupported,Failed };
constexpr std::wstring_view Name(Operation value){
    switch(value){case Operation::Apply:return L"apply";case Operation::Clear:return L"clear";case Operation::Stop:return L"stop";default:return L"query";}
}
constexpr std::wstring_view Name(Level value){return value==Level::High?L"high":L"medium";}
constexpr std::wstring_view Name(Phase value){
    switch(value){
        case Phase::NoTarget:return L"no-target";case Phase::Attaching:return L"attaching";case Phase::Attached:return L"attached";
        case Phase::Applying:return L"applying";case Phase::Applied:return L"applied";case Phase::Restoring:return L"restoring";
        case Phase::Cleared:return L"cleared";case Phase::Stopping:return L"stopping";case Phase::Stopped:return L"stopped";
        case Phase::Unsupported:return L"unsupported";case Phase::Failed:return L"failed";default:return L"idle";
    }
}
struct ProcessKey {std::uint32_t pid=0;std::uint64_t created=0;bool operator==(ProcessKey const&)const=default;};
struct TargetIdentity {
    ProcessKey process;
    std::uint32_t sessionId=0,integrity=0;
    bool appContainer=false;
    std::wstring imagePath,packageFullName,packageFamily,hostVersion,xamlVersion;
};
struct Request {
    std::wstring nonce,sessionEpoch,id;
    std::uint64_t seq=0,desiredRevision=0;
    Operation op=Operation::Query;
    ProcessKey target;
    Level level=Level::Medium;
    double backgroundOpacity=1;
};
struct RestoreResult {std::uint32_t attempted=0,restored=0,yielded=0,pending=0,failed=0;};
struct SlotState {
    std::wstring slot,property,brushType,valueSource;
    std::optional<double> effectiveOpacity;
    bool owned=false,verified=false;
};
struct State {
    std::uint64_t desiredRevision=0,appliedRevision=0,rootGeneration=0;
    bool applied=false,treeSubscribed=false;
    Phase phase=Phase::Idle;
    std::wstring reason;
    std::int32_t hresult=0;
    TargetIdentity target;
    std::uint32_t workerThreadId=0;std::uint64_t workerCreated=0;
    std::uint32_t matchedCount=0,verifiedCount=0,workerCount=0,messageWindowCount=0,slotReferenceCount=0;
    std::vector<SlotState> effectiveBrushValues;
    RestoreResult restore;
};

// Export this immutable data symbol from BOTH the TAP DLL and injector EXE.
// A package gate can map the PE export RVA without loading code or DllMain.
// Never identify production by scanning for a substring in arbitrary .rdata.
struct BuildProfile {
    char magic[32]{};
    std::uint32_t size=sizeof(BuildProfile),abi=Abi;
    char protocol[32]{},profile[16]{},role[16]{};
    std::uint32_t allowOwnedFixture=0,allowMicrosoftStart=0,sameMediumUserSession=1,reserved=0;
};
static_assert(sizeof(BuildProfile)==120);
template<std::size_t N> constexpr void Copy(char (&out)[N],char const* value){
    std::size_t i=0;while(value[i]&&i+1<N){out[i]=value[i];++i;}out[i]=0;
}
constexpr BuildProfile Profile(char const* role){
    BuildProfile p;
    Copy(p.magic,"MAGIC_START_STYLE_PROFILE_V1");Copy(p.protocol,"Magic.WindowsStartStyle/1");Copy(p.role,role);
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
    Copy(p.profile,"owned-fixture");p.allowOwnedFixture=1;p.allowMicrosoftStart=0;
#else
    Copy(p.profile,"production");p.allowOwnedFixture=0;p.allowMicrosoftStart=1;
#endif
    return p;
}
}
