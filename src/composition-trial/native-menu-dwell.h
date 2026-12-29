#pragma once
#include <cstdint>
#include <string>
#include <string_view>

// Keep one pending hover. Only the desktop New submenu can spend the
// pointer's settled time on the existing, lease-scoped Children request.
struct NativeMenuDwell {
    std::wstring pending;
    std::uint64_t due=0,limit=0;
    static constexpr unsigned normal=100,settle=32;
    unsigned Begin(std::uint64_t now,std::wstring_view id,bool desktopRoot,std::wstring_view key){
        pending=id;
        bool early=desktopRoot && key==L"new" && (id==L"desktop-new" || id.starts_with(L"shell:"));
        limit=early?now+normal:0;
        unsigned delay=early?settle:normal;
        due=now+delay;
        return delay;
    }
    void Move(std::uint64_t now){
        if(limit && now<limit)due=(now+settle<limit)?now+settle:limit;
    }
    unsigned Remaining(std::uint64_t now)const{
        return now<due?static_cast<unsigned>(due-now):0u;
    }
    void Cancel(){pending.clear();limit=due=0;}
};
