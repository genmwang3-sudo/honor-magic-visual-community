#pragma once
#include <windows.h>
namespace NativeFolderDrop {
inline DWORD Effect(DWORD keys,DWORD offered,bool copyByDefault){
    DWORD allowed=offered&(DROPEFFECT_COPY|DROPEFFECT_MOVE);
    bool control=(keys&MK_CONTROL)!=0,shift=(keys&MK_SHIFT)!=0;
    if(!allowed||(control&&shift)||(keys&MK_ALT))return DROPEFFECT_NONE;
    DWORD wanted=shift?DROPEFFECT_MOVE:control?DROPEFFECT_COPY:copyByDefault?DROPEFFECT_COPY:DROPEFFECT_MOVE;
    return allowed&wanted?wanted:control||shift?DROPEFFECT_NONE:allowed&DROPEFFECT_COPY?DROPEFFECT_COPY:DROPEFFECT_MOVE;
}
}
