#pragma once
#include "native-preview-card-motion.h"

namespace NativeSharedPreview {
inline constexpr wchar_t CaptureOverlayProperty[]=L"MagicCommunity.SharedWindowPreview";

struct AnimationCompletion {
    CompositionScopedBatch batch{nullptr};
    event_token token{};
    UINT_PTR generation = 0;

    ~AnimationCompletion() { Cancel(); }
    void Cancel() noexcept {
        ++generation;
        if (batch) {
            try { batch.Completed(token); } catch (...) {}
            batch = nullptr;
        }
    }
    void Begin(Compositor const& compositor, HWND window, UINT message) {
        Cancel();
        batch = compositor.CreateScopedBatch(CompositionBatchTypes::Animation);
        token = batch.Completed([window, message, current = generation](auto const&, auto const&) {
            PostMessageW(window, message, current, 0);
        });
    }
    void End() { batch.End(); }
    bool Accept(UINT_PTR posted) const { return batch && posted == generation; }
};

inline RECT Fit(SIZE source, RECT area) noexcept {
    if (IsRectEmpty(&area) || source.cx <= 0 || source.cy <= 0) return {};
    LONG w = area.right - area.left, h = area.bottom - area.top;
    double scale = std::min(double(w) / source.cx, double(h) / source.cy);
    LONG width = std::clamp(std::lround(source.cx * scale), 1L, w);
    LONG height = std::clamp(std::lround(source.cy * scale), 1L, h);
    LONG x = area.left + (w - width) / 2, y = area.top + (h - height) / 2;
    return {x, y, x + width, y + height};
}

inline bool CanPreview(HWND window) noexcept {
    if (!IsWindowVisible(window)) return false;
    DWORD affinity = 0, cloak = 0;
    BOOL iconicOnly = FALSE;
    if (GetWindowDisplayAffinity(window, &affinity) && affinity != WDA_NONE) return false;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloak, sizeof(cloak))) && cloak) return false;
    return FAILED(DwmGetWindowAttribute(window, DWMWA_FORCE_ICONIC_REPRESENTATION,
        &iconicOnly, sizeof(iconicOnly))) || !iconicOnly;
}

// All rectangles sent to this layer are physical pixels in the same coordinates
// as the chrome sprite. Viewport clips are for scrolling, card clips for corners.
struct ThumbnailSlot {
    HWND window = nullptr;
    RECT card{}, image{};
    SIZE observed{};
    ContainerVisual parent{nullptr};
};

struct ThumbnailLayer {
    struct Thumbnail {
        Relationship shared;
        ContainerVisual frame{nullptr};
        NativeCornerGeometry::Shape contour{nullptr};
        Visual image{nullptr};
        SIZE source{}, observed{}, createdSize{};
        RECT card{}, destination{};
        DWORD pid = 0, thread = 0;
        float corner = 0;
        bool minimized = false, attempted = false;

        ~Thumbnail() { Clear(); }
        void Clear() noexcept {
            if (frame) {
                try { if (auto parent = frame.Parent()) parent.Children().Remove(frame); } catch (...) {}
            }
            frame = nullptr;
            contour = nullptr;
            image = nullptr;
            shared.Reset();
            createdSize = {};
            card = {};
            destination = {};
        }
        bool Mount(HWND host, HWND sourceWindow, PreviewGraphics& graphics, ContainerVisual const& viewport,
            RECT fit) {
            if (IsRectEmpty(&fit) || !CanPreview(sourceWindow)) return false;
            SIZE size{fit.right - fit.left, fit.bottom - fit.top};
            DWM_THUMBNAIL_PROPERTIES props{};
            props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_VISIBLE |
                DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY | Enable3D;
            props.rcDestination = {0, 0, size.cx, size.cy};
            props.rcSource = {0, 0, source.cx, source.cy};
            props.fVisible = TRUE;
            props.opacity = 255;
            auto& api = DwmSharedThumbnailApi::Instance();
            if (FAILED(api.Open(host, sourceWindow, graphics.device.get(), props, shared.visual.put(), &shared.id))
                || !shared.visual || !shared.id) return false;
            auto type = api.Type(shared.id);
            if (type != ThumbnailType::Default && type != ThumbnailType::Snapshot && type != ThumbnailType::Bitmap)
                return false;

            auto& compositor = graphics.compositor;
            com_ptr<IDCompositionVisual2> bridge;
            check_hresult(graphics.native->CreateVisual(bridge.put()));
            check_hresult(bridge->AddVisual(shared.visual.get(), TRUE, nullptr));
            image = bridge.as<Visual>();
            image.Size({float(size.cx), float(size.cy)});
            frame = compositor.CreateContainerVisual();
            contour = NativeCornerGeometry::Shape{compositor};
            frame.Clip(compositor.CreateGeometricClip(contour));
            frame.Children().InsertAtTop(image);
            viewport.Children().InsertAtTop(frame);
            createdSize = size;
            return true;
        }
        void Position(RECT bounds, RECT fit, float radius) {
            bool moved = !EqualRect(&bounds, &card);
            if (moved || radius != corner || contour.generation!=NativeCornerPolicy::Generation()) {
                card = bounds;
                corner = radius;
                float w = float(card.right - card.left), h = float(card.bottom - card.top);
                frame.Offset({float(card.left), float(card.top), 0});
                frame.Size({w, h});
                contour.Size({w, h});
                const float r = std::min(corner, std::min(w, h) / 2);
                contour.CornerRadius({r, r});
            }
            if (moved || !EqualRect(&fit, &destination)) {
                destination = fit;
                image.Offset({float(fit.left - card.left), float(fit.top - card.top), 0});
                image.Scale({float(fit.right - fit.left) / createdSize.cx,
                    float(fit.bottom - fit.top) / createdSize.cy, 1});
            }
        }
    };
    std::map<HWND, Thumbnail> items;
    ContainerVisual viewport{nullptr};
    CompositionRectangleGeometry viewportBounds{nullptr};
    RECT clip{};
    size_t nominalBytes = 0;

