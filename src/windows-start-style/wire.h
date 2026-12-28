#pragma once
#include "identity.h"
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>
namespace MagicWindowsStartStyle {
using winrt::Windows::Data::Json::JsonObject;
using winrt::Windows::Data::Json::JsonArray;
using winrt::Windows::Data::Json::JsonValue;
using winrt::Windows::Data::Json::JsonValueType;
inline constexpr GUID TapClsid{0x18fa81f8,0x67d8,0x4057,{0xb6,0x18,0x0a,0x71,0x68,0x90,0x62,0xee}};
inline std::wstring String(JsonObject const& object,wchar_t const* name){return std::wstring(object.GetNamedString(name));}
inline std::uint64_t UInt64(JsonObject const& object,wchar_t const* name){auto text=String(object,name);std::uint64_t number=0;if(!Decimal(text,number))throw std::invalid_argument("invalid-decimal");return number;}
inline std::uint32_t UInt32(JsonObject const& object,wchar_t const* name){auto value=object.GetNamedNumber(name);if(!std::isfinite(value)||value<0||value>UINT32_MAX||std::floor(value)!=value)throw std::invalid_argument("invalid-pid");return static_cast<std::uint32_t>(value);}
inline void Set(JsonObject const& object,wchar_t const* name,std::wstring_view value){object.SetNamedValue(name,JsonValue::CreateStringValue(value));}
inline void Set(JsonObject const& object,wchar_t const* name,wchar_t const* value){Set(object,name,std::wstring_view(value));}
inline void Set(JsonObject const& object,wchar_t const* name,bool value){object.SetNamedValue(name,JsonValue::CreateBooleanValue(value));}
inline void Set(JsonObject const& object,wchar_t const* name,double value){object.SetNamedValue(name,JsonValue::CreateNumberValue(value));}
inline void Set64(JsonObject const& object,wchar_t const* name,std::uint64_t value){Set(object,name,std::to_wstring(value));}
inline JsonObject Parse(std::string const& bytes){
    if(bytes.empty()||bytes.size()>FrameLimit||!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),static_cast<int>(bytes.size()),nullptr,0))throw std::invalid_argument("invalid-utf8-frame");
    return JsonObject::Parse(winrt::to_hstring(bytes));
}
inline std::string Serialize(JsonObject const& value){auto bytes=winrt::to_string(value.Stringify());if(bytes.empty()||bytes.size()>FrameLimit)throw std::invalid_argument("frame-too-large");return bytes;}
inline Request DecodeRequest(JsonObject const& object,std::wstring const& nonce,std::wstring const& epoch,std::uint64_t previous){
    if(String(object,L"protocol")!=Protocol||String(object,L"nonce")!=nonce||String(object,L"sessionEpoch")!=epoch)throw std::invalid_argument("request-authentication");
    Request r;r.nonce=nonce;r.sessionEpoch=epoch;r.id=String(object,L"id");r.seq=UInt64(object,L"seq");if(!Nonce(r.id)||r.seq<=previous)throw std::invalid_argument("request-sequence");
    auto op=String(object,L"op");if(op==L"query")r.op=Operation::Query;else if(op==L"apply")r.op=Operation::Apply;else if(op==L"clear")r.op=Operation::Clear;else if(op==L"stop")r.op=Operation::Stop;else throw std::invalid_argument("unsupported-operation");
    if(object.HasKey(L"targetPid"))r.target.pid=UInt32(object,L"targetPid");if(object.HasKey(L"targetCreated"))r.target.created=UInt64(object,L"targetCreated");
    if(r.op!=Operation::Query){r.desiredRevision=UInt64(object,L"desiredRevision");if(!r.desiredRevision)throw std::invalid_argument("invalid-revision");}
    if(r.op==Operation::Apply){
        if(!r.target.pid||!r.target.created)throw std::invalid_argument("apply-target-required");
        auto level=String(object,L"level");if(level==L"medium")r.level=Level::Medium;else if(level==L"high")r.level=Level::High;else throw std::invalid_argument("unsupported-level");
        r.backgroundOpacity=object.GetNamedNumber(L"backgroundOpacity");if(!std::isfinite(r.backgroundOpacity)||r.backgroundOpacity<0||r.backgroundOpacity>1)throw std::invalid_argument("invalid-background-opacity");
    }
    return r;
}
inline JsonObject EncodeIdentity(TargetIdentity const& t){JsonObject value;Set(value,L"pid",static_cast<double>(t.process.pid));Set64(value,L"created",t.process.created);Set(value,L"sessionId",static_cast<double>(t.sessionId));Set(value,L"integrity",static_cast<double>(t.integrity));Set(value,L"appContainer",t.appContainer);Set(value,L"imagePath",t.imagePath);Set(value,L"packageFullName",t.packageFullName);Set(value,L"packageFamily",t.packageFamily);Set(value,L"hostVersion",t.hostVersion);Set(value,L"xamlVersion",t.xamlVersion);return value;}
inline JsonObject EncodeState(State const& state,std::wstring_view kind,Request const& request){
    JsonObject value;Set(value,L"protocol",Protocol);Set(value,L"sourceCommit",SourceCommit);Set(value,L"tapFileName",TapFileName());Set(value,L"kind",kind);Set(value,L"nonce",request.nonce);Set(value,L"sessionEpoch",request.sessionEpoch);Set(value,L"id",request.id);Set64(value,L"seq",request.seq);
    Set(value,L"phase",Name(state.phase));Set(value,L"reason",state.reason);Set(value,L"hresult",static_cast<double>(state.hresult));value.SetNamedValue(L"targetIdentity",EncodeIdentity(state.target));
    Set64(value,L"desiredRevision",state.desiredRevision);Set64(value,L"appliedRevision",state.appliedRevision);Set64(value,L"rootGeneration",state.rootGeneration);Set(value,L"applied",state.applied);Set(value,L"matchedCount",static_cast<double>(state.matchedCount));Set(value,L"verifiedCount",static_cast<double>(state.verifiedCount));
    JsonArray slots;for(auto const& slot:state.effectiveBrushValues){JsonObject v;Set(v,L"slot",slot.slot);Set(v,L"property",slot.property);Set(v,L"brushType",slot.brushType);Set(v,L"valueSource",slot.valueSource);Set(v,L"owned",slot.owned);Set(v,L"verified",slot.verified);
        v.SetNamedValue(L"effectiveOpacity",slot.effectiveOpacity&&std::isfinite(*slot.effectiveOpacity)?JsonValue::CreateNumberValue(*slot.effectiveOpacity):JsonValue::CreateNullValue());slots.Append(v);}value.SetNamedValue(L"effectiveBrushValues",slots);
    JsonObject restored;Set(restored,L"attempted",static_cast<double>(state.restore.attempted));Set(restored,L"restored",static_cast<double>(state.restore.restored));Set(restored,L"yielded",static_cast<double>(state.restore.yielded));Set(restored,L"pending",static_cast<double>(state.restore.pending));Set(restored,L"failed",static_cast<double>(state.restore.failed));value.SetNamedValue(L"restoreOutcome",restored);
    JsonObject resources;Set(resources,L"workerThreadId",static_cast<double>(state.workerThreadId));Set64(resources,L"workerCreated",state.workerCreated);Set(resources,L"workerCount",static_cast<double>(state.workerCount));Set(resources,L"treeSubscribed",state.treeSubscribed);Set(resources,L"messageWindowCount",static_cast<double>(state.messageWindowCount));Set(resources,L"slotReferenceCount",static_cast<double>(state.slotReferenceCount));value.SetNamedValue(L"resourceState",resources);return value;
}
inline DWORD WaitIo(HANDLE event,std::vector<HANDLE> const& cancel,DWORD timeout){std::array<HANDLE,8> handles{};handles[0]=event;DWORD count=1;for(auto h:cancel)if(h&&h!=INVALID_HANDLE_VALUE&&count<handles.size())handles[count++]=h;auto result=WaitForMultipleObjects(count,handles.data(),FALSE,timeout);if(result==WAIT_OBJECT_0)return result;if(result==WAIT_TIMEOUT)throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_TIMEOUT));throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED));}
inline void SendFrame(HANDLE pipe,std::string const& payload,std::vector<HANDLE> const& cancel){
    if(payload.empty()||payload.size()>FrameLimit)throw std::invalid_argument("frame-too-large");std::vector<char> buffer(4+payload.size());auto size=static_cast<std::uint32_t>(payload.size());for(unsigned i=0;i<4;++i)buffer[i]=static_cast<char>((size>>(8*i))&255);std::copy(payload.begin(),payload.end(),buffer.begin()+4);
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!event)winrt::throw_last_error();OVERLAPPED io{};io.hEvent=event.Get();DWORD done=0;
    while(done<buffer.size()){
        ResetEvent(event.Get());DWORD written=0;BOOL ok=WriteFile(pipe,buffer.data()+done,static_cast<DWORD>(buffer.size()-done),&written,&io);
        if(!ok){if(GetLastError()!=ERROR_IO_PENDING)winrt::throw_last_error();try{WaitIo(event.Get(),cancel,3000);}catch(...){CancelIoEx(pipe,&io);GetOverlappedResult(pipe,&io,&written,TRUE);throw;}if(!GetOverlappedResult(pipe,&io,&written,FALSE))winrt::throw_last_error();}
        if(!written)winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_BROKEN_PIPE));done+=written;
    }
}
class FrameReader {
    HANDLE pipe=nullptr;Handle event;OVERLAPPED io{};std::vector<char> buffer=std::vector<char>(4);DWORD offset=0;bool header=true,pending=false,ready=false;
    void Consume(DWORD bytes){if(!bytes)winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_BROKEN_PIPE));offset+=bytes;if(offset==buffer.size()){if(header){std::uint32_t length=0;for(unsigned i=0;i<4;++i)length|=static_cast<std::uint32_t>(static_cast<unsigned char>(buffer[i]))<<(8*i);if(!length||length>FrameLimit)throw std::invalid_argument("frame-length");buffer.assign(length,0);offset=0;header=false;}else ready=true;}}
