#pragma once
#include <stdexcept>
#include <string_view>
enum class MagicStartupGate { Skipped,Trusted,InvalidInstallation };
// An opted-out account must not walk the machine installation tree at logon.
// An enabled or manual launch still executes the unchanged trust validation.
template<class OptIn,class Validate>
MagicStartupGate MagicCheckStartup(bool logon,OptIn optIn,Validate validate){
    if(logon&&!optIn())return MagicStartupGate::Skipped;
    return validate()?MagicStartupGate::Trusted:MagicStartupGate::InvalidInstallation;
}
inline bool MagicProfileRequested(winrt::Windows::Data::Json::JsonObject const& profile,bool scheduled){
    return profile.GetNamedString(L"protocol",L"")==L"Magic.Install/1"&&profile.GetNamedString(L"packageFamily",L"")==L"MagicCommunity.Unpackaged"&&
        profile.GetNamedString(L"state",L"")==L"installed"&&profile.GetNamedBoolean(L"startupRequested",false)&&
        profile.GetNamedString(L"startupTrigger",L"run")== (scheduled?L"task":L"run");
}
inline bool MagicStartupRequested(std::string_view data,bool scheduled=false){
    if(data.empty()||data.size()>16384)throw std::invalid_argument("Startup profile size invalid");
    if(data.starts_with("\xef\xbb\xbf"))data.remove_prefix(3);
    auto profile=winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(data));
    return MagicProfileRequested(profile,scheduled);
}
