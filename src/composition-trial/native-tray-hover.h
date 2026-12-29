#pragma once
#include <windows.h>
#include <atomic>
#include <string>
#include <utility>

// A single one-shot dwell and at most one enter/leave pair per source. The
// callbacks keep the original row, popup token and lease, never current focus.
namespace NativeTrayHover {
constexpr UINT_PTR Timer = 0x4b11;
constexpr UINT Dwell = 400;
inline bool KnownVersion(int version){return version==0||version==3||version==4;}
struct Target {
    std::wstring row,icon,token,lease;
    HWND window=nullptr;
    int version=-1;
    RECT bounds{};POINT point{};
    explicit operator bool()const{return window&&!row.empty()&&!icon.empty()&&KnownVersion(version)&&!IsRectEmpty(&bounds);}
    bool Same(Target const&other)const{
        return window==other.window&&row==other.row&&icon==other.icon&&token==other.token&&version==other.version&&EqualRect(&bounds,&other.bounds);
    }
};
inline std::wstring Lease(){
    static std::atomic<unsigned long long> sequence{0};
    return std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(++sequence);
}
struct State {
    Target pending,active;
    template<class Emit> void Cancel(Emit emit){
        pending={};if(active){auto old=std::exchange(active,{});emit(old,false);}
    }
    template<class Emit> bool Point(Target next,Emit emit){
        if(pending&&pending.Same(next)){pending.bounds=next.bounds;pending.point=next.point;return false;}
        Cancel(emit);
        if(!next)return false;
        next.lease=Lease();pending=std::move(next);return true;
    }
    template<class Emit> void Enter(Emit emit){
        if(!pending||active)return;active=pending;emit(active,true);
    }
    template<class Current,class Emit> void Validate(Current current,Emit emit){
        auto const&held=active?active:pending;
        if(held&&!current(held))Cancel(emit);
    }
};
}
