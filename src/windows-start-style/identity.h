#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <appmodel.h>
#include <sddl.h>
#include <tlhelp32.h>
#include <bcrypt.h>
#include <winver.h>
#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>
#include <utility>
#include "protocol.h"
#ifndef MAGIC_START_STYLE_OWNED_FIXTURE
#include "../shared/trusted-win32-install.h"
#endif
namespace MagicWindowsStartStyle {
class Handle {
    HANDLE value=nullptr;
public:
    Handle()=default;explicit Handle(HANDLE v):value(v){}
    ~Handle(){Reset();}Handle(Handle const&)=delete;Handle& operator=(Handle const&)=delete;
    Handle(Handle&& other)noexcept:value(std::exchange(other.value,nullptr)){}
    Handle& operator=(Handle&& other)noexcept{if(this!=&other){Reset();value=std::exchange(other.value,nullptr);}return *this;}
    void Reset(HANDLE next=nullptr){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);value=next;}
    HANDLE Get()const{return value;}explicit operator bool()const{return value&&value!=INVALID_HANDLE_VALUE;}
};
inline std::uint64_t Birth(HANDLE process){FILETIME c{},e{},k{},u{};return GetProcessTimes(process,&c,&e,&k,&u)?static_cast<std::uint64_t>(c.dwHighDateTime)<<32|c.dwLowDateTime:0;}
inline bool EqualPath(std::wstring const& a,std::wstring const& b){return !a.empty()&&!b.empty()&&_wcsicmp(a.c_str(),b.c_str())==0;}
inline std::wstring Canonical(std::wstring const& input){
    Handle file(CreateFileW(input.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr));if(!file)return {};
    wchar_t path[32768]{};auto count=GetFinalPathNameByHandleW(file.Get(),path,32768,FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);if(!count||count>=32768)return {};
    std::wstring result(path,count);if(result.starts_with(L"\\\\?\\"))result.erase(0,4);if(result.size()<4||result[1]!=L':'||result[2]!=L'\\')return {};return result;
}
inline std::wstring ModulePath(HMODULE module=nullptr){wchar_t path[32768]{};auto n=GetModuleFileNameW(module,path,32768);return n&&n<32768?Canonical(std::wstring(path,n)):L"";}
inline std::wstring Directory(std::wstring const& value){return std::filesystem::path(value).parent_path().wstring();}
inline std::wstring FileName(std::wstring const& value){return std::filesystem::path(value).filename().wstring();}
inline std::vector<std::byte> TokenData(HANDLE token,TOKEN_INFORMATION_CLASS kind){
    DWORD bytes=0;GetTokenInformation(token,kind,nullptr,0,&bytes);if(bytes==0||bytes>65536)return {};
    std::vector<std::byte> result(bytes);if(!GetTokenInformation(token,kind,result.data(),bytes,&bytes))return {};return result;
}
struct Process {
    Handle handle;TargetIdentity identity;std::wstring userSid;
    bool Live()const{return handle&&WaitForSingleObject(handle.Get(),0)==WAIT_TIMEOUT&&Birth(handle.Get())==identity.process.created;}
};
inline bool ReadProcess(DWORD pid,Process& output,std::wstring& reason){
    Process next;next.handle.Reset(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid));if(!next.handle){reason=L"process-inaccessible";return false;}
    next.identity.process={pid,Birth(next.handle.Get())};DWORD session=0;if(!next.identity.process.created||!ProcessIdToSessionId(pid,&session)){reason=L"process-identity-unavailable";return false;}next.identity.sessionId=session;
    wchar_t image[32768]{};DWORD count=32768;if(!QueryFullProcessImageNameW(next.handle.Get(),0,image,&count)){reason=L"process-image-unavailable";return false;}
    next.identity.imagePath=Canonical(std::wstring(image,count));if(next.identity.imagePath.empty()){reason=L"process-image-canonical-unavailable";return false;}
    HANDLE raw=nullptr;if(!OpenProcessToken(next.handle.Get(),TOKEN_QUERY,&raw)){reason=L"process-token-unavailable";return false;}Handle token(raw);
    auto user=TokenData(token.Get(),TokenUser),integrity=TokenData(token.Get(),TokenIntegrityLevel),container=TokenData(token.Get(),TokenIsAppContainer);
    if(user.empty()||integrity.empty()||container.size()<sizeof(DWORD)){reason=L"process-token-incomplete";return false;}
    auto sid=reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid;LPWSTR text=nullptr;if(!ConvertSidToStringSidW(sid,&text)){reason=L"process-user-unavailable";return false;}next.userSid=text;LocalFree(text);
    auto label=reinterpret_cast<TOKEN_MANDATORY_LABEL*>(integrity.data())->Label.Sid;
    if(!IsValidSid(label)||*GetSidSubAuthorityCount(label)==0){reason=L"process-integrity-invalid";return false;}
    next.identity.integrity=*GetSidSubAuthority(label,*GetSidSubAuthorityCount(label)-1);next.identity.appContainer=*reinterpret_cast<DWORD*>(container.data())!=0;
    UINT32 size=0;if(GetPackageFullName(next.handle.Get(),&size,nullptr)==ERROR_INSUFFICIENT_BUFFER&&size<=4096){std::wstring package(size,L'\0');if(GetPackageFullName(next.handle.Get(),&size,package.data())==ERROR_SUCCESS){package.resize(wcslen(package.c_str()));next.identity.packageFullName=std::move(package);}}
    size=0;if(GetPackageFamilyName(next.handle.Get(),&size,nullptr)==ERROR_INSUFFICIENT_BUFFER&&size<=4096){std::wstring family(size,L'\0');if(GetPackageFamilyName(next.handle.Get(),&size,family.data())==ERROR_SUCCESS){family.resize(wcslen(family.c_str()));next.identity.packageFamily=std::move(family);}}
    if(!next.Live()){reason=L"process-exited";return false;}output=std::move(next);return true;
}
inline bool SameMedium(Process const& a,Process const& b){return a.Live()&&b.Live()&&a.userSid==b.userSid&&a.identity.sessionId==b.identity.sessionId&&a.identity.integrity==SECURITY_MANDATORY_MEDIUM_RID&&b.identity.integrity==SECURITY_MANDATORY_MEDIUM_RID&&!a.identity.appContainer&&!b.identity.appContainer;}
inline bool TrustedParent(Process const& parent,Process const& self,std::wstring const& codeDirectory,std::wstring& reason){
    if(!SameMedium(parent,self)){reason=L"parent-user-session-integrity";return false;}
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
    auto name=FixtureParentName;
#else
    auto name=L"MagicCommunity.exe";if(!magic::installed::Tree(std::filesystem::path(codeDirectory))){reason=L"untrusted-installed-parent-tree";return false;}
#endif
    if(!EqualPath(parent.identity.imagePath,Canonical((std::filesystem::path(codeDirectory)/name).wstring()))){reason=L"parent-image-mismatch";return false;}
    return true;
}
inline bool TrustedTarget(Process const& target,Process const& self,std::wstring const& codeDirectory,DWORD parentPid,std::wstring& reason){
    if(!SameMedium(target,self)){reason=L"target-user-session-integrity";return false;}
#ifdef MAGIC_START_STYLE_OWNED_FIXTURE
    if(!EqualPath(target.identity.imagePath,Canonical((std::filesystem::path(codeDirectory)/FixtureHostName).wstring()))||!target.identity.packageFullName.empty()){reason=L"fixture-target-mismatch";return false;}
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));PROCESSENTRY32W e{sizeof(e)};bool child=false;
    if(snapshot&&Process32FirstW(snapshot.Get(),&e))do{if(e.th32ProcessID==target.identity.process.pid){child=e.th32ParentProcessID==parentPid;break;}}while(Process32NextW(snapshot.Get(),&e));
    if(!child){reason=L"fixture-target-not-parent-child";return false;}return true;
