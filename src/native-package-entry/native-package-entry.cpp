#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <appmodel.h>
#include <shellapi.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.ApplicationModel.h>
#include <fstream>
#include <filesystem>
#include <string>
#include <string_view>
#include "../shared/trusted-win32-install.h"
#include "../shared/startup-readiness.h"
#include "startup-profile.h"
#include "interconnect-explorer.h"
#include "entry-timing.h"
static EntryTiming entryTiming;
static bool startupReceiptEnabled=false,startupScheduled=false;
static ULONGLONG startupEntryTick=GetTickCount64(),startupShellWaitMs=0;
static void StartupReceipt(char const *stage,DWORD code=0,ULONGLONG waitMs=0) noexcept {
    if(!startupReceiptEnabled)return;
    try{
        PWSTR local=nullptr;if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return;
        auto path=std::filesystem::path(local)/L"MagicCommunity/Deployment/startup-last.json";CoTaskMemFree(local);
        FILETIME time{};GetSystemTimeAsFileTime(&time);ULARGE_INTEGER stamp{};stamp.LowPart=time.dwLowDateTime;stamp.HighPart=time.dwHighDateTime;
        std::string text="{\"protocol\":\"Magic.StartupReceipt/1\",\"atFileTime\":\""+std::to_string(stamp.QuadPart)+"\",\"stage\":\""+stage+"\",\"trigger\":\""+(startupScheduled?"task":"run")+"\",\"code\":"+std::to_string(code)+",\"waitMs\":"+std::to_string(waitMs)+",\"shellWaitMs\":"+std::to_string(startupShellWaitMs)+entryTiming.Fields(GetTickCount64()-startupEntryTick)+"}";
        HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file==INVALID_HANDLE_VALUE)return;BY_HANDLE_FILE_INFORMATION info{};
        if(GetFileInformationByHandle(file,&info)&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)){LARGE_INTEGER zero{};if(SetFilePointerEx(file,zero,nullptr,FILE_BEGIN)&&SetEndOfFile(file)){DWORD written=0;WriteFile(file,text.data(),static_cast<DWORD>(text.size()),&written,nullptr);}}
        CloseHandle(file);
    }catch(...){}
}
bool InstallationInProgress(){
    SetLastError(0);HANDLE handle=OpenMutexW(SYNCHRONIZE,FALSE,L"Global\\MagicCommunity.Desktop.Maintenance");
    if(handle){CloseHandle(handle);return true;}
    return GetLastError()==ERROR_ACCESS_DENIED;
}
static bool ReadLogonOptIn(){
    PWSTR local=nullptr;if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return false;
    auto path=std::filesystem::path(local)/L"MagicCommunity/Deployment/installation.json";CoTaskMemFree(local);
    try{
        std::ifstream input(path,std::ios::binary);if(!input)return false;
        std::string data(16385,'\0');input.read(data.data(),static_cast<std::streamsize>(data.size()));data.resize(static_cast<size_t>(input.gcount()));
        // Only the selected trigger may publish a receipt. The later Run
        // entry must not overwrite the scheduled launch measurement.
        startupReceiptEnabled=MagicStartupRequested(data,startupScheduled);
        return startupReceiptEnabled;
    }catch(...){StartupReceipt("profile-unreadable",ERROR_INVALID_DATA);return false;}
}
struct InstalledActivity {
    HANDLE handle=nullptr;
    InstalledActivity(){PSECURITY_DESCRIPTOR sd=nullptr;
        if(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x00100001;;;WD)",SDDL_REVISION_1,&sd,nullptr)){
            SECURITY_ATTRIBUTES sa{sizeof(sa),sd,FALSE};handle=CreateMutexW(&sa,FALSE,L"Global\\MagicCommunity.Desktop.Active");LocalFree(sd);
            if(!handle)handle=OpenMutexW(SYNCHRONIZE,FALSE,L"Global\\MagicCommunity.Desktop.Active");
        }
    }
    ~InstalledActivity(){if(handle)CloseHandle(handle);}
};
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR arguments,int){
    try{
        if(InstallationInProgress())return ERROR_INSTALL_ALREADY_RUNNING;
        UINT32 n=0;auto identity=GetCurrentPackageFamilyName(&n,nullptr);bool unpackaged=identity==APPMODEL_ERROR_NO_PACKAGE;
        if(!unpackaged){if(identity!=ERROR_INSUFFICIENT_BUFFER||n>512)return 3;std::wstring family(n,L'\0');if(GetCurrentPackageFamilyName(&n,family.data())||family.rfind(L"MagicCommunity.Native_",0)!=0)return 3;}
        int setupArgc=0;auto setupArgv=CommandLineToArgvW(GetCommandLineW(),&setupArgc);
        std::wstring startup,explorerFile;
        bool explorer=false;
        bool logon=false,configure=false,migrateStartup=false;
        if(setupArgv){
            if(setupArgc>1&&std::wstring_view(setupArgv[1])==L"--interconnect-explorer"){
                explorer=unpackaged&&magic::explorer::Arguments(setupArgc,setupArgv,explorerFile);
                if(!explorer){LocalFree(setupArgv);return ERROR_INVALID_PARAMETER;}
            }
            if(setupArgc==3&&std::wstring(setupArgv[1])==L"--configure-startup")startup=setupArgv[2];
            for(int i=1;i<setupArgc;i++)if(std::wstring_view(setupArgv[i])==L"--logon")logon=true;
            for(int i=1;i<setupArgc;i++){
                std::wstring_view arg(setupArgv[i]);
                if(arg==L"--configure")configure=true;
                if(arg==L"--scheduled-logon")startupScheduled=true;
                if(arg==L"--migrate-startup-task")migrateStartup=true;
            }
            LocalFree(setupArgv);
        }
        if((startupScheduled&&(!unpackaged||!logon))||(migrateStartup&&(!unpackaged||logon||configure)))return ERROR_INVALID_PARAMETER;
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        wchar_t buffer[32768]{};DWORD length=GetModuleFileNameW(nullptr,buffer,32768);if(!length||length>=32768)return 3;auto directory=std::filesystem::path(std::wstring(buffer,length)).parent_path();
        if(unpackaged){
            if(logon)entryTiming.Mark(EntryTiming::dispatch);
            auto gate=MagicCheckStartup(logon,[]{
                bool requested=ReadLogonOptIn();
                entryTiming.Mark(EntryTiming::optIn);
                return requested;
            },[&]{
                if(!logon)return magic::installed::Tree(directory);
                bool trusted=magic::installed::LogonTree(directory,entryTiming.checks);
                entryTiming.Mark(EntryTiming::tree);
                return trusted;
            });
            if(gate==MagicStartupGate::Skipped)return 0;
            if(gate==MagicStartupGate::InvalidInstallation){
                if(logon)StartupReceipt("invalid-installation",ERROR_ACCESS_DENIED);
                else if(!migrateStartup)MessageBoxW(nullptr,L"安装位置或文件权限不正确。请重新运行完整安装包；不要直接运行解压后的程序。",L"Magic 视界社区版",MB_OK|MB_ICONERROR);
                return 3;
            }
        }
        std::ifstream file(directory/L"native-launch.json",std::ios::binary);std::string text((std::istreambuf_iterator<char>(file)),{});if(text.empty()||text.size()>8192)return 3;
        auto document=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(text));bool installed=document.GetNamedNumber(L"schemaVersion",1)==2 && document.GetNamedString(L"dataRootMode",L"")==L"per-user";
        if(explorer)return installed?magic::explorer::Invoke(directory,explorerFile):ERROR_INVALID_PARAMETER;
        if(installed&&!startup.empty()){
            if(unpackaged)return 3; // Unpackaged startup is an opt-in profile flag.
            auto task=winrt::Windows::ApplicationModel::StartupTask::GetAsync(L"MagicCommunityStartup").get();
            if(startup==L"disable"){task.Disable();return 0;}
            if(startup!=L"enable")return 3;
            return task.RequestEnableAsync().get()==winrt::Windows::ApplicationModel::StartupTaskState::Enabled?0:4;
        }
        auto root=std::wstring(document.GetNamedString(L"root",L""));
        if(migrateStartup&&!installed)return ERROR_INVALID_PARAMETER;
        if(installed){
            if(unpackaged&&logon){
                entryTiming.Mark(EntryTiming::launchConfig);
                std::filesystem::path dataVolume;
                PWSTR local=nullptr;if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return 0;
                auto registration=std::filesystem::path(local)/L"MagicCommunity/Deployment/installation.json";CoTaskMemFree(local);
                try{std::ifstream input(registration);std::string data(16385,'\0');input.read(data.data(),static_cast<std::streamsize>(data.size()));data.resize(static_cast<size_t>(input.gcount()));
                    if(data.size()>16384){StartupReceipt("profile-too-large",ERROR_INVALID_DATA);return 0;}
                    if(data.empty()){StartupReceipt("profile-unreadable",ERROR_INVALID_DATA);return 0;}
                    // Fresh read after Tree. Use this second parse for both authorization and volume.
                    if(data.starts_with("\xef\xbb\xbf"))data.erase(0,3);
                    auto profile=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(data));
                    if(!MagicProfileRequested(profile,startupScheduled))return 0;
                    dataVolume=std::filesystem::path(std::wstring(profile.GetNamedString(L"dataRoot",L""))).root_path();
                    auto volume=dataVolume.native();if(volume.size()!=3||!iswalpha(volume[0])||volume[1]!=L':'||volume[2]!=L'\\'){StartupReceipt("profile-unreadable",ERROR_INVALID_DATA);return 0;}
                }catch(...){StartupReceipt("profile-unreadable",ERROR_INVALID_DATA);return 0;}
                entryTiming.Mark(EntryTiming::confirmProfile);
                auto start=GetTickCount64();StartupReceipt("waiting-for-shell");
                entryTiming.Mark(EntryTiming::waitingReceipt);
                auto shellReady=[]{HWND desktop=GetShellWindow(),taskbar=FindWindowW(L"Shell_TrayWnd",nullptr);DWORD shellPid=0,barPid=0;if(!desktop||!taskbar)return false;GetWindowThreadProcessId(desktop,&shellPid);GetWindowThreadProcessId(taskbar,&barPid);return shellPid!=0&&shellPid==barPid;};
                bool ready=magic::startup::WaitForShell([&]{auto type=GetDriveTypeW(dataVolume.c_str());return shellReady()&&(type==DRIVE_REMOTE||GetFileAttributesW(dataVolume.c_str())!=INVALID_FILE_ATTRIBUTES);},[]{return GetTickCount64();},[](unsigned delay){Sleep(delay);});
                startupShellWaitMs=GetTickCount64()-start;
                entryTiming.Mark(EntryTiming::shellProbe);
                if(!ready){bool shell=shellReady();StartupReceipt(shell?"data-volume-not-ready":"shell-not-ready",shell?ERROR_NOT_READY:WAIT_TIMEOUT,startupShellWaitMs);return WAIT_TIMEOUT;}
                StartupReceipt("shell-ready",0,startupShellWaitMs);
                entryTiming.Mark(EntryTiming::readyReceipt);
            }
            if(unpackaged){
                UINT32 count=0,size=0;auto status=GetPackagesByPackageFamily(L"MagicCommunity.Native_x52pfh0dth434",&count,nullptr,&size,nullptr);
                if(logon)entryTiming.Mark(EntryTiming::msix);
                if((status==ERROR_INSUFFICIENT_BUFFER||status==ERROR_SUCCESS)&&count){if(!logon&&!migrateStartup)MessageBoxW(nullptr,L"当前账户仍安装着旧 MSIX 版。请先退出并从 Windows 设置卸载旧版，保留用户数据，再打开此版本。",L"Magic 视界社区版",MB_OK|MB_ICONINFORMATION);return 4;}
            }
            InstalledActivity activity;if(!activity.handle)return 3;
            auto executable=(directory/L"MagicCommunity.exe").wstring();
            auto command=L"\""+executable+L"\" --installed-desktop --desktop";
            if(logon)command+=L" --logon";
            if(startupScheduled)command+=L" --scheduled-logon";
            if(configure)command+=L" --configure-installation";
            if(migrateStartup)command+=L" --migrate-startup-task";
            SetEnvironmentVariableW(L"DOTNET_ROOT",(directory/L"dotnet").c_str());SetEnvironmentVariableW(L"DOTNET_ROOT_X64",(directory/L"dotnet").c_str());
            STARTUPINFOW start{sizeof(start)};PROCESS_INFORMATION child{};
            if(startupReceiptEnabled)entryTiming.Mark(EntryTiming::prepareProcess);
            BOOL launched=CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,directory.c_str(),&start,&child);
            auto error=launched?ERROR_SUCCESS:GetLastError();
            if(startupReceiptEnabled)entryTiming.Mark(EntryTiming::createProcess);
            if(!launched){StartupReceipt("launch-failed",error);return 3;}
            if(startupReceiptEnabled){
                FILETIME now{};GetSystemTimeAsFileTime(&now);
                ULARGE_INTEGER stamp{};stamp.LowPart=now.dwLowDateTime;stamp.HighPart=now.dwHighDateTime;
                entryTiming.Started(GetTickCount64()-startupEntryTick,stamp.QuadPart);
            }
            StartupReceipt("application-started");
            CloseHandle(child.hThread);WaitForSingleObject(child.hProcess,INFINITE);DWORD result=3;GetExitCodeProcess(child.hProcess,&result);CloseHandle(child.hProcess);StartupReceipt("application-exited",result);return int(result);
        }
        if(root.size()<3||root[1]!=L':'||root[2]!=L'\\'||root.find(L'\"')!=root.npos)return 3;
        std::ifstream head(std::filesystem::path(root)/L".git"/L"HEAD");std::string branch;std::getline(head,branch);if(!branch.empty()&&branch.back()=='\r')branch.pop_back();if(branch!="ref: refs/heads/main")return 3;
        int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);bool probe=false;
        if(argv){for(int i=1;i<argc;i++)if(std::wstring(argv[i])==L"--identity-probe")probe=true;LocalFree(argv);}
        // Packaged activation may append server arguments or omit launch arguments.
        // Never enter a legacy desktop when the independent selection is absent.
        try{std::ifstream selected(std::filesystem::path(root)/L"runtime"/L"system"/L"selection.json",std::ios::binary);std::string selectionText((std::istreambuf_iterator<char>(selected)),{});if(selectionText.size()>8192)return 3;auto selection=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(selectionText));if(selection.GetNamedString(L"protocol",L"")!=L"Magic.System.Native/1"||!selection.GetNamedBoolean(L"enabled",false))probe=true;}catch(...){probe=true;}
        std::wstring executable=(directory/(probe?L"MagicSystemNative.exe":L"MagicCommunity.exe")).wstring();
        auto report=std::wstring(document.GetNamedString(L"probeReport",L""));if(probe&&(report.empty()||report.find(L'\"')!=report.npos))return 3;
        std::wstring command=L"\""+executable+(probe?L"\" --identity-probe \""+report+L"\"":L"\" --root \""+root+L"\" --desktop");
        SetEnvironmentVariableW(L"DOTNET_ROOT",(directory/L"dotnet").c_str());SetEnvironmentVariableW(L"DOTNET_ROOT_X64",(directory/L"dotnet").c_str());SetEnvironmentVariableW(L"DOTNET_CLI_TELEMETRY_OPTOUT",L"1");
        STARTUPINFOW start{sizeof(start)};PROCESS_INFORMATION child{};
        if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,probe?CREATE_NO_WINDOW:0,nullptr,directory.c_str(),&start,&child))return 3;CloseHandle(child.hThread);WaitForSingleObject(child.hProcess,INFINITE);DWORD result=3;GetExitCodeProcess(child.hProcess,&result);CloseHandle(child.hProcess);return int(result);
    }catch(...){StartupReceipt("entry-failed",ERROR_GEN_FAILURE);return 3;}
}
