#pragma once

namespace NativeWindowMotion {
struct WindowBounds {
    WindowIdentity identity{};
    RECT visible{}, outer{}, placement{};
};

inline std::optional<WindowBounds> ObserveWindowBounds(HWND window) {
    WindowBounds bounds;
    bounds.identity = WindowIdentity::Read(window);
    WINDOWPLACEMENT placement{sizeof(placement)};
    if (!bounds.identity.Live() || !GetWindowPlacement(window, &placement)) return {};
    bounds.placement = placement.rcNormalPosition;
    if (!IsIconic(window)) {
        if (!MotionRect(window, bounds.visible) || !GetWindowRect(window, &bounds.outer)) return {};
    } else {
        MONITORINFO monitor{sizeof(monitor)};
        if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONULL), &monitor)) return {};
        if (placement.flags & WPF_RESTORETOMAXIMIZED) {
            bounds.visible = monitor.rcWork;
        } else {
            bounds.visible = placement.rcNormalPosition;
            // WINDOWPLACEMENT for ordinary windows uses workspace coordinates.
            OffsetRect(&bounds.visible, monitor.rcWork.left - monitor.rcMonitor.left,
                monitor.rcWork.top - monitor.rcMonitor.top);
            RECT intersection{};
            if (!IntersectRect(&intersection, &bounds.visible, &monitor.rcMonitor)) return {};
        }
        bounds.outer = bounds.visible;
    }
    return IsRectEmpty(&bounds.visible) ? std::nullopt : std::optional{bounds};
}

struct SystemMinimizeWatch {
    WindowIdentity identity;
    ULONGLONG seenAt=0,confirmUntil=0;
    bool iconic=false;

    // A start notification can arrive before the native state changes.
    bool Observe(bool currentIconic,bool start,ULONGLONG now) {
        if(!currentIconic&&iconic)confirmUntil=0;
        if((start&&(!iconic||!currentIconic))||(currentIconic&&!iconic))confirmUntil=now+240;
        iconic=currentIconic;
        seenAt=now;
        return confirmUntil!=0;
    }
};
}
