#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#ifdef GetCurrentTime
#undef GetCurrentTime
#endif
#include <winrt/Windows.Foundation.h>
#include <iostream>
#include <memory>
#include "wire.h"
#include "payload.h"
#include "bootstrap.h"
using namespace MagicWindowsStartStyle;
namespace {
struct Arguments {std::wstring pipe,nonce;ProcessKey parent;};
Arguments ReadArguments(int argc,wchar_t** argv){
    if(argc!=9)throw std::invalid_argument("arguments");Arguments result;
    for(int i=1;i<argc;i+=2){auto name=std::wstring_view(argv[i]),value=std::wstring_view(argv[i+1]);std::uint64_t number=0;
        if(name==L"--pipe")result.pipe=value;else if(name==L"--nonce")result.nonce=value;
        else if(name==L"--parent-pid"&&Decimal(value,number)&&number>0&&number<=UINT32_MAX)result.parent.pid=static_cast<DWORD>(number);
        else if(name==L"--parent-created"&&Decimal(value,number)&&number>0)result.parent.created=number;else throw std::invalid_argument("arguments");
    }
    if(!Nonce(result.nonce)||!result.parent.pid||!result.parent.created||result.pipe!=std::wstring(PipePrefix)+result.nonce)throw std::invalid_argument("arguments");return result;
}
std::wstring Version(std::wstring const& path){DWORD ignored=0;auto bytes=GetFileVersionInfoSizeW(path.c_str(),&ignored);if(!bytes||bytes>1024*1024)return {};std::vector<unsigned char> data(bytes);if(!GetFileVersionInfoW(path.c_str(),0,bytes,data.data()))return {};VS_FIXEDFILEINFO* info=nullptr;UINT length=0;if(!VerQueryValueW(data.data(),L"\\",reinterpret_cast<void**>(&info),&length)||length<sizeof(*info)||info->dwSignature!=0xfeef04bd)return {};return std::to_wstring(HIWORD(info->dwFileVersionMS))+L"."+std::to_wstring(LOWORD(info->dwFileVersionMS))+L"."+std::to_wstring(HIWORD(info->dwFileVersionLS))+L"."+std::to_wstring(LOWORD(info->dwFileVersionLS));}
std::wstring XamlPath(){wchar_t path[32768]{};auto n=GetSystemDirectoryW(path,32768);return n&&n<32768?Canonical((std::filesystem::path(path)/L"Windows.UI.Xaml.dll").wstring()):L"";}
bool FindTarget(Process const& self,std::wstring const& directory,DWORD parentPid,Process& target,std::wstring& reason){
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));if(!snapshot){reason=L"process-discovery-failed";return false;}PROCESSENTRY32W e{sizeof(e)};unsigned count=0;
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
    auto wanted=FixtureHostName;
#else
    auto wanted=L"StartMenuExperienceHost.exe";
