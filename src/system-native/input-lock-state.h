#pragma once
#include <windows.h>
#include <cstdint>

namespace magic::system {
// Same short period as the existing 35/115ms input catch-up, with delivery room.
// A different observed switch candidate ends this cause immediately.
struct InputCapsCause {
    HWND target=nullptr;ULONGLONG at=0;bool active=false;
    void Reset(){target=nullptr;at=0;active=false;}
    void Observe(RAWKEYBOARD const &key,HWND foreground,ULONGLONG now){
        if(key.VKey==VK_CAPITAL&&(key.Flags&RI_KEY_BREAK)){target=foreground;at=now;active=foreground!=nullptr;}
        else Reset();
    }
    bool Current(HWND foreground,ULONGLONG now)const{
        return active&&target==foreground&&now>=at&&now-at<=250;
    }
};
struct InputCapsSample {
    bool available=false,locked=false,capsEvent=false;DWORD error=0;
    uint64_t Pack()const{return (uint64_t(error)<<8)|(available?1u:0u)|(locked?2u:0u)|(capsEvent?4u:0u);}
    static InputCapsSample Unpack(uint64_t value){return {(value&1)!=0,(value&2)!=0,(value&4)!=0,DWORD(value>>8)};}
};
struct InputCapsPlatform {
    HWND Foreground()const{return GetForegroundWindow();}
    bool Read(BYTE *keys)const{SetLastError(0);return GetKeyboardState(keys)!=FALSE;}
    DWORD Error()const{return GetLastError();}
};
template<class Platform> InputCapsSample ReadInputCaps(Platform &platform,HWND expected,bool subscribed,bool capsEvent){
    InputCapsSample result;
    if(!subscribed||!expected){result.error=ERROR_NOT_READY;return result;}
    if(platform.Foreground()!=expected){result.error=ERROR_RETRY;return result;}
    result.capsEvent=capsEvent;
    BYTE keys[256]{};
    if(!platform.Read(keys)){result.error=platform.Error();if(!result.error)result.error=ERROR_GEN_FAILURE;return result;}
    if(platform.Foreground()!=expected){result.capsEvent=false;result.error=ERROR_RETRY;return result;}
    result.available=true;result.locked=(keys[VK_CAPITAL]&1)!=0;
    return result;
}
}