#else
    (void)codeDirectory;(void)parentPid;
    constexpr wchar_t family[]=L"Microsoft.Windows.StartMenuExperienceHost_cw5n1h2txyewy";
    if(target.identity.packageFamily!=family||target.identity.packageFullName.empty()){reason=L"target-package-mismatch";return false;}
    UINT32 bytes=0;auto status=GetPackagePathByFullName(target.identity.packageFullName.c_str(),&bytes,nullptr);
    if(status!=ERROR_INSUFFICIENT_BUFFER||bytes==0||bytes>32768){reason=L"target-package-path-unavailable";return false;}
    std::wstring package(bytes,L'\0');if(GetPackagePathByFullName(target.identity.packageFullName.c_str(),&bytes,package.data())!=ERROR_SUCCESS){reason=L"target-package-path-unavailable";return false;}package.resize(wcslen(package.c_str()));
    wchar_t windows[32768]{};auto n=GetSystemWindowsDirectoryW(windows,32768);if(!n||n>=32768){reason=L"system-directory-unavailable";return false;}
    auto expected=Canonical((std::filesystem::path(windows)/L"SystemApps"/family/L"StartMenuExperienceHost.exe").wstring());
    auto fromPackage=Canonical((std::filesystem::path(package)/L"StartMenuExperienceHost.exe").wstring());
    if(!EqualPath(target.identity.imagePath,expected)||!EqualPath(fromPackage,expected)){reason=L"target-protected-system-image-mismatch";return false;}return true;
#endif
}
inline std::wstring RandomNonce(){unsigned char bytes[16]{};if(BCryptGenRandom(nullptr,bytes,sizeof(bytes),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)return {};constexpr wchar_t hex[]=L"0123456789abcdef";std::wstring text;for(auto b:bytes){text+=hex[b>>4];text+=hex[b&15];}return text;}
inline bool Nonce(std::wstring_view value){return value.size()==32&&std::all_of(value.begin(),value.end(),[](wchar_t c){return (c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f');});}
inline bool Decimal(std::wstring_view text,std::uint64_t& value){if(text.empty()||text.size()>20||(text.size()>1&&text.front()==L'0'))return false;std::uint64_t n=0;for(auto c:text){if(c<L'0'||c>L'9'||n>(UINT64_MAX-static_cast<unsigned>(c-L'0'))/10)return false;n=n*10+static_cast<unsigned>(c-L'0');}value=n;return true;}
}