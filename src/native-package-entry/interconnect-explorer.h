#pragma once
#include <windows.h>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// Invoked only by an explicit selection, never on menu construction.
// This client cannot start the desktop, select a peer or send bytes to a phone.
namespace magic::explorer {
struct Guard {
    HANDLE value;
    ~Guard(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
};
inline bool FileArgument(std::wstring_view path){
    if(path.size()<4||path.size()>32000||path.substr(1,2)!=L":\\"||
        !((path[0]>=L'A'&&path[0]<=L'Z')||(path[0]>=L'a'&&path[0]<=L'z'))||
        path.substr(2).find_first_of(L":\"<>|?*/")!=path.npos)return false;
    for(auto c:path)if(c<32)return false;
    return path.back()!=L'\\';
}
inline bool Arguments(int count, wchar_t** args,std::wstring& file){
    file.clear();
    if(count<3||std::wstring_view(args[1])!=L"--interconnect-explorer")return false;
    if(count==3&&std::wstring_view(args[2])==L"settings")return true;
    if(count!=4||std::wstring_view(args[2])!=L"file"||!FileArgument(args[3]))return false;
    file=args[3];
    return true;
}
inline bool Exchange(HANDLE pipe,bool write,void* data,DWORD length,ULONGLONG deadline){
    Guard event{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    if(!event.value)return false;
    OVERLAPPED ov{};ov.hEvent=event.value;
    DWORD done=0;
    BOOL ok=write?WriteFile(pipe,data,length,&done,&ov):ReadFile(pipe,data,length,&done,&ov);
    if(!ok){
        if(GetLastError()!=ERROR_IO_PENDING)return false;
        auto now=GetTickCount64();
        if(now>=deadline||WaitForSingleObject(event.value,static_cast<DWORD>(deadline-now))!=WAIT_OBJECT_0){
            CancelIoEx(pipe,&ov);GetOverlappedResult(pipe,&ov,&done,TRUE);return false;
        }
        if(!GetOverlappedResult(pipe,&ov,&done,FALSE))return false;
    }
    return done==length;
}
inline bool Forward(const std::wstring& name,const std::filesystem::path& expected,const std::wstring& file,bool foreground=false){
    auto connect=[&]{return CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);};
    Guard pipe{connect()};
    if(pipe.value==INVALID_HANDLE_VALUE&&GetLastError()==ERROR_PIPE_BUSY&&WaitNamedPipeW(name.c_str(),400))
        pipe.value=connect();
    if(pipe.value==INVALID_HANDLE_VALUE)return false;
    ULONG pid=0;DWORD session=0,ours=0;
    if(!GetNamedPipeServerProcessId(pipe.value,&pid)||!ProcessIdToSessionId(pid,&session)||
        !ProcessIdToSessionId(GetCurrentProcessId(),&ours)||session!=ours)return false;
    Guard peer{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid)};
    wchar_t image[32768]{};DWORD size=32768;
    if(!peer.value||!QueryFullProcessImageNameW(peer.value,0,image,&size)||
        !size||_wcsicmp(image,expected.c_str())!=0)return false;
    // Also verify the server belongs to the interactive caller.
    HANDLE raw=nullptr;
    if(!OpenProcessToken(peer.value,TOKEN_QUERY,&raw))return false;
    Guard owner{raw};
    alignas(TOKEN_USER) BYTE from[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE]{},to[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE]{};
    if(!GetTokenInformation(GetCurrentProcessToken(),TokenUser,from,sizeof(from),&size)||
       !GetTokenInformation(owner.value,TokenUser,to,sizeof(to),&size)||
       !EqualSid(reinterpret_cast<TOKEN_USER*>(from)->User.Sid,reinterpret_cast<TOKEN_USER*>(to)->User.Sid))return false;
    if(foreground)AllowSetForegroundWindow(pid);
    DWORD bytes=static_cast<DWORD>(file.size()*sizeof(wchar_t));
    std::vector<BYTE> request(sizeof(bytes)+bytes);
    memcpy(request.data(),&bytes,sizeof(bytes));memcpy(request.data()+sizeof(bytes),file.data(),bytes);
    auto deadline=GetTickCount64()+2000;
    BYTE ack=0;
    return Exchange(pipe.value,true,request.data(),static_cast<DWORD>(request.size()),deadline)&&
        Exchange(pipe.value,false,&ack,1,deadline)&&ack==1;
}
inline int Invoke(const std::filesystem::path& directory,const std::wstring& file){
    DWORD session=0;
    if(ProcessIdToSessionId(GetCurrentProcessId(),&session)&&
        Forward(L"\\\\.\\pipe\\MagicCommunity.Interconnect.Explorer.v1."+std::to_wstring(session),
                directory/L"MagicCommunity.exe",file,true))return 0;
    MessageBoxW(nullptr,L"请确认社区版正在运行，且已开启互联和 Windows 右键入口，再重新选择。",L"互联",MB_OK|MB_ICONINFORMATION);
    return 1;
}
}
