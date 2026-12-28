#pragma once

#include <windows.h>
#include <appmodel.h>
#include <dwmapi.h>
#include <array>
#include <string_view>

#pragma comment(lib, "dwmapi.lib")

namespace magic::shell {
inline bool NativeTrueFullscreen(RECT client, RECT monitor, bool maximizedWithFrame, bool systemReported = false)
{
    return (!maximizedWithFrame || systemReported) &&
        client.left <= monitor.left + 2 && client.top <= monitor.top + 2 &&
        client.right >= monitor.right - 2 && client.bottom >= monitor.bottom - 2;
}

inline bool WindowCoversMonitor(HWND window, RECT monitor, bool systemReported = false)
{
    if (!IsWindowVisible(window) || IsIconic(window)) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
        return false;
    RECT client{};
    if (!GetClientRect(window, &client)) return false;
    MapWindowPoints(window, nullptr, reinterpret_cast<POINT *>(&client), 2);
    auto style = GetWindowLongPtrW(window, GWL_STYLE);
    return NativeTrueFullscreen(client, monitor, IsZoomed(window) && (style & WS_CAPTION) == WS_CAPTION, systemReported);
}

inline bool DesktopShellSurface(HWND window)
{
    if (!window || window == GetDesktopWindow() || window == GetShellWindow()) return true;
    wchar_t name[80]{};
    GetClassNameW(window, name, 80);
    const std::wstring_view windowClass(name);
    return windowClass == L"Progman" || windowClass == L"WorkerW" ||
        windowClass == L"Shell_TrayWnd" || windowClass == L"Shell_SecondaryTrayWnd";
}

template<class Select>
inline HWND FindForegroundOwner(HWND foreground, Select select)
{
    const auto firstOwner = GetWindow(foreground, GW_OWNER);
    if (!firstOwner) return nullptr;
    DWORD pid = 0;
    const auto thread = GetWindowThreadProcessId(foreground, &pid);
    if (!thread || !pid) return nullptr;
    DWORD firstOwnerPid = 0;
    if (!GetWindowThreadProcessId(firstOwner, &firstOwnerPid) || firstOwnerPid != pid) return nullptr;
    struct Process {
        HANDLE handle;
        ~Process() { if (handle) CloseHandle(handle); }
    } process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    FILETIME created{}, exit{}, kernel{}, user{};
    DWORD status = 0;
    if (!process.handle || !GetProcessTimes(process.handle, &created, &exit, &kernel, &user) ||
        !GetExitCodeProcess(process.handle, &status) || status != STILL_ACTIVE) return nullptr;

    // A menu can belong to a visible main window whose own owner is a hidden
    // parking window. GA_ROOTOWNER alone skips that main window. Inspect only
    // the actual bounded owner chain; never search other windows in this PID.
    struct Link { HWND window, owner; DWORD thread; };
    std::array<Link, 16> chain{};
    HWND current = foreground;
    for (size_t index = 0; current && index < chain.size(); ++index) {
        for (size_t prior = 0; prior < index; ++prior)
            if (chain[prior].window == current) return nullptr;
        DWORD ownerPid = 0;
        const auto ownerThread = GetWindowThreadProcessId(current, &ownerPid);
        if (!ownerThread || ownerPid != pid) return nullptr;
        chain[index] = {current, GetWindow(current, GW_OWNER), ownerThread};
        if (index && select(current)) {
            FILETIME sameCreated{};
            if (!GetProcessTimes(process.handle, &sameCreated, &exit, &kernel, &user) ||
                CompareFileTime(&created, &sameCreated) || !GetExitCodeProcess(process.handle, &status) ||
                status != STILL_ACTIVE) return nullptr;
            // Each HWND may belong to a different thread of the same process.
            // Recheck every captured identity and edge before using the result.
            for (size_t check = 0; check <= index; ++check) {
                DWORD samePid = 0;
                if (GetWindowThreadProcessId(chain[check].window, &samePid) != chain[check].thread ||
                    samePid != pid || GetWindow(chain[check].window, GW_OWNER) != chain[check].owner)
                    return nullptr;
            }
            return current;
        }
        current = chain[index].owner;
    }
    return nullptr;
}

inline bool ForegroundOwnerIncludes(HWND foreground, HWND related)
{
    if (!foreground || !related) return false;
    if (foreground == related) return true;
    DWORD foregroundPid = 0, relatedPid = 0;
    if (!GetWindowThreadProcessId(foreground, &foregroundPid) || !foregroundPid ||
        !GetWindowThreadProcessId(related, &relatedPid) || relatedPid != foregroundPid) return false;
    return FindForegroundOwner(foreground, [related](HWND owner) { return owner == related; }) != nullptr;
}

inline HWND FullscreenOwnerWindow(HWND foreground, RECT monitor, HWND systemReported = nullptr)
{
    if (DesktopShellSurface(foreground)) return nullptr;
    if (WindowCoversMonitor(foreground, monitor, foreground == systemReported)) return foreground;
    const auto owner = FindForegroundOwner(foreground, [&](HWND window) {
        return !DesktopShellSurface(window) && WindowCoversMonitor(window, monitor, window == systemReported);
    });
    return owner && WindowCoversMonitor(owner, monitor, owner == systemReported) ? owner : nullptr;
}

inline HMONITOR FullscreenMonitor(HWND foreground)
{
    if (DesktopShellSurface(foreground)) return nullptr;
    auto monitor = MonitorFromWindow(foreground, MONITOR_DEFAULTTONULL);
    MONITORINFO info{sizeof(info)};
    if (monitor && GetMonitorInfoW(monitor, &info) &&
        FullscreenOwnerWindow(foreground, info.rcMonitor))
        return monitor;
    return nullptr;
}

inline bool IsWindowsStartWindow(HWND window)
{
    DWORD pid = 0;
    if (!window || !GetWindowThreadProcessId(window, &pid) || !pid) return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1]{};
    UINT32 length = static_cast<UINT32>(std::size(family));
    LONG status = GetPackageFamilyName(process, &length, family);
    CloseHandle(process);
    return status == ERROR_SUCCESS &&
        std::wstring_view(family) == L"Microsoft.Windows.StartMenuExperienceHost_cw5n1h2txyewy";
}
}
