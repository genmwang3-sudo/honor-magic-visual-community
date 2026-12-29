#pragma once
// Recycling is a move, never a copy, link or a hover action.
inline DWORD NativeRecycleDropEffect(bool dock,bool recycle,bool files,DWORD allowed){
    return dock&&recycle&&files&&(allowed&DROPEFFECT_MOVE)?DROPEFFECT_MOVE:DROPEFFECT_NONE;
}
inline DWORD NativeDockPinDropEffect(bool dockBody,bool recycle,bool files,DWORD allowed){
    if(!dockBody||recycle||!files)return DROPEFFECT_NONE;
    return allowed&DROPEFFECT_LINK?DROPEFFECT_LINK:allowed&DROPEFFECT_COPY?DROPEFFECT_COPY:DROPEFFECT_NONE;
}