    bool Live(HWND source) const {
        auto it = items.find(source);
        return it != items.end() && it->second.frame;
    }
    size_t LiveCount() const {
        return std::count_if(items.begin(), items.end(), [](auto const& item) { return bool(item.second.frame); });
    }
    void Clear() noexcept {
        items.clear();
        if (viewport) {
            try { if (auto parent = viewport.Parent()) parent.Children().Remove(viewport); } catch (...) {}
        }
        viewportBounds = nullptr;
        viewport = nullptr;
        clip = {};
        nominalBytes = 0;
    }
    void Sync(HWND host, PreviewGraphics* graphics, ContainerVisual const& parent, RECT bounds,
        std::span<const ThumbnailSlot> slots, float radius, size_t budget, bool refreshSources) {
        if (!graphics || !graphics->ready || slots.empty() || IsRectEmpty(&bounds)) {
            Clear();
            return;
        }
        try {
            if (!viewport) {
                auto& compositor = graphics->compositor;
                viewport = compositor.CreateContainerVisual();
                viewportBounds = compositor.CreateRectangleGeometry();
                viewport.Clip(compositor.CreateGeometricClip(viewportBounds));
                parent.Children().InsertAtTop(viewport);
            }
            if (!EqualRect(&bounds, &clip)) {
                clip = bounds;
                viewportBounds.Offset({float(bounds.left), float(bounds.top)});
                viewportBounds.Size({float(bounds.right - bounds.left), float(bounds.bottom - bounds.top)});
            }
        } catch (...) {
            Clear();
            return;
        }
        bool changed = std::erase_if(items, [&](auto const& entry) {
            return std::none_of(slots.begin(), slots.end(), [&](auto const& slot) { return slot.window == entry.first; });
        }) != 0;
        nominalBytes = 0;
        for (auto const& slot : slots) {
            if (!slot.window || slot.window == host) continue;
            auto& item = items.try_emplace(slot.window).first->second;
            if (!item.attempted || refreshSources) {
                DWORD pid = 0, thread = GetWindowThreadProcessId(slot.window, &pid);
                bool minimized = IsIconic(slot.window) != FALSE;
                bool same = item.attempted && item.pid == pid && item.thread == thread &&
                    item.minimized == minimized && item.observed.cx == slot.observed.cx &&
                    item.observed.cy == slot.observed.cy;
                const bool retainsMinimizedFrame = item.frame && minimized && item.pid == pid && item.thread == thread;
                if (retainsMinimizedFrame) {
                    item.minimized = true;
                } else if (!same) {
                    changed |= bool(item.frame);
                    item.Clear();
                    item.attempted = false;
                    item.pid = pid;
                    item.thread = thread;
                    item.minimized = minimized;
                    item.observed = slot.observed;
                    item.source = thread ? DwmSharedThumbnailApi::Instance().SourceSize(slot.window) : SIZE{};
                }
                if (item.frame && !CanPreview(slot.window)) {
                    item.Clear();
                    changed = true;
                }
            }
            auto fit = Fit(item.source, slot.image);
            RECT visible{};
            if (!IntersectRect(&visible, &fit, &bounds)) {
                if (item.frame)try{item.frame.IsVisible(false);}catch(hresult_error const &){item.Clear();item.attempted=false;changed=true;}
                continue;
            }
            auto bytes = size_t(fit.right - fit.left) * (fit.bottom - fit.top) * 4;
            if (bytes > budget - nominalBytes) {
                if (item.frame) {
                    item.Clear();
                    item.attempted = false;
                    changed = true;
                }
                continue;
            }
            try {
                if (!item.attempted) {
                    item.attempted = true;
                    if (!item.Mount(host, slot.window, *graphics, slot.parent?slot.parent:viewport, fit)) item.Clear();
                    else changed = true;
                }
                if (item.frame) {
                    auto card=slot.card,placed=fit;
                    if(slot.parent){OffsetRect(&placed,-card.left,-card.top);OffsetRect(&card,-card.left,-card.top);}
                    auto parent=slot.parent?slot.parent:viewport;
                    if(item.frame.Parent()!=parent){if(auto previous=item.frame.Parent())previous.Children().Remove(item.frame);parent.Children().InsertAtTop(item.frame);}
                    item.Position(card, placed, radius);
                    if (!item.frame.IsVisible()) item.frame.IsVisible(true);
                    nominalBytes += bytes;
                }
            } catch (...) {
                changed |= bool(item.frame);
                item.Clear();item.attempted=false;
            }
        }
        // Native additions need a device commit. Pose-only updates go through
        // the projected parent, so scrolling and fades need no DWM property calls.
        if (changed && FAILED(graphics->native->Commit())) Clear();
    }
};
}
