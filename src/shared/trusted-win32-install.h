#pragma once
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <shlobj.h>
#include <filesystem>
#include <chrono>
#include <atomic>
#include <string>

// An unpackaged helper has no OS package identity. The machine installation
// record chooses the root; administrator-owned files and ancestors grant trust.
// Never infer trust from a request-supplied or per-user data path.
namespace magic::installed {
inline std::filesystem::path Root() {
    HKEY record=nullptr;
    auto status=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{80B5D4B1-E952-4B68-B38A-368DC145B09F}_is1",0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&record);
    wchar_t installed[32768]{};DWORD bytes=sizeof(installed);
    if(status==ERROR_SUCCESS){
        status=RegGetValueW(record,nullptr,L"InstallLocation",RRF_RT_REG_SZ,nullptr,installed,&bytes);RegCloseKey(record);
        if(status!=ERROR_SUCCESS)return {};
        std::wstring path=installed;while(path.size()>3&&path.back()==L'\\')path.pop_back();
        if(path.size()<4||!iswalpha(path[0])||path[1]!=L':'||path[2]!=L'\\'||path.find(L'%')!=std::wstring::npos)return {};
        wchar_t canonical[32768]{};auto length=GetFullPathNameW(path.c_str(),32768,canonical,nullptr);
        return length>3&&length<32768?std::filesystem::path(canonical):std::filesystem::path{};
    }
    if(status!=ERROR_FILE_NOT_FOUND&&status!=ERROR_PATH_NOT_FOUND)return {};
    PWSTR value=nullptr;
    if(FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFiles,0,nullptr,&value)))return {};
    std::filesystem::path result=std::filesystem::path(value)/L"MagicCommunityDesktop";
    CoTaskMemFree(value);return result;
}
inline bool Privileged(PSID sid) {
    if(!sid||!IsValidSid(sid))return false;
    if(IsWellKnownSid(sid,WinLocalSystemSid)||IsWellKnownSid(sid,WinBuiltinAdministratorsSid))return true;
    PSID installer=nullptr;
    if(!ConvertStringSidToSidW(L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464",&installer))return false;
    bool result=EqualSid(sid,installer)!=FALSE;LocalFree(installer);return result;
}
inline bool FixedVolumeRoot(std::filesystem::path const& path) {
    auto value=path.native();
    if(value.size()!=3||!iswalpha(value[0])||value[1]!=L':'||value[2]!=L'\\'||GetDriveTypeW(value.c_str())!=DRIVE_FIXED)return false;
    wchar_t target[32768]{};
    if(!QueryDosDeviceW(value.substr(0,2).c_str(),target,32768))return false;
    std::wstring device=target,prefix=L"\\Device\\HarddiskVolume";
    if(device.size()<=prefix.size()||_wcsnicmp(device.c_str(),prefix.c_str(),prefix.size()))return false;
    return device.find_first_not_of(L"0123456789",prefix.size())==std::wstring::npos;
}
inline DWORD UnsafeWriteMask(bool ancestor,bool volumeRoot) {
    DWORD authority=FILE_DELETE_CHILD|WRITE_DAC|WRITE_OWNER|GENERIC_ALL;
    if(ancestor&&volumeRoot)return authority;
    return authority|DELETE|FILE_WRITE_EA|FILE_WRITE_ATTRIBUTES|GENERIC_WRITE|(ancestor?0:FILE_WRITE_DATA|FILE_APPEND_DATA);
}
inline bool ProtectedOwnerAndAcl(std::filesystem::path const& path,bool ancestor,PSID owner,PACL acl) {
    bool valid=Privileged(owner)&&acl;
    // Same root-specific rule as setup and Win32Installation. Ordinary parent
    // directories, installed files and reparse points retain all protections.
    DWORD writes=UnsafeWriteMask(ancestor,ancestor&&FixedVolumeRoot(path));
    for(DWORD i=0;valid&&i<acl->AceCount;i++) {
        void* item=nullptr;if(!GetAce(acl,i,&item)){valid=false;break;}
        auto header=static_cast<ACE_HEADER*>(item);
        if(header->AceFlags&INHERIT_ONLY_ACE)continue;
        if(header->AceType==ACCESS_ALLOWED_ACE_TYPE) {
            auto ace=static_cast<ACCESS_ALLOWED_ACE*>(item);
            if((ace->Mask&writes)&&!Privileged(&ace->SidStart))valid=false;
        } else if(header->AceType!=ACCESS_DENIED_ACE_TYPE)valid=false;
    }
    return valid;
}
inline bool Protected(std::filesystem::path const& path,bool ancestor=false) {
    DWORD attributes=GetFileAttributesW(path.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
    PSECURITY_DESCRIPTOR descriptor=nullptr;PSID owner=nullptr;PACL acl=nullptr;
    if(GetNamedSecurityInfoW(path.c_str(),SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,&owner,nullptr,&acl,nullptr,&descriptor)!=ERROR_SUCCESS)return false;
    bool valid=ProtectedOwnerAndAcl(path,ancestor,owner,acl);
    LocalFree(descriptor);return valid;
}
// Only the opted-in launcher uses the measured path. Other helpers keep
// their original path-based queries. Never reuse a result between objects.
struct LogonTreeTiming {
    using Clock=std::chrono::steady_clock;
    using Duration=Clock::duration;
    Duration root{},parents{},attributes{},security{},policy{},total{},slowest{};
    // attributes measures caller wait and attribute checks. Concurrent open
    // work can overlap, so its cumulative duration is reported separately.
    Duration batchOpen{};
    size_t count=0,openedAhead=0;
};
inline HANDLE OpenLogonFile(std::filesystem::path const& path) noexcept {
    // Both queries must refer to this same object, including for directories.
    // Do not follow the final link, change sharing policy for writers or request write access.
    return CreateFileW(path.c_str(),READ_CONTROL|FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
}
// Consumes the handle on success and on every failure.
inline bool CheckLogonHandle(std::filesystem::path const& path,LogonTreeTiming& t,
                             LogonTreeTiming::Clock::time_point start,HANDLE file,bool regular) {
    using Clock=LogonTreeTiming::Clock;
    FILE_ATTRIBUTE_TAG_INFO info{};
    bool ordinary=file!=INVALID_HANDLE_VALUE&&GetFileInformationByHandleEx(file,FileAttributeTagInfo,&info,sizeof info)&&
        !(info.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)&&(!regular||!(info.FileAttributes&FILE_ATTRIBUTE_DIRECTORY));
    auto opened=Clock::now();t.attributes+=opened-start;
    if(!ordinary){if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);return false;}
    PSECURITY_DESCRIPTOR descriptor=nullptr;PSID owner=nullptr;PACL acl=nullptr;
    auto status=GetSecurityInfo(file,SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,
        &owner,nullptr,&acl,nullptr,&descriptor);
    CloseHandle(file);
    auto checked=Clock::now();t.security+=checked-opened;
    if(status!=ERROR_SUCCESS)return false;
    bool valid=ProtectedOwnerAndAcl(path,false,owner,acl);
    LocalFree(descriptor);t.policy+=Clock::now()-checked;
    return valid;
}
inline bool ProtectedLogonItem(std::filesystem::path const& path,LogonTreeTiming& t) {
    auto start=LogonTreeTiming::Clock::now();
    return CheckLogonHandle(path,t,start,OpenLogonFile(path),false);
}

// Only overlap the slow read-only opens. The caller checks the returned handles
// strictly in enumeration order, drains before every directory and never shares
// a success result. No worker survives this one login check, even on failure.
template<auto Open>
class LogonOpens {
    using Clock=LogonTreeTiming::Clock;
    struct Slot {
        std::filesystem::path path;
        HANDLE file=INVALID_HANDLE_VALUE;
        Clock::duration elapsed{};
    };
    static constexpr size_t width=16;
    Slot slots[width]{};
    PTP_POOL pool=nullptr;
    PTP_WORK work=nullptr;
    size_t pending=0;
    std::atomic<size_t> next{};

    void OpenBatch() noexcept {
        for(;;){
            auto i=next.fetch_add(1,std::memory_order_relaxed);
            if(i>=pending)return;
            auto& slot=slots[i];
            auto start=Clock::now();
            slot.file=Open(slot.path);
            slot.elapsed=Clock::now()-start;
        }
    }
    static void CALLBACK Run(PTP_CALLBACK_INSTANCE,void* context,PTP_WORK) noexcept {
        static_cast<LogonOpens*>(context)->OpenBatch();
    }
public:
    LogonOpens()=default;
    LogonOpens(const LogonOpens&)=delete;
    LogonOpens& operator=(const LogonOpens&)=delete;
    ~LogonOpens() {
        if(work)CloseThreadpoolWork(work);
        if(pool)CloseThreadpool(pool);
        for(auto& slot:slots)if(slot.file!=INVALID_HANDLE_VALUE)CloseHandle(slot.file);
    }
    bool Start() {
        pool=CreateThreadpool(nullptr);
        if(!pool)return false;
        SetThreadpoolThreadMaximum(pool,1);
        TP_CALLBACK_ENVIRON env;
        InitializeThreadpoolEnvironment(&env);
        SetThreadpoolCallbackPool(&env,pool);
        work=CreateThreadpoolWork(Run,this,&env);
        DestroyThreadpoolEnvironment(&env);
        return work!=nullptr;
    }
    bool Push(std::filesystem::path const& path,LogonTreeTiming& t) {
        slots[pending++].path=path;
        return pending<width||Finish(t);
    }
    bool Finish(LogonTreeTiming& t) {
        if(!pending)return true;
        next.store(0,std::memory_order_relaxed);
        auto start=Clock::now();
        // One bounded task per batch. The launcher also opens files, so the
        // helper need not wake for individual files or small cached reads.
        if(pending>1)SubmitThreadpoolWork(work);
        OpenBatch();
        if(pending>1)WaitForThreadpoolWorkCallbacks(work,FALSE);
        t.attributes+=Clock::now()-start;
        for(size_t i=0;i<pending;++i){
            auto& slot=slots[i];
            auto file=slot.file;
            slot.file=INVALID_HANDLE_VALUE;
            ++t.openedAhead;
            t.batchOpen+=slot.elapsed;
            auto check=Clock::now();
            if(!CheckLogonHandle(slot.path,t,check,file,true))return false;
            auto elapsed=slot.elapsed+(Clock::now()-check);
            if(elapsed>t.slowest)t.slowest=elapsed;
        }
        pending=0;
        return true;
    }
};


template<auto Open=OpenLogonFile>
inline bool CheckLogonChildren(std::filesystem::path const& root,LogonTreeTiming& t) {
    using Clock=LogonTreeTiming::Clock;
    LogonOpens<Open> ahead;
    unsigned slow=0;
    bool enabled=false,tried=false;
    for(auto it=std::filesystem::recursive_directory_iterator(root);it!=std::filesystem::recursive_directory_iterator{};++it){
        if(++t.count>8192)return false;
        if(enabled&&std::filesystem::is_regular_file(it->symlink_status())){
            // A queued path cannot become a parent. A changed type or reparse
            // point at open time is rejected by the same-handle attribute check.
            it.disable_recursion_pending();
            if(!ahead.Push(it->path(),t))return false;
            continue;
        }
        if(!ahead.Finish(t))return false;
        auto start=Clock::now();
        auto previous=t.attributes;
        if(!CheckLogonHandle(it->path(),t,start,Open(it->path()),false))return false;
        auto elapsed=Clock::now()-start;
        if(elapsed>t.slowest)t.slowest=elapsed;
        // A hot tree or a single slow outlier should not allocate any workers.
        if(!tried&&t.attributes-previous>=std::chrono::milliseconds(1)&&++slow>=4&&
           t.attributes>=std::chrono::milliseconds(12)){
            tried=true;
            enabled=ahead.Start();
        }
    }
    return ahead.Finish(t);
}
template<bool Logon>
inline bool CheckTree(std::filesystem::path directory,LogonTreeTiming& timing) {
    using Clock=LogonTreeTiming::Clock;
    Clock::time_point start{};
    if constexpr(Logon)start=Clock::now();
    try {
        auto expected=Root();auto text=directory.native();
        if(text.rfind(L"\\\\?\\",0)==0)directory=text.substr(4);
        if(expected.empty()||_wcsicmp(directory.c_str(),expected.c_str()))return false;
        if(!Protected(expected))return false;
        if constexpr(Logon)timing.root=Clock::now()-start;
        for(auto ancestor=expected.parent_path();!ancestor.empty();){
            if(!Protected(ancestor,true))return false;auto next=ancestor.parent_path();if(next==ancestor)break;ancestor=next;
        }
        if constexpr(Logon){
            timing.parents=Clock::now()-start-timing.root;
            return CheckLogonChildren(expected,timing);
        }else{
            for(auto const& file:std::filesystem::recursive_directory_iterator(expected)){
                if(++timing.count>8192||!Protected(file.path()))return false;
            }
            return true;
        }
    } catch(...) {return false;}
}
inline bool Tree(std::filesystem::path directory) {
    LogonTreeTiming unused{};
    return CheckTree<false>(std::move(directory),unused);
}
inline bool LogonTree(std::filesystem::path const& directory,LogonTreeTiming& timing) {
    timing={};
    auto start=LogonTreeTiming::Clock::now();
    bool result=CheckTree<true>(directory,timing);
    timing.total=LogonTreeTiming::Clock::now()-start;
    return result;
}
}
