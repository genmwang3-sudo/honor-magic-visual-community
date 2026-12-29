#pragma once
#include <string>
namespace NativeFolderAddress {
inline bool Offered(bool physical,bool shortcut,bool linked){return !shortcut&&(linked?physical:!physical);}
inline std::wstring Current(std::wstring const &directory){return L"当前-"+(directory.empty()?std::wstring(L"桌面"):directory);}
inline bool Command(std::wstring const &kind){return kind==L"folder-address-edit"||kind==L"folder-address-clear";}
}
