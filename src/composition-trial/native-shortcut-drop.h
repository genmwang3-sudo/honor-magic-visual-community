#pragma once
// One event-driven OLE shortcut session. The caller owns hit testing, model
// authorization and the gesture. No clipboard, input, activation or polling.
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winrt/base.h>
#include <filesystem>
#include <string>
#include <vector>
#include <optional>
#include <utility>
#include <cstring>
#include <cwchar>

namespace NativeShortcutDrop {
using winrt::com_ptr;
constexpr DWORD Effects=DROPEFFECT_COPY|DROPEFFECT_MOVE|DROPEFFECT_LINK;
constexpr size_t MaximumShortcutBytes=2*1024*1024;
struct Result {
    HRESULT status=S_FALSE;
    DWORD effect=DROPEFFECT_NONE,logicalEffect=DROPEFFECT_NONE;
    bool descriptionFromShell=false;
    DROPDESCRIPTION description{DROPIMAGE_INVALID,{},{}};
};
struct FileStamp {
    DWORD volume=0,attributes=0;
    unsigned long long index=0,size=0,created=0,written=0,changed=0;
    bool operator==(FileStamp const &)const=default;
};
struct Handle {
    HANDLE value=INVALID_HANDLE_VALUE;
    Handle()=default;explicit Handle(HANDLE h):value(h){}
    ~Handle(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    Handle(Handle const &)=delete;Handle &operator=(Handle const &)=delete;
};
inline unsigned long long Ticks(FILETIME time){return (static_cast<unsigned long long>(time.dwHighDateTime)<<32)|time.dwLowDateTime;}
inline HRESULT LastError(){auto code=GetLastError();return HRESULT_FROM_WIN32(code?code:ERROR_INVALID_DATA);}
inline DWORD SingleEffect(DWORD effect,DWORD allowed){
    effect&=Effects;
    return effect&&(effect&(effect-1))==0&&(effect&allowed)==effect?effect:DROPEFFECT_NONE;
}
// The Windows executable-shortcut handler returns COPY|LINK during hover.
// Preserve this non-destructive result; never infer a move from an ambiguous mask.
inline DWORD NegotiatedEffect(DWORD effect,DWORD allowed){
    effect&=Effects&allowed;
    return (effect&DROPEFFECT_MOVE)&&effect!=DROPEFFECT_MOVE?DROPEFFECT_NONE:effect;
}
inline HRESULT Normalize(std::wstring const &path,std::wstring &normalized){
    try{
        if(path.empty()||path.size()>32767||path.find(L'\0')!=std::wstring::npos||!std::filesystem::path(path).is_absolute()||
            CompareStringOrdinal(std::filesystem::path(path).extension().c_str(),-1,L".lnk",-1,TRUE)!=CSTR_EQUAL)return E_INVALIDARG;
        DWORD size=GetFullPathNameW(path.c_str(),0,nullptr,nullptr);if(!size||size>32768)return LastError();
        std::wstring text(size,L'\0');DWORD count=GetFullPathNameW(path.c_str(),size,text.data(),nullptr);
        if(!count||count>=size)return LastError();text.resize(count);normalized=std::move(text);return S_OK;
    }catch(...){return E_INVALIDARG;}
}
inline HRESULT ReadFileIdentity(std::wstring const &path,FileStamp &stamp,std::vector<unsigned char> &bytes){
    Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(file.value==INVALID_HANDLE_VALUE)return LastError();
    auto identify=[&](FileStamp &value)->HRESULT{
        BY_HANDLE_FILE_INFORMATION info{};FILE_BASIC_INFO basic{};
        if(!GetFileInformationByHandle(file.value,&info)||!GetFileInformationByHandleEx(file.value,FileBasicInfo,&basic,sizeof(basic)))return LastError();
        if(GetFileType(file.value)!=FILE_TYPE_DISK||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
        value={info.dwVolumeSerialNumber,info.dwFileAttributes,(static_cast<unsigned long long>(info.nFileIndexHigh)<<32)|info.nFileIndexLow,
            (static_cast<unsigned long long>(info.nFileSizeHigh)<<32)|info.nFileSizeLow,Ticks(info.ftCreationTime),Ticks(info.ftLastWriteTime),static_cast<unsigned long long>(basic.ChangeTime.QuadPart)};
        if(!value.index||!value.size||value.size>MaximumShortcutBytes)return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
        return S_OK;
    };
    HRESULT hr=identify(stamp);if(FAILED(hr))return hr;
    bytes.resize(static_cast<size_t>(stamp.size));size_t offset=0;
    while(offset<bytes.size()){
        DWORD got=0;if(!ReadFile(file.value,bytes.data()+offset,static_cast<DWORD>(bytes.size()-offset),&got,nullptr))return LastError();
        if(!got)return HRESULT_FROM_WIN32(ERROR_HANDLE_EOF);offset+=got;
    }
    FileStamp after{};hr=identify(after);if(FAILED(hr))return hr;
    return stamp==after?S_OK:HRESULT_FROM_WIN32(ERROR_FILE_INVALID);
}
using BindTarget=HRESULT(*)(std::wstring const &,HWND,IDropTarget **);
enum class Scope {Shortcut,FileSystem};
inline HRESULT ReadTargetIdentity(std::wstring const &path,FileStamp &stamp){
    Handle file(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(file.value==INVALID_HANDLE_VALUE)return LastError();BY_HANDLE_FILE_INFORMATION info{};FILE_BASIC_INFO basic{};
    if(GetFileType(file.value)!=FILE_TYPE_DISK||!GetFileInformationByHandle(file.value,&info)||!GetFileInformationByHandleEx(file.value,FileBasicInfo,&basic,sizeof(basic)))return LastError();
    stamp={info.dwVolumeSerialNumber,info.dwFileAttributes,(static_cast<unsigned long long>(info.nFileIndexHigh)<<32)|info.nFileIndexLow,
        (static_cast<unsigned long long>(info.nFileSizeHigh)<<32)|info.nFileSizeLow,Ticks(info.ftCreationTime),Ticks(info.ftLastWriteTime),static_cast<unsigned long long>(basic.ChangeTime.QuadPart)};
    return stamp.index?S_OK:HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
}
inline HRESULT BindShellTarget(std::wstring const &path,HWND owner,IDropTarget **result){
    if(!result)return E_POINTER;*result=nullptr;
    PIDLIST_ABSOLUTE absolute=nullptr;HRESULT hr=SHParseDisplayName(path.c_str(),nullptr,&absolute,0,nullptr);if(FAILED(hr))return hr;
    com_ptr<IShellFolder> parent;PCUITEMID_CHILD child=nullptr;
    hr=SHBindToParent(absolute,IID_PPV_ARGS(parent.put()),&child);
    if(SUCCEEDED(hr))hr=parent->GetUIObjectOf(owner,1,&child,IID_IDropTarget,nullptr,reinterpret_cast<void**>(result));
    CoTaskMemFree(absolute);return hr;
}
inline CLIPFORMAT Format(wchar_t const *name){return static_cast<CLIPFORMAT>(RegisterClipboardFormatW(name));}
inline std::optional<DWORD> ReadEffect(IDataObject *data,wchar_t const *name){
    if(!data)return {};FORMATETC f{Format(name),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};STGMEDIUM medium{};
    if(FAILED(data->GetData(&f,&medium)))return {};
    std::optional<DWORD> result;
    if(medium.tymed==TYMED_HGLOBAL&&medium.hGlobal&&GlobalSize(medium.hGlobal)>=sizeof(DWORD)&&GlobalSize(medium.hGlobal)<=4096){
        if(auto p=GlobalLock(medium.hGlobal)){DWORD value=0;std::memcpy(&value,p,sizeof(value));GlobalUnlock(medium.hGlobal);result=value;}
    }
    ReleaseStgMedium(&medium);return result;
}
inline bool ReadDescription(IDataObject *data,DROPDESCRIPTION &result){
    if(!data)return false;FORMATETC f{Format(L"DropDescription"),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};STGMEDIUM medium{};
    if(FAILED(data->GetData(&f,&medium)))return false;
    bool valid=false;
    if(medium.tymed==TYMED_HGLOBAL&&medium.hGlobal&&GlobalSize(medium.hGlobal)>=sizeof(result)&&GlobalSize(medium.hGlobal)<=4096){
        if(auto p=GlobalLock(medium.hGlobal)){
            DROPDESCRIPTION value{};std::memcpy(&value,p,sizeof(value));GlobalUnlock(medium.hGlobal);
            auto type=static_cast<int>(value.type);
            if(type>=static_cast<int>(DROPIMAGE_NONE)&&type<=static_cast<int>(DROPIMAGE_LABEL)&&
                std::wmemchr(value.szMessage,L'\0',MAX_PATH)&&std::wmemchr(value.szInsert,L'\0',MAX_PATH)&&value.szMessage[0]){result=value;valid=true;}
        }
    }
    ReleaseStgMedium(&medium);return valid;
}
inline Result MakeResult(HRESULT status,DWORD effect,DWORD allowed,std::wstring const &label,IDataObject *data=nullptr){
    Result value;value.status=status;value.effect=NegotiatedEffect(effect,allowed);
    value.logicalEffect=SingleEffect(ReadEffect(data,L"Logical Performed DropEffect").value_or(0),allowed);
    value.descriptionFromShell=ReadDescription(data,value.description);
    if(!value.descriptionFromShell){
        value.description.type=value.effect==DROPEFFECT_COPY?DROPIMAGE_COPY:value.effect==DROPEFFECT_MOVE?DROPIMAGE_MOVE:value.effect==DROPEFFECT_LINK?DROPIMAGE_LINK:value.effect?DROPIMAGE_LABEL:DROPIMAGE_NONE;
        auto message=value.effect==DROPEFFECT_COPY?L"复制到 %1":value.effect==DROPEFFECT_MOVE?L"移动到 %1":value.effect?L"交给 %1":L"无法放到 %1";
        wcsncpy_s(value.description.szMessage,message,_TRUNCATE);wcsncpy_s(value.description.szInsert,label.c_str(),_TRUNCATE);
    }
    return value;
}
class Session {
    BindTarget bind_;
    Scope scope_;
    com_ptr<IDropTarget> target_;
    com_ptr<IDataObject> data_;
    com_ptr<IUnknown> identity_;
    std::wstring path_,label_;
    FileStamp stamp_{};
    std::vector<unsigned char> bytes_;
    DWORD allowed_=0,current_=0,lastModifiers_=0;
    unsigned long long generation_=0;
    bool entered_=false,leaving_=false;
    Result Make(HRESULT status,DWORD effect,IDataObject *data=nullptr)const{return MakeResult(status,effect,allowed_,label_,data);}
    HRESULT ReadTarget(FileStamp &stamp,std::vector<unsigned char> &bytes)const{
        // Shortcut bytes remain protected; ordinary executables/directories
        // use metadata only and are never read in full or re-read in DragOver.
        if(scope_==Scope::Shortcut)return ReadFileIdentity(path_,stamp,bytes);
        auto hr=ReadTargetIdentity(path_,stamp);if(FAILED(hr))return hr;
        // A real directory may itself be named *.lnk. Only shortcut files use
        // the bounded byte check; their extension never changes directory semantics.
        if(!(stamp.attributes&FILE_ATTRIBUTE_DIRECTORY)&&_wcsicmp(std::filesystem::path(path_).extension().c_str(),L".lnk")==0)return ReadFileIdentity(path_,stamp,bytes);
        return S_OK;
    }
    HRESULT Revalidate()const{
        FileStamp now{};std::vector<unsigned char> bytes;HRESULT hr=ReadTarget(now,bytes);
        return FAILED(hr)?hr:now==stamp_&&bytes==bytes_?S_OK:HRESULT_FROM_WIN32(ERROR_FILE_INVALID);
    }
  public:
    explicit Session(BindTarget bind=BindShellTarget,Scope scope=Scope::Shortcut):bind_(bind?bind:BindShellTarget),scope_(scope){}
    ~Session(){Leave();}
    Session(Session const &)=delete;Session &operator=(Session const &)=delete;
    bool Active()const{return entered_&&target_&&data_;}
    std::wstring const &Path()const{return path_;}
    DWORD Allowed()const{return allowed_;}
    DWORD CurrentEffect()const{return current_;}
    bool IsDirectory()const{return (stamp_.attributes&FILE_ATTRIBUTE_DIRECTORY)!=0;}
    bool IsOrdinaryDirectory()const{return (stamp_.attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))==FILE_ATTRIBUTE_DIRECTORY;}
    Result Verify(IDataObject *data,DWORD keys)const{
        if(!Active())return Make(E_UNEXPECTED,0);com_ptr<IUnknown> identity;HRESULT hr=data?data->QueryInterface(IID_PPV_ARGS(identity.put())):E_INVALIDARG;
        if(FAILED(hr)||identity.get()!=identity_.get()||(keys&(MK_CONTROL|MK_SHIFT|MK_ALT))!=lastModifiers_)return Make(E_ABORT,0);
        hr=Revalidate();return Make(hr,SUCCEEDED(hr)?current_:0);
    }
    Result Enter(std::wstring const &verifiedShortcut,IDataObject *data,DWORD offered,DWORD keys,POINTL point,HWND owner=nullptr){
        if(leaving_)return Make(E_PENDING,0);Leave();auto generation=generation_;HRESULT hr;
        if(scope_==Scope::Shortcut)hr=Normalize(verifiedShortcut,path_);
        else {try{if(verifiedShortcut.empty()||verifiedShortcut.size()>32767||verifiedShortcut.find(L'\0')!=std::wstring::npos||!std::filesystem::path(verifiedShortcut).is_absolute())return Make(E_INVALIDARG,0);path_=std::filesystem::path(verifiedShortcut).lexically_normal().wstring();hr=S_OK;}catch(...){hr=E_INVALIDARG;}}
        if(FAILED(hr))return Make(hr,0);
        label_=std::filesystem::path(path_).stem().wstring();allowed_=offered&Effects;
        if(!data||!allowed_)return Make(E_INVALIDARG,0);
        hr=ReadTarget(stamp_,bytes_);if(FAILED(hr)){auto result=Make(hr,0);Leave();return result;}
        com_ptr<IDropTarget> target;hr=bind_(path_,owner,target.put());
        if(generation_!=generation)return Make(E_ABORT,0);
        if(FAILED(hr)||!target){auto result=Make(FAILED(hr)?hr:E_NOINTERFACE,0);Leave();return result;}
        com_ptr<IDataObject> original;original.copy_from(data);com_ptr<IUnknown> identity;hr=original->QueryInterface(IID_PPV_ARGS(identity.put()));
        if(generation_!=generation)return Make(E_ABORT,0);
        if(FAILED(hr)){auto result=Make(hr,0);Leave();return result;}
        target_=target;data_=original;identity_=identity;
        DWORD effect=allowed_;hr=target->DragEnter(original.get(),keys,point,&effect);
        if(generation_!=generation){if(SUCCEEDED(hr))target->DragLeave();return Make(E_ABORT,0);}
        if(FAILED(hr)){auto result=Make(hr,0);Leave();return result;}
        entered_=true;lastModifiers_=keys&(MK_CONTROL|MK_SHIFT|MK_ALT);current_=NegotiatedEffect(effect,allowed_);return Make(hr,current_,original.get());
    }
    Result Over(DWORD keys,POINTL point){
        if(!Active())return Make(E_UNEXPECTED,0);
        // OLE can call this at mouse sampling rates. No file access or binding here.
        auto target=target_;auto original=data_;auto generation=generation_;
        DWORD effect=allowed_;HRESULT hr=target->DragOver(keys,point,&effect);
        if(generation_!=generation||!Active())return Make(E_ABORT,0);
        if(FAILED(hr)){auto result=Make(hr,0);Leave();return result;}
        lastModifiers_=keys&(MK_CONTROL|MK_SHIFT|MK_ALT);current_=NegotiatedEffect(effect,allowed_);return Make(hr,current_,original.get());
    }
    Result Complete(IDataObject *data,DWORD keys,POINTL point){
        if(!Active())return Make(E_UNEXPECTED,0);
        com_ptr<IUnknown> identity;HRESULT hr=data?data->QueryInterface(IID_PPV_ARGS(identity.put())):E_INVALIDARG;
        if(FAILED(hr)||identity.get()!=identity_.get()){auto result=Make(E_INVALIDARG,0);Leave();return result;}
        // Do not synthesize a release-time DragOver with no button pressed. OLE
        // delivers key changes before Drop; a stale preview fails closed.
        if((keys&(MK_CONTROL|MK_SHIFT|MK_ALT))!=lastModifiers_){auto result=Make(E_ABORT,0);Leave();return result;}
        if(!current_){auto result=Make(S_FALSE,0);Leave();return result;}
        hr=Revalidate();if(FAILED(hr)){auto result=Make(hr,0);Leave();return result;}
        auto target=target_;auto original=data_;auto label=label_;DWORD allowed=allowed_,effect=allowed_;
        entered_=false;hr=target->Drop(original.get(),keys,point,&effect);
        // The handler can pump messages and close the window after performing its
        // operation. Preserve its actual completion receipt from owned locals.
        auto result=MakeResult(hr,SUCCEEDED(hr)?effect:0,allowed,label,original.get());
        Leave();return result;
    }
    void Leave()noexcept{
        if(leaving_)return;
        ++generation_;auto target=std::move(target_);auto data=std::move(data_);auto identity=std::move(identity_);bool entered=std::exchange(entered_,false);
        path_.clear();label_.clear();bytes_.clear();stamp_={};allowed_=current_=lastModifiers_=0;
        if(entered&&target){leaving_=true;target->DragLeave();leaving_=false;}
    }
};
}
