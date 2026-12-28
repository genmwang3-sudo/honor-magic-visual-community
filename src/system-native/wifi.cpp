#include "providers.h"
#include <wlanapi.h>
#include "wifi-profile.h"
#include "network-connection.h"
#include <cstring>
#include <cmath>
#include <cstdint>
#include <winrt/Windows.Networking.Connectivity.h>
namespace magic::system
{
namespace
{
void WlanCheck(DWORD code)
{
    if (code != ERROR_SUCCESS)
        winrt::throw_hresult(HRESULT_FROM_WIN32(code));
}
std::wstring InterfaceId(GUID const &id)
{
    wchar_t text[40]{};
    StringFromGUID2(id, text, 40);
    return text;
}
struct WlanMemory
{
    void *value = nullptr;
    ~WlanMemory()
    {
        if (value)
            WlanFreeMemory(value);
    }
};
} // namespace
struct WifiProvider::Impl
{
    std::shared_ptr<ChangeState> state;
    HANDLE client = nullptr;
    bool subscribed = false, wirelessWanted = false;
    HRESULT wirelessError = S_OK, connectivityError = S_OK;
    winrt::Windows::Networking::Connectivity::NetworkInformation::NetworkStatusChanged_revoker connectivityChanged;
    std::map<std::wstring, GUID> interfaces;
    std::map<std::wstring, std::set<std::wstring>> profiles;
    explicit Impl(std::shared_ptr<ChangeState> s) : state(std::move(s))
    {
    }
    static void WINAPI Changed(WLAN_NOTIFICATION_DATA *, PVOID context)
    {
        static_cast<Impl *>(context)->state->Notify(64);
    }
    void Open()
    {
        if (!client)
        {
            DWORD version = 0;
            WlanCheck(WlanOpenHandle(2, nullptr, &version, &client));
        }
        if(wirelessWanted&&!subscribed){
            WlanCheck(WlanRegisterNotification(client,WLAN_NOTIFICATION_SOURCE_ACM,TRUE,Changed,this,nullptr,nullptr));
            subscribed=true;
        }
    }
    void Enumerate()
    {
        Open();
        WlanMemory memory;
        WlanCheck(WlanEnumInterfaces(client, nullptr, reinterpret_cast<WLAN_INTERFACE_INFO_LIST **>(&memory.value)));
        auto list = static_cast<WLAN_INTERFACE_INFO_LIST *>(memory.value);
        interfaces.clear();
        for (DWORD i = 0; i < std::min(list->dwNumberOfItems, 32ul); i++)
            interfaces[InterfaceId(list->InterfaceInfo[i].InterfaceGuid)] = list->InterfaceInfo[i].InterfaceGuid;
    }
    GUID Resolve(std::wstring const &id)
    {
        auto found = interfaces.find(id);
        if (found == interfaces.end())
            throw std::invalid_argument("Wi-Fi interface not offered");
        return found->second;
    }
    void ResetWireless()
    {
        if (client)
        {
            if (subscribed)
                WlanRegisterNotification(client, WLAN_NOTIFICATION_SOURCE_NONE, TRUE, nullptr, nullptr, nullptr,
                                         nullptr);
            WlanCloseHandle(client, nullptr);
        }
        client = nullptr;
        subscribed = false;
        interfaces.clear();
        profiles.clear();
    }
    void Stop()
    {
        connectivityChanged.revoke();wirelessWanted=false;ResetWireless();
    }
    ~Impl()
    {
        Stop();
    }
    JsonObject Health() const
    {
        JsonObject result;
        bool watchingConnectivity=static_cast<bool>(connectivityChanged);
        Flag(result, L"subscribed", subscribed||watchingConnectivity);
        Flag(result, L"available", subscribed||watchingConnectivity);
        Flag(result, L"wirelessNotificationActive", subscribed);
        Flag(result, L"connectivityNotificationActive", watchingConnectivity);
        Number(result, L"callbacks", (subscribed?1:0)+(watchingConnectivity?1:0));
        Number(result, L"wirelessError", wirelessError);
        Number(result, L"connectivityError", connectivityError);
        Number(result, L"cachedInterfaces", double(interfaces.size()));
        return result;
    }
};
WifiProvider::WifiProvider(std::shared_ptr<ChangeState> state) : impl(std::make_unique<Impl>(std::move(state)))
{
}
WifiProvider::~WifiProvider() = default;
JsonObject WifiProvider::Health() const
{
    return impl->Health();
}
JsonObject WifiProvider::Subscribe(bool enabled)
{
    if (!enabled)
        impl->Stop();
    else
    {
        // Ethernet changes must remain observable when WLAN is absent/stopped.
        if(!impl->connectivityChanged)try{auto signal=impl->state;impl->connectivityChanged=winrt::Windows::Networking::Connectivity::NetworkInformation::NetworkStatusChanged(winrt::auto_revoke,[signal](auto const &){signal->Notify(64);});impl->connectivityError=S_OK;}catch(winrt::hresult_error const &error){impl->connectivityError=error.code();}
        try{
            impl->wirelessWanted=true;impl->Open();impl->wirelessError=S_OK;
        }catch(winrt::hresult_error const &error){impl->ResetWireless();impl->wirelessError=error.code();}

    }
    return impl->Health();
}
JsonObject WifiProvider::Read(bool networkDetails)
{
    auto active=network_connection::Read();
    try{
    impl->Enumerate();
    WlanMemory memory;
    WlanCheck(WlanEnumInterfaces(impl->client, nullptr, reinterpret_cast<WLAN_INTERFACE_INFO_LIST **>(&memory.value)));
    auto list = static_cast<WLAN_INTERFACE_INFO_LIST *>(memory.value);
    JsonArray rows;
    using namespace winrt::Windows::Networking::Connectivity;
    std::map<GUID,NetworkConnectivityLevel,decltype([](GUID const &a,GUID const &b){return memcmp(&a,&b,sizeof(GUID))<0;})> connectivity;
    try{for(auto const &profile:NetworkInformation::GetConnectionProfiles())if(auto adapter=profile.NetworkAdapter();adapter&&connectivity.size()<64)connectivity[adapter.NetworkAdapterId()]=profile.GetNetworkConnectivityLevel();}catch(winrt::hresult_error const &){}
    for (DWORD i = 0; i < std::min(list->dwNumberOfItems, 32ul); i++)
    {
        auto const &item = list->InterfaceInfo[i];
        JsonObject row;
        Text(row, L"id", InterfaceId(item.InterfaceGuid));
        Text(row, L"name", item.strInterfaceDescription);
        Number(row, L"state", item.isState);
        if(item.isState==wlan_interface_state_connected){
            if(auto status=connectivity.find(item.InterfaceGuid);status!=connectivity.end()){Flag(row,L"internetKnown",true);Flag(row,L"internetAvailable",status->second==NetworkConnectivityLevel::InternetAccess);Number(row,L"connectivityLevel",static_cast<int>(status->second));}
            WlanMemory connection;DWORD bytes=0;WLAN_OPCODE_VALUE_TYPE value{};
            if(WlanQueryInterface(impl->client,&item.InterfaceGuid,wlan_intf_opcode_current_connection,nullptr,&bytes,&connection.value,&value)==ERROR_SUCCESS&&bytes>=sizeof(WLAN_CONNECTION_ATTRIBUTES)){
                auto current=static_cast<WLAN_CONNECTION_ATTRIBUTES*>(connection.value);std::wstring hex;wchar_t pair[3]{};auto const &ssid=current->wlanAssociationAttributes.dot11Ssid;
                for(ULONG b=0;b<std::min(ssid.uSSIDLength,32ul);++b){swprintf_s(pair,L"%02x",ssid.ucSSID[b]);hex+=pair;}Text(row,L"ssidHex",hex);
                Number(row,L"signal",current->wlanAssociationAttributes.wlanSignalQuality);
            }
        }

        WlanMemory radios;
        DWORD radioBytes = 0;
        WLAN_OPCODE_VALUE_TYPE radioType{};
        if (WlanQueryInterface(impl->client, &item.InterfaceGuid, wlan_intf_opcode_radio_state, nullptr, &radioBytes,
                               &radios.value, &radioType) == ERROR_SUCCESS &&
            radioBytes >= sizeof(WLAN_RADIO_STATE))
        {
            auto radio = static_cast<WLAN_RADIO_STATE *>(radios.value);
            bool on = false;
            for (DWORD phy = 0; phy < std::min(radio->dwNumberOfPhys, DWORD(WLAN_MAX_PHY_INDEX)); ++phy)
                on |= radio->PhyRadioState[phy].dot11SoftwareRadioState == dot11_radio_state_on &&
                      radio->PhyRadioState[phy].dot11HardwareRadioState == dot11_radio_state_on;
            Flag(row, L"radioOn", on);
        }
        if (networkDetails)
        {
            WlanMemory networks;
            DWORD code = WlanGetAvailableNetworkList(impl->client, &item.InterfaceGuid, 0, nullptr,
                                                     reinterpret_cast<WLAN_AVAILABLE_NETWORK_LIST **>(&networks.value));
            Number(row, L"networkDetailsError", code);
            if (code == ERROR_SUCCESS)
            {
                JsonArray available;
                auto all = static_cast<WLAN_AVAILABLE_NETWORK_LIST *>(networks.value);
                for (DWORD j = 0; j < std::min(all->dwNumberOfItems, 256ul); j++)
                {
                    auto const &network = all->Network[j];
                    JsonObject n;
                    Text(n, L"profile", network.strProfileName);
                    Number(n, L"authentication", network.dot11DefaultAuthAlgorithm);
                    Number(n,L"cipher",network.dot11DefaultCipherAlgorithm);
                    Number(n, L"signal", network.wlanSignalQuality);
                    Flag(n, L"secured", network.bSecurityEnabled != FALSE);
                    Flag(n, L"connected", (network.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED) != 0);
                    std::wstring hex;
                    wchar_t pair[3]{};
                    for (ULONG b = 0; b < std::min(network.dot11Ssid.uSSIDLength, 32ul); b++)
                    {
                        swprintf_s(pair, L"%02x", network.dot11Ssid.ucSSID[b]);
                        hex += pair;
                    }
                    Text(n, L"ssidHex", hex);
                    available.Append(n);
                }
                row.Insert(L"networks", available);
            }
        }
        rows.Append(row);
    }
    impl->wirelessError=S_OK;
    JsonObject result = impl->Health();
    Flag(result, L"available", true);
    Flag(result, L"wirelessAvailable", true);
    Flag(result, L"networkDetailsRequested", networkDetails);
    result.Insert(L"connection",active);
    result.Insert(L"interfaces", rows);
    return result;
    }catch(winrt::hresult_error const &error){
        // Keep connectivity and subscription intent; a later explicit/event read
        // reopens and registers WLAN once, without a timer or retry loop.
        impl->ResetWireless();impl->wirelessError=error.code();
        JsonObject result=impl->Health();
        Flag(result,L"available",active.GetNamedBoolean(L"known",false));
        Flag(result,L"wirelessAvailable",false);
        Flag(result,L"networkDetailsRequested",networkDetails);
        result.Insert(L"connection",active);result.Insert(L"interfaces",JsonArray{});
        return result;
    }
}
JsonObject WifiProvider::Profiles(JsonObject const &args)
{
    auto id = RequiredText(args, L"interfaceId", 64);
    GUID adapterGuid = impl->Resolve(id);
    WlanMemory memory;
    WlanCheck(WlanGetProfileList(impl->client, &adapterGuid, nullptr,
                                 reinterpret_cast<WLAN_PROFILE_INFO_LIST **>(&memory.value)));
    auto list = static_cast<WLAN_PROFILE_INFO_LIST *>(memory.value);
    auto &offered = impl->profiles[id];
    offered.clear();
    JsonArray rows;
    for (DWORD i = 0; i < std::min(list->dwNumberOfItems, 256ul); i++)
    {
        std::wstring name = list->ProfileInfo[i].strProfileName;
        offered.insert(name);
        rows.Append(JsonValue::CreateStringValue(name));
    }
    JsonObject result;
    result.Insert(L"profiles", rows);
    return result;
}
JsonObject WifiProvider::Action(JsonObject const &args)
{
    auto id = RequiredText(args, L"interfaceId", 64);
    GUID adapterGuid = impl->Resolve(id);
    auto action = RequiredText(args, L"action", 32);
    DWORD result = ERROR_INVALID_PARAMETER;
    if (action == L"radio")
    {
        WlanMemory memory;
        DWORD bytes = 0;
        WLAN_OPCODE_VALUE_TYPE type{};
        WlanCheck(WlanQueryInterface(impl->client, &adapterGuid, wlan_intf_opcode_radio_state, nullptr, &bytes,
                                     &memory.value, &type));
        if (bytes < sizeof(WLAN_RADIO_STATE))
            throw std::runtime_error("Radio state truncated");
        auto radios = static_cast<WLAN_RADIO_STATE *>(memory.value);
        for (DWORD n = 0; n < std::min(radios->dwNumberOfPhys, DWORD(WLAN_MAX_PHY_INDEX)); n++)
        {
            WLAN_PHY_RADIO_STATE radio = radios->PhyRadioState[n];
            radio.dot11SoftwareRadioState =
                args.GetNamedBoolean(L"value") ? dot11_radio_state_on : dot11_radio_state_off;
            WlanCheck(WlanSetInterface(impl->client, &adapterGuid, wlan_intf_opcode_radio_state, sizeof(radio), &radio,
                                       nullptr));
        }
        result = ERROR_SUCCESS;
    }
    else if (action == L"forget-profile")
    {
        if(!args.GetNamedBoolean(L"confirmed",false))throw std::invalid_argument("请再次点击“不保存”确认。");
        auto profile = RequiredText(args, L"profile", 256);
        auto list = impl->profiles.find(id);
        if (list == impl->profiles.end() || !list->second.contains(profile))
            throw std::invalid_argument("Wi-Fi profile not offered");
        result = WlanDeleteProfile(impl->client, &adapterGuid, profile.c_str(), nullptr);
    }
    else if (action == L"connect-network")
    {
        auto hex = RequiredText(args, L"ssidHex", 64);
        if (hex.size() % 2 || !std::all_of(hex.begin(), hex.end(), [](wchar_t c) {
                return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f');
            }))
            throw std::invalid_argument("Invalid SSID identity");
        double authValue=args.GetNamedNumber(L"authentication",-1),cipherValue=args.GetNamedNumber(L"cipher",-1);
        if(!std::isfinite(authValue)||!std::isfinite(cipherValue)||authValue<0||cipherValue<0||authValue>UINT32_MAX||cipherValue>UINT32_MAX||std::floor(authValue)!=authValue||std::floor(cipherValue)!=cipherValue)throw std::invalid_argument("网络安全配置已失效，请刷新网络列表。");
        auto authentication=static_cast<DOT11_AUTH_ALGORITHM>(static_cast<uint32_t>(authValue));auto cipher=static_cast<DOT11_CIPHER_ALGORITHM>(static_cast<uint32_t>(cipherValue));
        WlanMemory memory;
        WlanCheck(WlanGetAvailableNetworkList(impl->client, &adapterGuid, 0, nullptr,
                                              reinterpret_cast<WLAN_AVAILABLE_NETWORK_LIST **>(&memory.value)));
        auto networks = static_cast<WLAN_AVAILABLE_NETWORK_LIST *>(memory.value);
        auto selected=wifi_profile::Find({networks->Network,std::min(networks->dwNumberOfItems,256ul)},hex,authentication,cipher);
        if (!selected || selected->dot11BssType != dot11_BSS_type_infrastructure)
            throw std::invalid_argument("Wireless network no longer offered");
        bool secure = selected->bSecurityEnabled != FALSE;
        auto security=wifi_profile::Mode(authentication,cipher,secure);
        wifi_profile::Secret password{std::wstring(args.GetNamedString(L"password",L""))},xml;
        auto profile=wifi_profile::Name(hex,authentication,cipher);
        wifi_profile::Build(xml,profile,hex,security,password.value);
        DWORD reason = 0;
        DWORD created = WlanSetProfile(impl->client, &adapterGuid, WLAN_PROFILE_USER, xml.value.c_str(), nullptr, FALSE,
                                       nullptr, &reason);
        if(created!=ERROR_SUCCESS){
            wchar_t detail[512]{};if(reason)WlanReasonCodeToString(reason,512,detail,nullptr);
            if(!detail[0])FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,created,0,detail,512,nullptr);
            std::wstring message=L"Windows 未能保存网络配置（"+std::to_wstring(created)+L"）："+detail;
            throw winrt::hresult_error(HRESULT_FROM_WIN32(created),winrt::hstring(message));
        }
        WlanCheck(created);
        WLAN_CONNECTION_PARAMETERS parameters{};
        parameters.wlanConnectionMode = wlan_connection_mode_profile;
        parameters.strProfile = profile.c_str();
        parameters.dot11BssType = dot11_BSS_type_infrastructure;
        result = WlanConnect(impl->client, &adapterGuid, &parameters, nullptr);
        if (result != ERROR_SUCCESS)
            WlanDeleteProfile(impl->client, &adapterGuid, profile.c_str(), nullptr);
    }
    else if (action == L"disconnect")
        result = WlanDisconnect(impl->client, &adapterGuid, nullptr);
    else if (action == L"scan")
        result = WlanScan(impl->client, &adapterGuid, nullptr, nullptr, nullptr);
    else if (action == L"connect-profile")
    {
        auto profile = RequiredText(args, L"profile", 256);
        auto list = impl->profiles.find(id);
        if (list == impl->profiles.end() || !list->second.contains(profile))
            throw std::invalid_argument("Wi-Fi profile not offered");
        WLAN_CONNECTION_PARAMETERS parameters{};
        parameters.wlanConnectionMode = wlan_connection_mode_profile;
        parameters.strProfile = profile.c_str();
        parameters.dot11BssType = dot11_BSS_type_any;
        result = WlanConnect(impl->client, &adapterGuid, &parameters, nullptr);
    }
    else
        throw std::invalid_argument("Unsupported Wi-Fi action");
    WlanCheck(result);
    JsonObject response;
    Flag(response, L"accepted", true);
    Text(response, L"status", L"submitted; connection completion is reported by Windows events");
    return response;
}
} // namespace magic::system
