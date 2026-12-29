#pragma once
#include <windows.h>
#include "window-policy.h"
namespace magic::system {
// Explorer exposes this per-HWND marker after the public ITaskbarList::DeleteTab
// operation and clears it for AddTab. It is an undocumented compatibility
// signal, verified with owned HWNDs; absence/read failure preserves the existing
// style and process-identity policy. Never write it on another application's HWND.
inline bool WindowTaskbarStyle(HWND window) {
    return GetPropW(window,L"ITaskList_Deleted")==nullptr &&
           TaskbarWindowStyle(static_cast<std::uint32_t>(GetWindowLongPtrW(window,GWL_EXSTYLE)),
                              GetWindow(window,GW_OWNER)!=nullptr);
}
}
