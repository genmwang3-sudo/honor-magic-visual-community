#pragma once
#include <cstdint>
#include <string_view>

namespace magic::system
{
// Pure timing policy, with an injected monotonic timestamp in the unit check.
// Expiry never cancels or replays a Windows operation that is still running.
struct MobileHotspotConfirmation
{
    bool waiting = false, timedOut = false, requested = false, timing = false;
    uint64_t began = 0;
    void Reset() { waiting = timedOut = timing = false; }
    void Begin(bool enabled, uint64_t now) { Reset(); requested = enabled; waiting = timing = true; began = now; }
    void Observe(uint64_t now, bool busy, std::wstring_view state)
    {
        if (!waiting || busy) return;
        if (state == (requested ? L"on" : L"off")) { waiting = timing = false; return; }
        if (!timing) { began = now; timing = true; }
        if (now - began >= 8000) { waiting = false; timedOut = true; }
    }
};
struct MobileHotspotStateHistory
{
    bool known = false, wasOn = false;
    bool Changed(std::wstring_view state, bool busy)
    {
        if (busy || (state != L"on" && state != L"off")) return false;
        bool on = state == L"on", changed = known && wasOn != on;
        known = true;
        wasOn = on;
        return changed;
    }
};
}