#endif
    if(Process32FirstW(snapshot.Get(),&e))do{
        if(_wcsicmp(e.szExeFile,wanted)!=0)continue;Process candidate;std::wstring denied;
        if(ReadProcess(e.th32ProcessID,candidate,denied)&&TrustedTarget(candidate,self,directory,parentPid,denied)){
            if(++count>1){reason=L"multiple-supported-targets";target=Process{};return false;}target=std::move(candidate);
        }else if(reason.empty())reason=denied;
    }while(Process32NextW(snapshot.Get(),&e));
    if(count!=1){if(reason.empty())reason=L"target-not-running";return false;}target.identity.hostVersion=Version(target.identity.imagePath);target.identity.xamlVersion=Version(XamlPath());return true;
}
struct Session {
    Handle pipe;std::unique_ptr<FrameReader> reader;bool connected=false,initialized=false;
    void Reset(){reader.reset();pipe.Reset();connected=false;initialized=false;}
    ~Session(){Reset();}
};
void Attach(Session& session,Process const& self,Process const& parent,Process const& target,std::wstring const& directory,std::wstring const& nonce,std::wstring const& epoch){
    auto tap=Canonical((std::filesystem::path(directory)/TapFileName()).wstring());
    if(tap.empty()||!EqualPath(Directory(tap),directory))throw winrt::hresult_error(E_ACCESSDENIED,L"tap-pinned-path-unavailable");
    Handle pinned;if(!VerifyTapPayload(tap,pinned))throw winrt::hresult_error(E_ACCESSDENIED,L"tap-profile-or-source-mismatch");
    auto pipeName=L"\\\\.\\pipe\\"+std::wstring(TapPipePrefix)+nonce;session.pipe=CreatePrivatePipe(pipeName,self);
    Bootstrap init{nonce,epoch,parent.identity.process,self.identity.process,target.identity.process};
    auto systemXaml=XamlPath();if(systemXaml.empty())throw winrt::hresult_error(E_NOTIMPL,L"system-xaml-unavailable");
    HMODULE xaml=LoadLibraryExW(systemXaml.c_str(),nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);if(!xaml)winrt::throw_last_error();struct Library{HMODULE value;~Library(){FreeLibrary(value);}} library{xaml};
    using Initialize=HRESULT(WINAPI*)(LPCWSTR,DWORD,LPCWSTR,LPCWSTR,CLSID,LPCWSTR);auto initialize=reinterpret_cast<Initialize>(GetProcAddress(xaml,"InitializeXamlDiagnosticsEx"));if(!initialize)throw winrt::hresult_error(E_NOTIMPL,L"public-xaml-entry-unavailable");
    if(!parent.Live()||!target.Live())throw winrt::hresult_access_denied();
    // This first vertical supports only the endpoint actually verified by the
    // owned SDK host. A not-found result remains explicit unsupported; no broad
    // polling/scanning or claim that a guessed range covers all Windows builds.
    auto data=EncodeBootstrap(init);auto hr=initialize(L"VisualDiagConnection1",target.identity.process.pid,systemXaml.c_str(),tap.c_str(),TapClsid,data.c_str());
    if(FAILED(hr))throw winrt::hresult_error(hr,L"known-xaml-endpoint-unavailable");session.initialized=true;
    ConnectServer(session.pipe.Get(),{parent.handle.Get(),target.handle.Get()});ULONG pid=0;
    if(!GetNamedPipeClientProcessId(session.pipe.Get(),&pid)||pid!=target.identity.process.pid||!target.Live())throw winrt::hresult_access_denied();
    session.reader=std::make_unique<FrameReader>(session.pipe.Get());session.reader->Advance();session.connected=true;
}
int Run(Arguments const& args){
    std::wstring reason;Process self,parent;if(!ReadProcess(GetCurrentProcessId(),self,reason)||!ReadProcess(args.parent.pid,parent,reason)||parent.identity.process.created!=args.parent.created)return 5;
    auto directory=Directory(self.identity.imagePath);
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
    auto expected=TestInjectorName;constexpr wchar_t profile[]=L"owned-fixture";
#else
    auto expected=InjectorName;constexpr wchar_t profile[]=L"production";
#endif
    if(FileName(self.identity.imagePath)!=expected||!TrustedParent(parent,self,directory,reason))return 5;
    auto fullPipe=L"\\\\.\\pipe\\"+args.pipe;
    Handle channel(CreateFileW(fullPipe.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr));if(!channel)return 6;
    ULONG server=0;if(!GetNamedPipeServerProcessId(channel.Get(),&server)||server!=args.parent.pid||!parent.Live())return 5;
    auto epoch=RandomNonce();if(!Nonce(epoch))return 7;
    JsonObject hello;Set(hello,L"protocol",Protocol);Set(hello,L"kind",L"hello");Set(hello,L"nonce",args.nonce);Set(hello,L"sessionEpoch",epoch);Set(hello,L"pid",static_cast<double>(GetCurrentProcessId()));Set64(hello,L"created",self.identity.process.created);Set(hello,L"profile",profile);Set(hello,L"phase",L"idle");Set(hello,L"sourceCommit",SourceCommit);Set(hello,L"tapFileName",TapFileName());
    SendFrame(channel.Get(),Serialize(hello),{parent.handle.Get()});
    FrameReader requests(channel.Get());requests.Advance();Session tap;Process target;ProcessKey queried{};State state;std::uint64_t seq=0;Request pending;bool hasPending=false,stopping=false,everAttached=false,restoreUnconfirmed=false;Request stopRequest,lastRequest;JsonObject lastTap{nullptr};
    auto reply=[&](Request const& request){SendFrame(channel.Get(),Serialize(EncodeState(state,L"reply",request)),{parent.handle.Get()});};
    while(parent.Live()){
        if(requests.Ready()&&!hasPending){
            auto object=Parse(requests.Take());requests.Advance();auto request=DecodeRequest(object,args.nonce,epoch,seq);seq=request.seq;lastRequest=request;
            try{
                if(request.op==Operation::Query&&!tap.connected){
                    target=Process{};reason.clear();if(FindTarget(self,directory,args.parent.pid,target,reason)){queried=target.identity.process;state.target=target.identity;state.phase=Phase::Idle;state.reason=L"supported-target-discovered";state.hresult=S_OK;}else{queried={};state.target={};state.phase=Phase::NoTarget;state.reason=reason;state.hresult=E_NOTIMPL;}reply(request);continue;
                }
                if(request.op==Operation::Apply){
                    if(!queried.pid||request.target!=queried||!target.Live())throw winrt::hresult_error(E_ACCESSDENIED,L"target-not-queried-or-stale");
                    Process verified;if(!ReadProcess(queried.pid,verified,reason)||verified.identity.process!=queried||!TrustedTarget(verified,self,directory,args.parent.pid,reason))throw winrt::hresult_error(E_ACCESSDENIED,L"target-revalidation-failed");
                    if(stopping)throw winrt::hresult_error(E_ABORT,L"session-stopping");
                    if(!tap.connected){Attach(tap,self,parent,target,directory,args.nonce,epoch);everAttached=everAttached||tap.initialized;}
                }
                if(!tap.connected){state.applied=false;state.desiredRevision=request.desiredRevision;if(restoreUnconfirmed){state.phase=Phase::Restoring;state.restore.pending=std::max(1u,state.restore.pending);state.reason=L"restore-unconfirmed";}else{state.phase=request.op==Operation::Stop?Phase::Stopped:Phase::Cleared;state.restore={};state.reason=L"no-owned-tap-session";}reply(request);if(request.op==Operation::Stop&&!restoreUnconfirmed)return 0;continue;}
                pending=request;hasPending=true;if(request.op==Operation::Stop){stopping=true;stopRequest=request;}SendFrame(tap.pipe.Get(),Serialize(object),{parent.handle.Get(),target.handle.Get()});
            }catch(winrt::hresult_error const& error){everAttached=everAttached||tap.initialized;restoreUnconfirmed=restoreUnconfirmed||everAttached;tap.Reset();if(restoreUnconfirmed)state.restore.pending=std::max(1u,state.restore.pending);state.applied=false;state.phase=Phase::Unsupported;state.reason=error.message().empty()?L"native-start-style-failed":std::wstring(error.message());state.hresult=error.code();state.desiredRevision=request.desiredRevision;reply(request);}
            continue;
        }
        if(tap.connected&&tap.reader->Ready()){
            auto object=Parse(tap.reader->Take());
            if(String(object,L"protocol")!=Protocol||String(object,L"nonce")!=args.nonce||String(object,L"sessionEpoch")!=epoch||String(object,L"sourceCommit")!=SourceCommit)throw winrt::hresult_access_denied();
            auto identity=object.GetNamedObject(L"targetIdentity");if(UInt32(identity,L"pid")!=target.identity.process.pid||UInt64(identity,L"created")!=target.identity.process.created)throw winrt::hresult_access_denied();
            auto kind=String(object,L"kind");if(kind==L"reply"){if(!hasPending||UInt64(object,L"seq")!=pending.seq||String(object,L"id")!=pending.id)throw winrt::hresult_access_denied();hasPending=false;}
            else if(kind!=L"state")throw winrt::hresult_access_denied();
            bool terminal=false;
            if(stopping&&kind==L"state"&&String(object,L"phase")==L"stopped"&&UInt64(object,L"seq")==stopRequest.seq&&String(object,L"id")==stopRequest.id&&object.GetNamedNumber(L"hresult")==0&&!object.GetNamedBoolean(L"applied")){
                auto restore=object.GetNamedObject(L"restoreOutcome"),resources=object.GetNamedObject(L"resourceState");terminal=restore.GetNamedNumber(L"pending")==0&&restore.GetNamedNumber(L"failed")==0&&!resources.GetNamedBoolean(L"treeSubscribed")&&resources.GetNamedNumber(L"messageWindowCount")==0&&resources.GetNamedNumber(L"slotReferenceCount")==0;
            }
            lastTap=object;SendFrame(channel.Get(),Serialize(object),{parent.handle.Get()});
            if(terminal){restoreUnconfirmed=false;tap.Reset();return 0;}
            tap.reader->Advance();continue;
        }
        std::array<HANDLE,4> events{};DWORD count=0;auto parentIndex=count;events[count++]=parent.handle.Get();unsigned requestIndex=UINT_MAX,tapIndex=UINT_MAX,targetIndex=UINT_MAX;
        if(!hasPending&&!requests.Ready()){requestIndex=count;events[count++]=requests.Event();}
        if(tap.connected){tapIndex=count;events[count++]=tap.reader->Event();targetIndex=count;events[count++]=target.handle.Get();}
        auto ready=WaitForMultipleObjects(count,events.data(),FALSE,INFINITE);if(ready==WAIT_OBJECT_0+parentIndex)break;
        if(ready==WAIT_OBJECT_0+requestIndex){requests.Advance();continue;}
        if(tap.connected&&ready==WAIT_OBJECT_0+tapIndex){
            try{tap.reader->Advance();}catch(winrt::hresult_error const& error){
                                bool restored=false;
                if(stopping&&lastTap&&String(lastTap,L"kind")==L"state"&&String(lastTap,L"phase")==L"stopped"&&UInt64(lastTap,L"seq")==stopRequest.seq&&String(lastTap,L"id")==stopRequest.id){
                    auto restoredState=lastTap.GetNamedObject(L"restoreOutcome"),resources=lastTap.GetNamedObject(L"resourceState");
                    restored=restoredState.GetNamedNumber(L"pending")==0&&restoredState.GetNamedNumber(L"failed")==0&&!resources.GetNamedBoolean(L"treeSubscribed")&&resources.GetNamedNumber(L"messageWindowCount")==0&&resources.GetNamedNumber(L"slotReferenceCount")==0;
                }
                tap.Reset();if(restored)return 0;restoreUnconfirmed=everAttached;state.restore.pending=std::max(1u,state.restore.pending);state.applied=false;state.phase=Phase::Failed;state.reason=L"tap-channel-ended-before-stop";state.hresult=error.code();if(hasPending){reply(pending);hasPending=false;}else SendFrame(channel.Get(),Serialize(EncodeState(state,L"state",lastRequest)),{parent.handle.Get()});
            }continue;
        }
        if(tap.connected&&ready==WAIT_OBJECT_0+targetIndex){tap.Reset();restoreUnconfirmed=false;everAttached=false;state.restore={};state.applied=false;state.phase=Phase::NoTarget;state.reason=L"target-exited";state.target={};if(hasPending){reply(pending);hasPending=false;}queried={};continue;}
        if(ready==WAIT_FAILED)winrt::throw_last_error();
    }
    return 0; // Closing authenticated TAP pipe independently triggers UI cleanup.
}
}
extern "C" __declspec(dllexport) const BuildProfile MagicWindowsStartStyleBuildProfile=Profile("injector");
extern "C" __declspec(dllexport) const wchar_t MagicWindowsStartStyleSourceCommit[]=MAGIC_START_STYLE_SOURCE_COMMIT;
int wmain(int argc,wchar_t** argv){
    try{winrt::init_apartment(winrt::apartment_type::multi_threaded);struct Apartment{~Apartment(){winrt::clear_factory_cache();winrt::uninit_apartment();}} apartment;return Run(ReadArguments(argc,argv));}
    catch(winrt::hresult_error const& error){std::wcerr<<L"Magic.WindowsStartStyle/1 helper failure 0x"<<std::hex<<static_cast<std::uint32_t>(error.code().value)<<L"\n";return 8;}
    catch(...){return 9;}
}