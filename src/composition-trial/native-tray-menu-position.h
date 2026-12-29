#pragma once
// Coordinates here are physical screen pixels, just like the renderer's tray
// callback. A legacy callback cannot carry them; an app may instead use a stale
// cursor/queue position or apply its own DPI conversion before showing a menu.
struct NativeTrayMenuPosition {
    static bool Distant(RECT menu, POINT anchor, UINT dpi) {
        // Allow one small hit-target gap and native left/right/upward alignment.
        // Menus already touching the invoked icon keep the toolkit's placement.
        const LONG gap = MulDiv(32, static_cast<int>(dpi ? dpi : 96), 96);
        return static_cast<int64_t>(anchor.x) + gap < menu.left ||
               static_cast<int64_t>(anchor.x) - gap > menu.right ||
               static_cast<int64_t>(anchor.y) + gap < menu.top ||
               static_cast<int64_t>(anchor.y) - gap > menu.bottom;
    }
    static POINT AtAnchor(RECT menu, RECT area, POINT anchor, bool above) {
        const LONG width = menu.right - menu.left, height = menu.bottom - menu.top;
        return {std::clamp(anchor.x, area.left, std::max(area.left, area.right - width)),
                std::clamp(above ? anchor.y - height : anchor.y,
                           area.top, std::max(area.top, area.bottom - height))};
    }
};
