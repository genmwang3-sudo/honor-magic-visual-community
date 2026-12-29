#pragma once
// Opt-in Win11 lab only. The view slots match the project's earlier
// VirtualDesktopShell (24d4192). They are NOT a public Windows contract.
// Never invoke desktop creation, removal, activation, pinning or animation APIs.
#include <inspectable.h>
#include <shobjidl_core.h>
#include <servprov.h>
#include <winternl.h>
#include <winrt/base.h>
#include <optional>
#include <set>
#include <string>

namespace magic::system::parking {
struct __declspec(uuid("372E1D3B-38D3-42E4-A15B-8AB2B178F513")) View : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE FocusSlot()=0;
    virtual HRESULT STDMETHODCALLTYPE SwitchSlot()=0;
    virtual HRESULT STDMETHODCALLTYPE BackSlot(void*)=0;
    virtual HRESULT STDMETHODCALLTYPE Thumbnail(HWND*)=0;
};
struct __declspec(uuid("1841C6D7-4F9D-42C0-AF41-8747538F10E5")) Views : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Slot0()=0;
    virtual HRESULT STDMETHODCALLTYPE Slot1()=0;
    virtual HRESULT STDMETHODCALLTYPE Slot2()=0;
    virtual HRESULT STDMETHODCALLTYPE ForWindow(HWND,View**)=0;
};
struct __declspec(uuid("3F07F4BE-B107-441A-AF0F-39D82529072C")) Desktop : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Visible(View*,BOOL*)=0;
    virtual HRESULT STDMETHODCALLTYPE Id(GUID*)=0;
};
struct __declspec(uuid("53F5CA0B-158F-4124-900C-057158060B27")) Manager : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Count(UINT*)=0;
    virtual HRESULT STDMETHODCALLTYPE Move(View*,Desktop*)=0;
    virtual HRESULT STDMETHODCALLTYPE Movable(View*,BOOL*)=0;
    virtual HRESULT STDMETHODCALLTYPE Current(Desktop**)=0;
    virtual HRESULT STDMETHODCALLTYPE List(IObjectArray**)=0;
};

struct Shell {
    winrt::com_ptr<::IServiceProvider> services;
    winrt::com_ptr<IVirtualDesktopManager> documented;
    winrt::com_ptr<Manager> manager;
    winrt::com_ptr<Views> views;
    winrt::com_ptr<Desktop> original,parking;
    winrt::com_ptr<View> view;
    GUID source{},destination{};
    bool validated=false,retryable=false;

    static bool Supported(){
        using Version=LONG (WINAPI*)(PRTL_OSVERSIONINFOW);
        auto version=reinterpret_cast<Version>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion"));
        RTL_OSVERSIONINFOW os{};os.dwOSVersionInfoSize=sizeof(os);
        return version&&version(&os)==0&&os.dwMajorVersion==10&&os.dwBuildNumber>=26100&&os.dwBuildNumber<27000;
    }
    bool At(HWND hwnd,GUID const &expected,bool current,bool* transient=nullptr) const{
        GUID actual{};BOOL visible=FALSE;
        bool read=documented&&SUCCEEDED(documented->GetWindowDesktopId(hwnd,&actual))&&actual!=GUID_NULL;
        if(read&&actual!=expected){if(transient)*transient=false;return false;}
        read=read&&SUCCEEDED(documented->IsWindowOnCurrentVirtualDesktop(hwnd,&visible));
        if(transient)*transient=!read;
        return read&&actual==expected&&(visible!=FALSE)==current;
    }
    bool SameDesktop(bool* transient=nullptr) const{
        winrt::com_ptr<Desktop> active;GUID id{};
        bool read=manager&&SUCCEEDED(manager->Current(active.put()))&&active&&SUCCEEDED(active->Id(&id))&&id!=GUID_NULL;
        if(transient)*transient=!read;
        return read&&id==source;
    }
    bool VerifiedView(HWND hwnd) const{
        HWND thumbnail=nullptr;BOOL allowed=FALSE;
        return view&&SUCCEEDED(view->Thumbnail(&thumbnail))&&thumbnail==hwnd&&
            SUCCEEDED(manager->Movable(view.get(),&allowed))&&allowed;
    }
    // Re-check both sides on each move. A view can have been pinned, or a
    // desktop replaced, since the original shell lookup.
    bool MovableFrom(HWND hwnd,bool fromOrigin)const{
        GUID a{},b{};BOOL here=FALSE,there=FALSE;
        return original&&parking&&VerifiedView(hwnd)&&
            SUCCEEDED(original->Id(&a))&&a==source&&SUCCEEDED(parking->Id(&b))&&b==destination&&
            SUCCEEDED(original->Visible(view.get(),&here))&&(here!=FALSE)==fromOrigin&&
            SUCCEEDED(parking->Visible(view.get(),&there))&&(there!=FALSE)!=fromOrigin;
    }
    bool Open(HWND hwnd,GUID const &target,bool observationOnly=false){
        if(!Supported()||target==GUID_NULL)return false;
        retryable=true;
        constexpr CLSID shell={0xC2F03A33,0x21F5,0x47FA,{0xB4,0xBB,0x15,0x63,0x62,0xA2,0xF2,0x39}};
        constexpr GUID service={0xC5E0CDCA,0x7B6E,0x41B2,{0x9F,0xC4,0xD9,0x39,0x75,0xCC,0x46,0x7B}};
        constexpr CLSID publicClass={0xAA509086,0x5CA9,0x4C25,{0x8F,0x95,0x58,0x9D,0x3C,0x07,0xB4,0x8A}};
        if(FAILED(CoCreateInstance(publicClass,nullptr,CLSCTX_ALL,IID_PPV_ARGS(documented.put())))||
           FAILED(documented->GetWindowDesktopId(hwnd,&source))||source==GUID_NULL)return false;
        if(source==target){retryable=false;return false;}
        if(!At(hwnd,source,true,&retryable))return false;
        retryable=true;
        if(FAILED(CoCreateInstance(shell,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(services.put())))||
           FAILED(services->QueryService(service,__uuidof(Manager),manager.put_void()))||!manager)return false;
        UINT count=0,total=0;
        winrt::com_ptr<IObjectArray> desktops;
        if(FAILED(manager->Count(&total))||total<2||total>128||
           FAILED(manager->List(desktops.put()))||!desktops||FAILED(desktops->GetCount(&count))||count!=total)return false;
        std::set<std::wstring> unique;
        for(UINT i=0;i<count;++i){
            winrt::com_ptr<Desktop> d;GUID id{};wchar_t name[40]{};
            if(FAILED(desktops->GetAt(i,__uuidof(Desktop),d.put_void()))||!d||FAILED(d->Id(&id))||
               id==GUID_NULL||!StringFromGUID2(id,name,40)||!unique.insert(name).second)return false;
            if(id==source)original=d;
            if(id==target)parking=d;
        }
        destination=target;
        if(!original||!parking||!SameDesktop(&retryable))return false;
        retryable=true;
        // The medium-integrity observer needs membership only. The authorized
        // caller independently resolves and checks the movable, unpinned view.
        if(observationOnly){validated=true;retryable=false;return true;}
        if(FAILED(services->QueryService(__uuidof(Views),__uuidof(Views),views.put_void()))||
           !views||FAILED(views->ForWindow(hwnd,view.put()))||!view)return false;
        retryable=false;
        validated=MovableFrom(hwnd,true);
        return validated; // Pinned/all-desktop windows are never displaced.
    }
};
}
