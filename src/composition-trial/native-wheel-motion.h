#pragma once

// Wheel deltas change a bounded destination. The displayed offset continues
// from its current position, and frame timing never changes the distance.
struct NativeWheelMotion
{
    static constexpr ULONGLONG Duration = 190;
    float from = 0, target = 0;
    ULONGLONG started = 0;

    bool Moving(ULONGLONG now) const { return started && now < started + Duration; }

    float At(ULONGLONG now) const
    {
        if (!Moving(now)) return target;
        float remaining = 1 - std::clamp((now >= started ? now - started : 0) /
                                         static_cast<float>(Duration), 0.f, 1.f);
        return target + (from - target) * remaining * remaining * remaining;
    }

    void Reset(float position) { from = target = position; started = 0; }

    void Add(float delta, float shown, float maximum, ULONGLONG now)
    {
        // Use the displayed position after a page wait, and discard queued
        // travel in the former direction when the user reverses the wheel.
        float base = (target - shown) * delta > 0 ? target : shown;
        float limit = std::clamp(base + delta, shown - 3.f, shown + 3.f);
        float destination = std::clamp(limit, 0.f, maximum);
        if (destination == target && Moving(now)) return;
        from = shown;
        target = destination;
        started = from != target ? now : 0;
    }
};
