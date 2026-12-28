#pragma once
#include <wlanapi.h>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>
#include <span>

// Profile construction has no device side effects. Authentication and cipher
// come from one exact offered network; never substitute a weaker security mode.
namespace magic::system::wifi_profile {
struct Secret {
    std::wstring value;
    explicit Secret(std::wstring text={}):value(std::move(text)){}
    Secret(Secret const &)=delete;Secret &operator=(Secret const &)=delete;
    void Clear(){if(!value.empty())SecureZeroMemory(value.data(),value.size()*sizeof(wchar_t));}
    ~Secret(){Clear();}
};
struct Security {std::wstring_view authentication,encryption;bool password;};
inline Security Mode(DOT11_AUTH_ALGORITHM auth,DOT11_CIPHER_ALGORITHM cipher,bool secured){
    if(auth==DOT11_AUTH_ALGO_80211_OPEN&&cipher==DOT11_CIPHER_ALGO_NONE&&!secured)return {L"open",L"none",false};
    if(secured&&cipher==DOT11_CIPHER_ALGO_CCMP){
        if(auth==DOT11_AUTH_ALGO_RSNA_PSK)return {L"WPA2PSK",L"AES",true};
        if(auth==DOT11_AUTH_ALGO_WPA3_SAE)return {L"WPA3SAE",L"AES",true};
        if(auth==DOT11_AUTH_ALGO_OWE)return {L"OWE",L"AES",false};
    }
    throw std::runtime_error("此网络需要 Windows 网络设置完成认证；未尝试降低安全模式。");
}
inline bool Hex(std::wstring_view value){return !value.empty()&&value.size()<=64&&value.size()%2==0&&std::all_of(value.begin(),value.end(),[](wchar_t c){return c>=L'0'&&c<=L'9'||c>=L'a'&&c<=L'f';});}
inline std::wstring Ssid(DOT11_SSID const &ssid){std::wstring value;wchar_t pair[3]{};for(ULONG i=0;i<std::min(ssid.uSSIDLength,32ul);++i){swprintf_s(pair,L"%02x",ssid.ucSSID[i]);value+=pair;}return value;}
inline WLAN_AVAILABLE_NETWORK const *Find(std::span<WLAN_AVAILABLE_NETWORK const> networks,std::wstring const &hex,DOT11_AUTH_ALGORITHM auth,DOT11_CIPHER_ALGORITHM cipher){
    for(auto const &network:networks)if(network.dot11BssType==dot11_BSS_type_infrastructure&&network.dot11DefaultAuthAlgorithm==auth&&network.dot11DefaultCipherAlgorithm==cipher&&Ssid(network.dot11Ssid)==hex)return &network;return nullptr;
}
inline void Escape(std::wstring &output,std::wstring_view value){
    for(wchar_t c:value)switch(c){
        case L'&':output+=L"&amp;";break;case L'<':output+=L"&lt;";break;case L'>':output+=L"&gt;";break;
        case L'\"':output+=L"&quot;";break;case L'\'':output+=L"&apos;";break;
        default:if(c<32||c==0xfffe||c==0xffff)throw std::invalid_argument("Wi-Fi 密码包含无效字符。");output+=c;
    }
}
inline std::wstring Name(std::wstring_view hex,DOT11_AUTH_ALGORITHM auth,DOT11_CIPHER_ALGORITHM cipher){
    if(!Hex(hex))throw std::invalid_argument("网络标识已失效，请刷新网络列表。");
    return L"Magic-"+std::wstring(hex)+L"-"+std::to_wstring(static_cast<unsigned>(auth))+L"-"+std::to_wstring(static_cast<unsigned>(cipher));
}
inline void Build(Secret &xml,std::wstring const &profile,std::wstring const &hex,Security security,std::wstring_view password){
    bool raw=security.authentication==L"WPA2PSK"&&password.size()==64&&std::all_of(password.begin(),password.end(),[](wchar_t c){return c>=L'0'&&c<=L'9'||c>=L'a'&&c<=L'f'||c>=L'A'&&c<=L'F';});
    if(security.password&&!raw&&(password.size()<8||password.size()>63))throw std::invalid_argument("Wi-Fi 密码应为 8—63 个字符。");
    if(!Hex(hex))throw std::invalid_argument("网络标识已失效，请刷新网络列表。");
    auto &value=xml.value;
    value=L"<?xml version=\"1.0\"?><WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\"><name>";
    Escape(value,profile);value+=L"</name><SSIDConfig><SSID><hex>"+hex+L"</hex></SSID></SSIDConfig><connectionType>ESS</connectionType><connectionMode>manual</connectionMode><MSM><security><authEncryption><authentication>";
    value+=security.authentication;value+=L"</authentication><encryption>";value+=security.encryption;
    value+=L"</encryption><useOneX>false</useOneX></authEncryption>";
    // WPA3 stays WPA3. The transitionMode element that permits WPA2 fallback
    // is deliberately absent from this exact-target profile.
    if(security.password){value+=L"<sharedKey><keyType>";value+=raw?L"networkKey":L"passPhrase";value+=L"</keyType><protected>false</protected><keyMaterial>";Escape(value,password);value+=L"</keyMaterial></sharedKey>";}
    value+=L"</security></MSM></WLANProfile>";
}
}
