#pragma once
// The Bluetooth list is the panel-wide reference: a 16 DIP Lucide outline,
// centered in its existing hit target. No hit target or bitmap is stretched.
namespace NativePanelIcons {
inline constexpr float Size=16;
inline constexpr float ActionSize=30;
// Compact toolbar actions share the embedded icon set. Their row labels stay
// intact for keyboard/UIA names and hover tooltips; full menu rows keep text.
inline std::wstring CompactAction(std::wstring_view id){
    if(id==L"clear")return L"trash-2";
    if(id==L"quick-settings")return L"settings";
    if(id==L"quick-power"||id==L"system-power")return L"power";
    if(id==L"@layout:quick-back")return L"chevron-left";
    if(id.starts_with(L"dismiss:"))return L"x";
    return {};
}
inline D2D1_RECT_F Bounds(D2D1_RECT_F r){float size=std::min({Size,r.right-r.left,r.bottom-r.top}),x=(r.left+r.right-size)/2,y=(r.top+r.bottom-size)/2;return {x,y,x+size,y+size};}
inline std::wstring Key(std::wstring key){
    if(key==L"Speaker")return L"volume-2";
    if(key==L"SpeakerMute")return L"volume-x";
    if(key==L"Microphone")return L"mic";
    if(key==L"WiFi4")return L"wifi";
    if(key.starts_with(L"Battery"))return L"battery";
    if(key==L"Bluetooth"||key==L"TbBluetooth")return L"bluetooth";
    if(key==L"BsMouse")return L"mouse";
    if(key==L"BsKeyboard")return L"keyboard";
    if(key.starts_with(L"MagicBattery"))return L"battery";
    if(key==L"IoHeadset")return L"headphones";
    if(key==L"IoPhonePortraitOutline")return L"smartphone";
    if(key==L"FaComputer")return L"laptop";
    if(key==L"grid")return L"layout-grid";
    if(key==L"list")return L"list-ordered";
    return NativeLucide::Key(key);
}
}
