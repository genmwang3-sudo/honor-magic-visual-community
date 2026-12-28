#pragma once
#include <windows.h>
#include <map>
#include <string>
#include <string_view>

namespace magic::system {
// A protected interim window cannot certify who is asking. This state only
// offers the built-in taskbar. It is never a target for a window action.
enum class TaskbarPrompt { None, Review, Verified };

inline bool ProtectedInterimWindow(std::wstring_view name, DWORD error, bool minimized, bool owned, bool uncloaked)
{
    return error == ERROR_ACCESS_DENIED && minimized && !owned && uncloaked &&
           name == L"$$$Secure UAP Dummy Window Class For Interim Dialog";
}

inline bool ProtectedInterimWindow(HWND window, DWORD error, bool uncloaked)
{
    if (error != ERROR_ACCESS_DENIED || !uncloaked || !IsIconic(window)) return false;
    wchar_t name[80]{};
    return GetClassNameW(window, name, 80) > 0 &&
           ProtectedInterimWindow(name, error, true, GetWindow(window, GW_OWNER) != nullptr, uncloaked);
}

inline bool SystemConsentImage(std::wstring const &path)
{
    constexpr std::wstring_view suffix=L"\\consent.exe";
    if(path.size()<=suffix.size() || _wcsicmp(path.data()+path.size()-suffix.size(),suffix.data()))return false;
    wchar_t directory[MAX_PATH]{};
    const UINT count=GetSystemDirectoryW(directory,MAX_PATH);
    return count && count<MAX_PATH && path.size()==count+suffix.size() &&
           !_wcsnicmp(path.data(),directory,count);
}

class TaskbarPrompts
{
    struct Entry { DWORD pid; TaskbarPrompt kind; };
    std::map<HWND,Entry> entries;
  public:
    bool Update(HWND window, DWORD pid, TaskbarPrompt kind)
    {
        if (!window) return false;
        if (kind == TaskbarPrompt::None || !pid) return entries.erase(window) != 0;
        auto found=entries.find(window);
        if(found!=entries.end()){
            if(found->second.pid==pid && found->second.kind==kind)return false;
            found->second={pid,kind};
        }else{
            if(entries.size()>=16)return false;
            entries.emplace(window,Entry{pid,kind});
        }
        return true;
    }
    template<class Live> TaskbarPrompt Current(Live live) const
    {
        TaskbarPrompt result=TaskbarPrompt::None;
        for(auto const &[window,entry]:entries){
            if(!live(window,entry.pid,entry.kind))continue;
            if(entry.kind==TaskbarPrompt::Verified)return entry.kind;
            result=entry.kind;
        }
        return result;
    }
};
}
