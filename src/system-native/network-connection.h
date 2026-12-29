#pragma once
#include "system.h"
#include <winrt/Windows.Networking.Connectivity.h>

namespace magic::system::network_connection {
using winrt::Windows::Networking::Connectivity::NetworkConnectivityLevel;
// A selected type 6 is not proof of a physical Ethernet interface (VPN/virtual
// switches can use it too). The provider verifies native hardware metadata.
inline JsonObject Describe(bool known,bool selected,uint32_t type,NetworkConnectivityLevel level,std::wstring const &id={},bool physicalEthernet=false) {
    JsonObject value;
    bool connected=known&&selected&&(level==NetworkConnectivityLevel::LocalAccess||
        level==NetworkConnectivityLevel::ConstrainedInternetAccess||level==NetworkConnectivityLevel::InternetAccess);
    Text(value,L"medium",!known?L"unknown":!selected?L"none":type==6&&physicalEthernet?L"ethernet":type==71?L"wifi":L"other");
    Flag(value,L"known",known);Flag(value,L"connected",connected);
    Flag(value,L"internetAvailable",known&&selected&&level==NetworkConnectivityLevel::InternetAccess);
    Number(value,L"connectivityLevel",known?static_cast<int>(level):0);
    Flag(value,L"physicalEthernet",physicalEthernet);
    Number(value,L"interfaceType",type);if(!id.empty())Text(value,L"adapterId",id);
    return value;
}
inline bool PhysicalLink(uint32_t type,bool hardware,bool filter,uint32_t physicalMedium) {
    // Unspecified is common on USB Ethernet; never classify by adapter name.
    return hardware&&!filter&&(type==71||(type==6&&(physicalMedium==NdisPhysicalMedium802_3||physicalMedium==NdisPhysicalMediumUnspecified)));
}
inline JsonObject Profile(winrt::Windows::Networking::Connectivity::ConnectionProfile const &profile) {
    auto adapter=profile.NetworkAdapter();std::wstring id;uint32_t type=adapter?adapter.IanaInterfaceType():0;
    bool physical=false,hardwareKnown=false;
    if(adapter){
        if(profile.IsWlanConnectionProfile())type=71;
        wchar_t text[40]{};GUID guid=adapter.NetworkAdapterId();StringFromGUID2(guid,text,40);id=text;
        NET_LUID luid{};MIB_IF_ROW2 row{};
        if(ConvertInterfaceGuidToLuid(&guid,&luid)==NO_ERROR){row.InterfaceLuid=luid;
            if(GetIfEntry2(&row)==NO_ERROR){hardwareKnown=true;physical=PhysicalLink(type,row.InterfaceAndOperStatusFlags.HardwareInterface,row.InterfaceAndOperStatusFlags.FilterInterface,row.PhysicalMediumType);}}
    }
    auto value=Describe(true,true,type,profile.GetNetworkConnectivityLevel(),id,type==6&&physical);
    Flag(value,L"physicalLink",physical);Flag(value,L"hardwareKnown",hardwareKnown);
    return value;
}
// Fallback only when Windows supplies no connected preferred profile. Multiple
// physical links remain ambiguous; no Ethernet-over-Wi-Fi or route guessing.
inline int UniqueFallback(std::vector<JsonObject> const &profiles) {
    int selected=-1;
    for(auto const &value:profiles)if(value.GetNamedBoolean(L"connected",false)&&!value.GetNamedBoolean(L"physicalLink",false)&&value.GetNamedBoolean(L"internetAvailable",false))return -1;
    for(size_t i=0;i<profiles.size();++i)if(profiles[i].GetNamedBoolean(L"connected",false)&&profiles[i].GetNamedBoolean(L"physicalLink",false)){
        if(selected>=0)return -1;
        selected=static_cast<int>(i);
    }
    return selected;
}
inline JsonObject Select(JsonObject const &preferred,std::vector<JsonObject> const &profiles,bool truncated=false) {
    if(preferred.GetNamedBoolean(L"connected",false)){auto value=preferred;Text(value,L"selection",L"windows-preferred");return value;}
    int index=truncated?-1:UniqueFallback(profiles);
    if(index>=0){auto value=profiles[static_cast<size_t>(index)];Text(value,L"selection",L"single-physical-profile");return value;}
    auto value=Describe(true,false,0,NetworkConnectivityLevel::None);Text(value,L"selection",profiles.empty()?L"none":L"ambiguous");return value;
}
inline JsonObject Read() {
    using namespace winrt::Windows::Networking::Connectivity;
    try {
        auto preferred=NetworkInformation::GetInternetConnectionProfile();
        auto selected=preferred?Profile(preferred):JsonObject{};
        if(selected.GetNamedBoolean(L"connected",false))return Select(selected,{});
        std::vector<JsonObject> connected;
        bool truncated=false;unsigned visited=0;
        for(auto const &profile:NetworkInformation::GetConnectionProfiles()){
            if(visited++>=64){truncated=true;break;}
            auto value=Profile(profile);if(value.GetNamedBoolean(L"connected",false))connected.push_back(value);
        }
        return Select(selected,connected,truncated);
    }catch(winrt::hresult_error const &error){auto value=Describe(false,false,0,NetworkConnectivityLevel::None);Number(value,L"error",error.code().value);return value;}
}
}
