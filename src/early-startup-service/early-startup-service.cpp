#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include "../shared/trusted-win32-install.h"
#include "early-startup-work.h"

namespace magic::early {
struct Handle {
    HANDLE value=nullptr;
    Handle()=default;explicit Handle(HANDLE handle):value(handle){}
    Handle(Handle const&)=delete;Handle& operator=(Handle const&)=delete;
    ~Handle(){Reset();}
    void Reset(HANDLE next=nullptr){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);value=next;}
    explicit operator bool()const{return value&&value!=INVALID_HANDLE_VALUE;}
};
inline std::wstring Self() {
    std::wstring value(32768,L'\0');auto length=GetModuleFileNameW(nullptr,value.data(),static_cast<DWORD>(value.size()));
    if(!length||length>=value.size())return {};value.resize(length);return value;
}
inline bool ServiceContext() {
    DWORD session=1;if(!ProcessIdToSessionId(GetCurrentProcessId(),&session)||session!=0)return false;
    Handle token;if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token.value))return false;
    DWORD bytes=0;GetTokenInformation(token.value,TokenUser,nullptr,0,&bytes);
    if(!bytes||bytes>65536)return false;
    std::array<BYTE,65536> data{};
    if(!GetTokenInformation(token.value,TokenUser,data.data(),bytes,&bytes))return false;
    return IsWellKnownSid(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid,WinLocalServiceSid)!=FALSE;
}
// The only child command is this same protected image with --prepare. An
// anonymous non-inheritable job owns it from its suspended first instruction.
inline DWORD BoundedChild(HANDLE stop,unsigned waitMs=ParentWaitMs,HANDLE* observation=nullptr) {
    if(observation)*observation=nullptr;
    auto self=Self();if(self.empty())return ERROR_BAD_PATHNAME;
    Handle job(CreateJobObjectW(nullptr,nullptr));if(!job)return GetLastError();
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE|JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
    limits.BasicLimitInformation.ActiveProcessLimit=1;
    if(!SetInformationJobObject(job.value,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))return GetLastError();
    std::wstring command=L"\""+self+L"\" --prepare";STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION child{};
    auto directory=std::filesystem::path(self).parent_path();
    if(!CreateProcessW(self.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED|CREATE_NO_WINDOW,nullptr,directory.c_str(),&startup,&child))return GetLastError();
    Handle process(child.hProcess),thread(child.hThread);
    if(!AssignProcessToJobObject(job.value,process.value)){
        auto error=GetLastError();TerminateProcess(process.value,error);WaitForSingleObject(process.value,500);return error;
    }
    if(ResumeThread(thread.value)==DWORD(-1)){auto error=GetLastError();job.Reset();WaitForSingleObject(process.value,500);return error;}
    if(observation&&!DuplicateHandle(GetCurrentProcess(),process.value,GetCurrentProcess(),observation,SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,0)){
        auto error=GetLastError();job.Reset();WaitForSingleObject(process.value,500);return error;
    }
    HANDLE handles[]={stop,process.value};auto result=WaitForMultipleObjects(2,handles,FALSE,waitMs);
    DWORD exit=ERROR_GEN_FAILURE;
    if(result==WAIT_OBJECT_0+1){if(!GetExitCodeProcess(process.value,&exit))exit=GetLastError();}
    else exit=result==WAIT_OBJECT_0?ERROR_CANCELLED:result==WAIT_TIMEOUT?WAIT_TIMEOUT:GetLastError();
    job.Reset(); // Cancels only our job, including a blocked preparation read.
    if(result!=WAIT_OBJECT_0+1)WaitForSingleObject(process.value,500);
    return exit;
}
struct FileReader {
    std::filesystem::path root;Handle file;std::array<BYTE,ChunkBytes> buffer{};
    explicit FileReader(std::filesystem::path path):root(std::move(path)){}
    ULONGLONG Now()const{return GetTickCount64();}
    bool Open(std::wstring_view name) {
        Close();auto path=root/std::wstring(name);
        // A fixed subdirectory (currently dotnet) must also remain protected.
        for(auto parent=path.parent_path();parent!=root;parent=parent.parent_path())
            if(parent.empty()||!installed::Protected(parent))return false;
        if(!installed::Protected(path))return false;
        file.Reset(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if(!file||!GetFileInformationByHandle(file.value,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))){Close();return false;}
        return true;
    }
    bool Read(unsigned wanted,unsigned& read){DWORD bytes=0;bool ok=ReadFile(file.value,buffer.data(),wanted,&bytes,nullptr)!=FALSE;read=bytes;return ok;}
    void Close(){file.Reset();}
};
inline DWORD Prepare() {
    if(!ServiceContext())return ERROR_ACCESS_DENIED;
    auto root=installed::Root();auto self=std::filesystem::path(Self());
    if(root.empty()||_wcsicmp(self.parent_path().c_str(),root.c_str())||!installed::Protected(root))return ERROR_ACCESS_DENIED;
    if(!installed::FixedVolumeRoot(root.root_path()))return ERROR_ACCESS_DENIED;
    for(auto ancestor=root.parent_path();!ancestor.empty();) {
        if(!installed::Protected(ancestor,true))return ERROR_ACCESS_DENIED;
        auto next=ancestor.parent_path();if(next==ancestor)break;ancestor=next;
    }
    FileReader reader(root);auto result=Warm(reader);
    if(!result.bytes)return ERROR_READ_FAULT;
    if(result.expired)return WAIT_TIMEOUT;
    return result.failed?ERROR_READ_FAULT:ERROR_SUCCESS;
}
inline SERVICE_STATUS_HANDLE statusHandle=nullptr;
inline SERVICE_STATUS status{};
inline HANDLE stopEvent=nullptr;
inline std::mutex statusMutex;
inline void Report(DWORD state,DWORD code=ERROR_SUCCESS) {
    std::lock_guard lock(statusMutex);
    if(status.dwCurrentState==SERVICE_STOPPED&&state!=SERVICE_START_PENDING)return;
    status.dwServiceType=SERVICE_WIN32_OWN_PROCESS;status.dwCurrentState=state;
    status.dwControlsAccepted=state==SERVICE_RUNNING?SERVICE_ACCEPT_STOP|SERVICE_ACCEPT_SHUTDOWN:0;
    status.dwWin32ExitCode=code==ERROR_CANCELLED?ERROR_SUCCESS:code;
    status.dwWaitHint=state==SERVICE_START_PENDING||state==SERVICE_STOP_PENDING?4000:0;
    status.dwCheckPoint=status.dwWaitHint?status.dwCheckPoint+1:0;
    SetServiceStatus(statusHandle,&status);
}
inline DWORD WINAPI Control(DWORD control,DWORD,void*,void*) {
    if(control==SERVICE_CONTROL_STOP||control==SERVICE_CONTROL_SHUTDOWN) {
        Report(SERVICE_STOP_PENDING);if(stopEvent)SetEvent(stopEvent);return NO_ERROR;
    }
    if(control==SERVICE_CONTROL_INTERROGATE){std::lock_guard lock(statusMutex);SetServiceStatus(statusHandle,&status);return NO_ERROR;}
    return ERROR_CALL_NOT_IMPLEMENTED;
}
inline void WINAPI Main(DWORD,LPWSTR*) {
    statusHandle=RegisterServiceCtrlHandlerExW(L"MagicCommunityEarlyStartup",Control,nullptr);if(!statusHandle)return;
    Report(SERVICE_START_PENDING);
    if(!ServiceContext()){Report(SERVICE_STOPPED,ERROR_ACCESS_DENIED);return;}
    // This event lives until process exit, so a concurrent stop callback can
    // never signal a closed/reused handle after preparation has finished.
    stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if(!stopEvent){Report(SERVICE_STOPPED,GetLastError());return;}
    Report(SERVICE_RUNNING);auto result=BoundedChild(stopEvent);Report(SERVICE_STOPPED,result);
}
}
#ifndef MAGIC_EARLY_COMPONENT_TEST
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    int count=0;auto args=CommandLineToArgvW(GetCommandLineW(),&count);if(!args)return ERROR_INVALID_PARAMETER;
    std::wstring mode=count==2?args[1]:L"";LocalFree(args);
    if(mode==L"--prepare")return static_cast<int>(magic::early::Prepare());
    if(mode!=L"--service")return ERROR_INVALID_PARAMETER;
    SERVICE_TABLE_ENTRYW table[]={{const_cast<LPWSTR>(L"MagicCommunityEarlyStartup"),magic::early::Main},{nullptr,nullptr}};
    if(!StartServiceCtrlDispatcherW(table))return static_cast<int>(GetLastError());
    return ERROR_SUCCESS;
}
#endif
