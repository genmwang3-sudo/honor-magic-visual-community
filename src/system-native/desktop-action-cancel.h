#pragma once
#include <windows.h>
namespace magic::system {
inline constexpr UINT DesktopActionCancelMessage=WM_APP+10;
// Only our own event relay receives this message. Never synchronously message
// a game or wait for its window procedure from a Dock action.
inline bool CancelDesktopBeforeWindowAction(HWND relay,bool pending){
    if(!pending)return true;
    DWORD pid=0;
    if(!relay||!GetWindowThreadProcessId(relay,&pid)||pid!=GetCurrentProcessId())return false;
    DWORD_PTR acknowledged=0;
    return SendMessageTimeoutW(relay,DesktopActionCancelMessage,0,0,
        SMTO_ABORTIFHUNG|SMTO_BLOCK,50,&acknowledged)&&acknowledged==1;
}
}
