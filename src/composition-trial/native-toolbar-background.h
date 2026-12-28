#pragma once
#include "native-toolbar-palette.h"

namespace NativeToolbarBackground {
constexpr int Sections = 8, Scanlines = 4, MaxWidth = 8192;
constexpr UINT FastMs = 200, QuietMs = 500, TransitionMs = 240, RetryMs = 5000;
using Palette = std::array<ToolbarColor::Pixel, Sections>;

inline std::optional<RECT> Strip(RECT bar, RECT monitor, bool above, bool adjacent = false) {
    const LONG width = bar.right - bar.left;
    if (width < Sections || width > MaxWidth || bar.left < monitor.left || bar.right > monitor.right ||
        bar.top < monitor.top || bar.bottom > monitor.bottom || bar.top >= bar.bottom) return {};
    const LONG gap = adjacent ? 0 : 2;
    LONG top = above ? bar.top - gap - Scanlines : bar.bottom + gap;
    if (top < monitor.top || top > monitor.bottom - Scanlines) return {};
    return RECT{bar.left, top, bar.right, top + Scanlines};
}

inline std::optional<RECT> WindowStrip(RECT adjacent, RECT monitor, RECT window, bool above, LONG tolerance) {
    const LONG left = std::max(adjacent.left, window.left);
    const LONG right = std::min(adjacent.right, window.right);
    const LONG shift = above ? std::min(0L, window.bottom - adjacent.bottom)
                             : std::max(0L, window.top - adjacent.top);
    if (left - adjacent.left > tolerance || adjacent.right - right > tolerance ||
        std::abs(shift) > tolerance || right - left < Sections) return {};
    const LONG top = adjacent.top + shift, bottom = adjacent.bottom + shift;
    if (top < monitor.top || bottom > monitor.bottom || top < window.top || bottom > window.bottom) return {};
    return RECT{left, top, right, bottom};
}

struct Capture {
    std::array<ToolbarColor::DominantPalette, Sections> pickers{};
    Palette colors{};
    bool available = false;

    void Read(RECT strip, HDC source = nullptr) {
        available = false;
        const int width = strip.right - strip.left;
        if (width < Sections || width > MaxWidth || strip.bottom - strip.top != Scanlines) return;

        struct Gdi {
            HDC screen, memory = nullptr;
            bool owned;
            HBITMAP bitmap = nullptr;
            HGDIOBJ previous = nullptr;
            ~Gdi() {
                if (previous && previous != HGDI_ERROR) SelectObject(memory, previous);
                if (bitmap) DeleteObject(bitmap);
                if (memory) DeleteDC(memory);
                if (screen && owned) ReleaseDC(nullptr, screen);
            }
        } surface{source ? source : GetDC(nullptr), nullptr, !source};
        if (!surface.screen) return;
        surface.memory = CreateCompatibleDC(surface.screen);
        if (!surface.memory) return;
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -Scanlines, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        void *pixels = nullptr;
        surface.bitmap = CreateDIBSection(surface.screen, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!surface.bitmap || !pixels) return;
        surface.previous = SelectObject(surface.memory, surface.bitmap);
        if (!surface.previous || surface.previous == HGDI_ERROR) return;
        if (!BitBlt(surface.memory, 0, 0, width, Scanlines, surface.screen, strip.left, strip.top, SRCCOPY | CAPTUREBLT) ||
            !GdiFlush()) return;

        auto data = static_cast<ToolbarColor::Pixel const *>(pixels);
        for (int i = 0; i < Sections; ++i)
            colors[i] = pickers[i].Pick({data, width, Scanlines, width * i / Sections, width * (i + 1) / Sections}).target;
        available = true;
    }
};

struct Cadence {
    std::optional<Palette> last;
    int fastSamples = 0;

    UINT Observe(Palette const &next) {
        bool changed = false;
        if (last) {
            for (int i = 0; i < Sections; ++i) {
                if (ToolbarColor::ChannelDelta(ToolbarColor::Read((*last)[i]), ToolbarColor::Read(next[i])) >= 8) {
                    changed = true;
                    break;
                }
            }
        }
        last = next;
        if (changed) fastSamples = 3;
        else if (fastSamples > 0) --fastSamples;
        return fastSamples ? FastMs : QuietMs;
    }
};

struct TintLayer {
    SpriteVisual sprite{nullptr};
    CompositionLinearGradientBrush brush{nullptr};
    NativeCornerGeometry::Shape corners{nullptr};
    Palette colors{};
    float2 size{};
    float cornerRadius = 0, appliedOpacity = 0;
    bool windowColor = false;