public:
    explicit FrameReader(HANDLE p):pipe(p),event(CreateEventW(nullptr,TRUE,FALSE,nullptr)){if(!event)winrt::throw_last_error();io.hEvent=event.Get();}
    ~FrameReader(){if(pending){CancelIoEx(pipe,&io);DWORD ignored=0;GetOverlappedResult(pipe,&io,&ignored,TRUE);}}
    FrameReader(FrameReader const&)=delete;FrameReader& operator=(FrameReader const&)=delete;
    HANDLE Event()const{return event.Get();}bool Ready()const{return ready;}
    void Advance(){
        if(pending){DWORD bytes=0;if(!GetOverlappedResult(pipe,&io,&bytes,FALSE)){if(GetLastError()==ERROR_IO_INCOMPLETE)return;winrt::throw_last_error();}pending=false;Consume(bytes);}
        while(!ready){ResetEvent(event.Get());DWORD bytes=0;BOOL ok=ReadFile(pipe,buffer.data()+offset,static_cast<DWORD>(buffer.size()-offset),&bytes,&io);if(!ok){if(GetLastError()!=ERROR_IO_PENDING)winrt::throw_last_error();pending=true;return;}Consume(bytes);}
    }
    std::string Take(){if(!ready)throw std::logic_error("frame-not-ready");std::string result(buffer.begin(),buffer.end());buffer.assign(4,0);offset=0;header=true;ready=false;return result;}
};
inline Handle CreatePrivatePipe(std::wstring const& name,Process const& self){
    auto sddl=L"D:P(A;;GA;;;"+self.userSid+L")S:(ML;;NW;;;ME)";PSECURITY_DESCRIPTOR descriptor=nullptr;
    if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),SDDL_REVISION_1,&descriptor,nullptr))winrt::throw_last_error();
    SECURITY_ATTRIBUTES attributes{sizeof(attributes),descriptor,FALSE};Handle pipe(CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,PIPE_TYPE_BYTE|PIPE_READMODE_BYTE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,FrameLimit+4,FrameLimit+4,0,&attributes));LocalFree(descriptor);if(!pipe)winrt::throw_last_error();return pipe;
}
inline void ConnectServer(HANDLE pipe,std::vector<HANDLE> const& cancel){Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));OVERLAPPED io{};io.hEvent=event.Get();if(ConnectNamedPipe(pipe,&io))return;auto error=GetLastError();if(error==ERROR_PIPE_CONNECTED)return;if(error!=ERROR_IO_PENDING)winrt::throw_hresult(HRESULT_FROM_WIN32(error));try{WaitIo(event.Get(),cancel,10000);}catch(...){CancelIoEx(pipe,&io);DWORD ignored=0;GetOverlappedResult(pipe,&io,&ignored,TRUE);throw;}DWORD ignored=0;if(!GetOverlappedResult(pipe,&io,&ignored,FALSE))winrt::throw_last_error();}
}