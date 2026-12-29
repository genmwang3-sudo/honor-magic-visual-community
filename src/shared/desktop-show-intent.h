#pragma once
#include <windows.h>
#include <stdint.h>

/* A pending, explicitly accepted non-pointer Z-order request, not a claim that
   Explorer sent it. The guard additionally proves the actual same-owner group
   and a strict full-screen ordering before consuming this short-lived marker.
   A window property carries only a scalar QPC value, never a pointer/credential. */
#define MAGIC_DESKTOP_SHOW_INTENT_PROPERTY L"MagicCommunity.DesktopShowIntent.Qpc.v1"
#define MAGIC_DESKTOP_SHOW_INTENT_MILLISECONDS 1000u
static inline ULONGLONG MagicDesktopShowNow(void) {
    LARGE_INTEGER now;return QueryPerformanceCounter(&now)?(ULONGLONG)now.QuadPart:0;
}
static inline ULONGLONG MagicDesktopShowRead(HWND window) {
    return (ULONGLONG)(uintptr_t)GetPropW(window,MAGIC_DESKTOP_SHOW_INTENT_PROPERTY);
}
static inline int MagicDesktopShowFresh(ULONGLONG epoch,ULONGLONG now) {
    LARGE_INTEGER frequency;
    return epoch&&now>=epoch&&QueryPerformanceFrequency(&frequency)&&frequency.QuadPart>0&&
        now-epoch<=(ULONGLONG)frequency.QuadPart*MAGIC_DESKTOP_SHOW_INTENT_MILLISECONDS/1000u;
}
static inline void MagicDesktopShowClear(HWND window) {
    if(window)RemovePropW(window,MAGIC_DESKTOP_SHOW_INTENT_PROPERTY);
}
static inline int MagicDesktopShowRequest(HWND window,const WINDOWPOS *position,int pointerOrigin) {
    const UINT noGeometry=SWP_NOMOVE|SWP_NOSIZE;
    const UINT explicitPosition=SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW|SWP_HIDEWINDOW|SWP_FRAMECHANGED;
    return window&&position&&position->hwnd==window&&!pointerOrigin&&
        (position->flags&noGeometry)==noGeometry&&!(position->flags&explicitPosition)&&
        position->hwndInsertAfter!=HWND_BOTTOM&&position->hwndInsertAfter!=HWND_TOPMOST&&
        position->hwndInsertAfter!=HWND_NOTOPMOST;
}
static inline int MagicDesktopShowCancels(const WINDOWPOS *position) {
    return position&&((position->flags&SWP_HIDEWINDOW)||(!(position->flags&SWP_NOZORDER)&&
        ((position->flags&SWP_NOACTIVATE)||position->hwndInsertAfter==HWND_BOTTOM||position->hwndInsertAfter==HWND_NOTOPMOST)));
}
static inline ULONGLONG MagicDesktopShowPublish(HWND window) {
#if UINTPTR_MAX >= UINT64_MAX
    ULONGLONG epoch=MagicDesktopShowNow();
    return epoch&&SetPropW(window,MAGIC_DESKTOP_SHOW_INTENT_PROPERTY,(HANDLE)(uintptr_t)epoch)?epoch:0;
#else
    (void)window;return 0; /* Never truncate the cross-process scalar on x86. */
#endif
}