    static Windows::UI::Color Color(ToolbarColor::Pixel pixel) {
        auto rgb = ToolbarColor::Read(pixel);
        return {255, static_cast<uint8_t>(rgb.red), static_cast<uint8_t>(rgb.green), static_cast<uint8_t>(rgb.blue)};
    }

    void Clear(ContainerVisual const &parent) {
        if (sprite && parent) parent.Children().Remove(sprite);
        sprite = nullptr;
        brush = nullptr;
        corners = nullptr;
        size = {};
        cornerRadius = 0;
    }

    void Resize(float width, float height, float radius) {
        if (!sprite) return;
        if (size != float2{width, height}) {
            size = {width, height};
            sprite.Size(size);
            corners.Size(size);
        }
        if (cornerRadius != radius) {
            corners.CornerRadius({radius, radius});
            cornerRadius = radius;
        }
        corners.Set(size,radius);
    }

    static void SetOpacity(Compositor const &compositor, SpriteVisual const &layer, float value, bool animate) {
        if (!animate) {
            layer.StopAnimation(L"Opacity");
            layer.Opacity(value);
            return;
        }
        auto motion = compositor.CreateScalarKeyFrameAnimation();
        motion.InsertExpressionKeyFrame(0.f, L"this.StartingValue");
        motion.InsertKeyFrame(1.f, value, compositor.CreateCubicBezierEasingFunction({.2f, .64f}, {.35f, 1.f}));
        motion.Duration(std::chrono::milliseconds(TransitionMs));
        motion.StopBehavior(AnimationStopBehavior::SetToFinalValue);
        layer.StartAnimation(L"Opacity", motion);
    }

    void Apply(Compositor const &compositor, ContainerVisual const &parent, Visual const &background,
               Palette const &next, float width, float height, float radius, bool animate, bool fromWindow = false) {
        // The sampled application edge must retain its color in every glass tier.
        // Glass controls the backdrop beneath this tint, independently of the sample.
        const float opacity = fromWindow ? 1.f : .26f;
        if (!sprite) {
            auto nextBrush = compositor.CreateLinearGradientBrush();
            nextBrush.StartPoint({0.f, .5f});
            nextBrush.EndPoint({1.f, .5f});
            for (int i = 0; i < Sections; ++i)
                nextBrush.ColorStops().Append(compositor.CreateColorGradientStop((i + .5f) / Sections, Color(next[i])));
            auto shape = NativeCornerGeometry::Shape{compositor};
            auto layer = compositor.CreateSpriteVisual();
            layer.Brush(nextBrush);
            layer.Clip(compositor.CreateGeometricClip(shape));
            layer.Opacity(animate ? 0.f : opacity);
            if (animate) SetOpacity(compositor, layer, opacity, true);
            windowColor = fromWindow;
            appliedOpacity = opacity;
            parent.Children().InsertAbove(layer, background);
            brush = nextBrush;
            corners = shape;
            sprite = layer;
            colors = next;
            Resize(width, height, radius);
            return;
        }

        Resize(width, height, radius);
        bool changedSource = windowColor != fromWindow;
        windowColor = fromWindow;
        if (appliedOpacity != opacity) {
            appliedOpacity = opacity;
            SetOpacity(compositor, sprite, opacity, animate);
        }
        if (colors == next && !changedSource) return;
        auto stops = brush.ColorStops();
        auto easing = animate ? compositor.CreateCubicBezierEasingFunction({.2f, .64f}, {.35f, 1.f}) : nullptr;
        for (int i = 0; i < Sections; ++i) {
            if (!changedSource && next[i] == colors[i]) continue;
            auto stop = stops.GetAt(i);
            if (animate) {
                auto motion = compositor.CreateColorKeyFrameAnimation();
                motion.InsertExpressionKeyFrame(0.f, L"this.StartingValue");
                motion.InsertKeyFrame(1.f, Color(next[i]), easing);
                motion.Duration(std::chrono::milliseconds(TransitionMs));
                motion.StopBehavior(AnimationStopBehavior::SetToFinalValue);
                stop.StartAnimation(L"Color", motion);
            } else {
                stop.StopAnimation(L"Color");
                stop.Color(Color(next[i]));
            }
        }
        colors = next;
    }
};

}
