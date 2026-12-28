// Optional Windows 11 shell extension. When deployed with a signed identity,
// the DLL is stored in <protected root>/MagicExplorer/<identity version>.
// GetState is a local gate only. Never consult the receiver on Explorer's UI thread.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <atomic>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include "interconnect-explorer.h"
extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {
constexpr CLSID Send={0x9ee825cd,0x794d,0x490a,{0x99,0x59,0xc9,0x79,0x59,0xcb,0xf1,0x0f}};
constexpr CLSID Settings={0x87459df1,0x040f,0x4f96,{0x8f,0x74,0xd2,0x43,0x26,0xb3,0xca,0x3c}};
std::atomic<long> objects{0};
bool Enabled(){
    HANDLE signal=OpenEventW(SYNCHRONIZE,FALSE,L"Local\\MagicCommunity.Interconnect.Explorer.v1");
    if(!signal)return false;
    bool enabled=WaitForSingleObject(signal,0)==WAIT_OBJECT_0;
    CloseHandle(signal);
    return enabled;
}
HRESULT Launch(bool send,IShellItemArray* items){
    wchar_t module[32768]{};
    DWORD len=GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase),module,32768);
    if(!len||len>=32768)return E_FAIL;
    auto folder=std::filesystem::path(module).parent_path();
    if(folder.parent_path().filename()!=L"MagicExplorer")return E_ACCESSDENIED;
    folder=folder.parent_path().parent_path();
    auto entry=(folder/L"MagicNativeEntry.exe").wstring();
    std::wstring args=L"\""+entry+L"\" --interconnect-explorer ";
    if(!send)args+=L"settings";
    else{
        DWORD count=0;
        if(!items||FAILED(items->GetCount(&count))||count!=1)return E_INVALIDARG;
        IShellItem* item=nullptr;
        HRESULT hr=items->GetItemAt(0,&item);
        if(FAILED(hr)||!item)return FAILED(hr)?hr:E_INVALIDARG;
        PWSTR path=nullptr;
        hr=item->GetDisplayName(SIGDN_FILESYSPATH,&path);
        item->Release();
        if(FAILED(hr))return hr;
        std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> owned(path,CoTaskMemFree);
        if(!path||!magic::explorer::FileArgument(path))return E_INVALIDARG;
        args+=L"file \"";args+=path;args+=L"\"";
    }
    // Shell items can take time to resolve. Re-check consent before handoff.
    if(!Enabled())return E_ACCESSDENIED;
    STARTUPINFOW start{};start.cb=sizeof(start);PROCESS_INFORMATION child{};
    if(!CreateProcessW(entry.c_str(),args.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,
        folder.c_str(),&start,&child))return HRESULT_FROM_WIN32(GetLastError());
    CloseHandle(child.hThread);CloseHandle(child.hProcess);return S_OK;
}
#ifdef MAGIC_EXPLORER_IDENTITY
}
// The sparse identity belongs to this hidden application only. Activation
// never accepts a file/device argument or starts another desktop instance.
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    try{return Enabled()&&SUCCEEDED(Launch(false,nullptr))?0:1;}catch(...){return 1;}
}
#else
template<class Base> class Ref : public Base {
    std::atomic<ULONG> refs{1};
protected:
    Ref(){++objects;}
    virtual ~Ref(){--objects;}
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid,void** result) override {
        if(!result)return E_POINTER;
        *result=nullptr;
        if(riid!=IID_IUnknown&&riid!=__uuidof(Base))return E_NOINTERFACE;
        *result=static_cast<Base*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release() override{auto n=--refs;if(!n)delete this;return n;}
};
class Command final : public Ref<IExplorerCommand> {
    bool send;
public:
    explicit Command(bool file):send(file){}
    HRESULT STDMETHODCALLTYPE GetTitle(IShellItemArray*,LPWSTR* title) override{
        return title?SHStrDupW(send?L"互联 · 发送到设备":L"互联设置",title):E_POINTER;
    }
    HRESULT STDMETHODCALLTYPE GetIcon(IShellItemArray*,LPWSTR* icon) override{if(icon)*icon=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetToolTip(IShellItemArray*,LPWSTR* tip) override{if(tip)*tip=nullptr;return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetCanonicalName(GUID* id) override{if(!id)return E_POINTER;*id=send?Send:Settings;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetState(IShellItemArray* items,BOOL,EXPCMDSTATE* state) override{
        if(!state)return E_POINTER;
        DWORD count=0;
        *state=Enabled()&&(!send||(items&&SUCCEEDED(items->GetCount(&count))&&count==1))?ECS_ENABLED:ECS_HIDDEN;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Invoke(IShellItemArray* items,IBindCtx*) override{
        if(!Enabled())return E_ACCESSDENIED;
        try{return Launch(send,items);}catch(...){return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE GetFlags(EXPCMDFLAGS* flags) override{if(!flags)return E_POINTER;*flags=ECF_DEFAULT;return S_OK;}
    HRESULT STDMETHODCALLTYPE EnumSubCommands(IEnumExplorerCommand** out) override{if(out)*out=nullptr;return E_NOTIMPL;}
};
class Factory final : public Ref<IClassFactory>{
    bool send;
public:
    explicit Factory(bool file):send(file){}
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer,REFIID iid,void** result) override{
        if(!result)return E_POINTER;
        *result=nullptr;
        if(outer)return CLASS_E_NOAGGREGATION;
        auto instance=new(std::nothrow) Command(send);
        if(!instance)return E_OUTOFMEMORY;
        auto hr=instance->QueryInterface(iid,result);instance->Release();return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override{objects+=lock?1:-1;return S_OK;}
};
}
#pragma comment(linker, "/export:DllCanUnloadNow,PRIVATE")
#pragma comment(linker, "/export:DllGetClassObject,PRIVATE")
STDAPI DllCanUnloadNow(){return objects==0?S_OK:S_FALSE;}
STDAPI DllGetClassObject(REFCLSID id,REFIID iid,void** result){
    if(!result)return E_POINTER;
    *result=nullptr;
    if(id!=Send&&id!=Settings)return CLASS_E_CLASSNOTAVAILABLE;
    auto factory=new(std::nothrow) Factory(id==Send);
    if(!factory)return E_OUTOFMEMORY;
    auto hr=factory->QueryInterface(iid,result);factory->Release();return hr;
}
#endif
