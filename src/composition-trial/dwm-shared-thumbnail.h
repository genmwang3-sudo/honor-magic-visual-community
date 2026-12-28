#pragma once
#include <dcomp.h>
#include <dwmapi.h>
#include <winternl.h>

// Private ABIs are confined to this renderer module. Never fall back to an
// HWND thumbnail: the caller can always render its rounded icon/title card.
namespace NativeSharedPreview {
constexpr DWORD VisualThumbnail = 2;
constexpr DWORD Enable3D = 0x04000000;
// Ordinal 114 reports a snapshot (1) for a minimized window with cached
// pixels. Iconic (2) is the distinct app-supplied placeholder.
enum class ThumbnailType : DWORD { Default = 0, Snapshot = 1, Iconic = 2, BitmapPending = 3, Bitmap = 4 };

class DwmSharedThumbnailApi {
    using Create = HRESULT(WINAPI*)(HWND, HWND, DWORD, DWM_THUMBNAIL_PROPERTIES const*,
        void*, void**, PHTHUMBNAIL);
    using QuerySize = HRESULT(WINAPI*)(HWND, BOOL, SIZE*);
    using QueryType = HRESULT(WINAPI*)(HTHUMBNAIL, ThumbnailType*);
    Create create = nullptr;
    QuerySize querySize = nullptr;
    QueryType queryType = nullptr;

    static bool Windows11() noexcept {
        using Version = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
        auto ntdll = GetModuleHandleW(L"ntdll.dll");
        if (!ntdll) return false;
        auto version = reinterpret_cast<Version>(GetProcAddress(ntdll, "RtlGetVersion"));
        RTL_OSVERSIONINFOW info{sizeof(info)};
        return version && version(&info) == 0 && info.dwMajorVersion == 10 && info.dwBuildNumber >= 22000;
    }
    DwmSharedThumbnailApi() noexcept {
        if (!Windows11()) return;
        // dwmapi.lib supplies the public APIs, so the system module is already loaded.
        if (auto module = GetModuleHandleW(L"dwmapi.dll")) {
            create = reinterpret_cast<Create>(GetProcAddress(module, MAKEINTRESOURCEA(147)));
            querySize = reinterpret_cast<QuerySize>(GetProcAddress(module, MAKEINTRESOURCEA(162)));
            queryType = reinterpret_cast<QueryType>(GetProcAddress(module, MAKEINTRESOURCEA(114)));
        }
    }
    static LONG HandleAbiFault(DWORD code) noexcept {
        return code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_ILLEGAL_INSTRUCTION ||
            code == EXCEPTION_IN_PAGE_ERROR ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
    }
public:
    static DwmSharedThumbnailApi& Instance() noexcept {
        static DwmSharedThumbnailApi api;
        return api;
    }
    bool Available() const noexcept { return create && querySize; }

    SIZE SourceSize(HWND source) noexcept {
        if (!Available()) return {};
        SIZE pixels{};
        __try {
            if (FAILED(querySize(source, FALSE, &pixels)) || pixels.cx <= 0 || pixels.cy <= 0)
                return {};
        } __except (HandleAbiFault(GetExceptionCode())) {
            create = nullptr;
            return {};
        }
        return pixels;
    }
    HRESULT Open(HWND host, HWND source, IDCompositionDevice* device,
        DWM_THUMBNAIL_PROPERTIES const& props, IDCompositionVisual2** visual, HTHUMBNAIL* id) noexcept {
        if (!Available()) return E_NOTIMPL;
        __try {
            return create(host, source, VisualThumbnail, &props, device, reinterpret_cast<void**>(visual), id);
        } __except (HandleAbiFault(GetExceptionCode())) {
            create = nullptr;
            *visual = nullptr;
            *id = nullptr;
            return E_FAIL;
        }
    }
    ThumbnailType Type(HTHUMBNAIL id) noexcept {
        if (!queryType) return ThumbnailType::Default;
        auto type = ThumbnailType::Default;
        __try {
            if (SUCCEEDED(queryType(id, &type))) return type;
        } __except (HandleAbiFault(GetExceptionCode())) {
            queryType = nullptr;
        }
        return ThumbnailType::Default;
    }
};

// A normal Windows.UI.Composition Compositor does not expose a DComp device.
// Use the interop compositor only for these two preview surfaces. A native
// container created by it can be queried as a WinRT Visual and share the tree.
struct __declspec(uuid("22118adf-23f1-4801-bcfa-66cbf48cc51b")) InteropCompositorFactory : ::IInspectable {
    virtual HRESULT STDMETHODCALLTYPE CreateInteropCompositor(
        IUnknown*, IUnknown*, REFIID, void**) noexcept = 0;
};

struct PreviewGraphics {
    winrt::Windows::UI::Composition::Compositor compositor{nullptr};
    winrt::Windows::UI::Composition::CompositionGraphicsDevice drawing{nullptr};
    winrt::com_ptr<IDCompositionDesktopDevice> native;
    winrt::com_ptr<IDCompositionDevice> device;
    bool attempted = false;
    bool ready = false;

    bool Initialize(ID2D1Device* d2d) noexcept {
        if (attempted) return ready;
        attempted = true;
        if (!d2d || !DwmSharedThumbnailApi::Instance().Available()) return false;
        try {
            using namespace winrt::Windows::UI::Composition;
            auto factory = winrt::try_get_activation_factory<Compositor, InteropCompositorFactory>();
            if (!factory) return false;
            winrt::com_ptr<IDCompositionDesktopDevice> backend;
            winrt::check_hresult(factory->CreateInteropCompositor(
                d2d, nullptr, __uuidof(IDCompositionDesktopDevice), backend.put_void()));
            if (!backend) return false;
            auto nativeDevice = backend.as<IDCompositionDevice>();
            auto projected = backend.as<Compositor>();
            CompositionGraphicsDevice raster{nullptr};
            winrt::check_hresult(projected.as<ABI::Windows::UI::Composition::ICompositorInterop>()->CreateGraphicsDevice(
                d2d, reinterpret_cast<ABI::Windows::UI::Composition::ICompositionGraphicsDevice**>(winrt::put_abi(raster))));
            if (!raster) return false;
            compositor = std::move(projected);
            drawing = std::move(raster);
            native = std::move(backend);
            device = std::move(nativeDevice);
            return ready = true;
        } catch (...) {
            return false;
        }
    }
    void Recover(ID2D1Device* d2d) {
        using ABI::Windows::UI::Composition::ICompositionGraphicsDeviceInterop;
        if (drawing) ready = SUCCEEDED(drawing.as<ICompositionGraphicsDeviceInterop>()->SetRenderingDevice(d2d));
    }
};

struct Relationship {
    HTHUMBNAIL id = nullptr;
    winrt::com_ptr<IDCompositionVisual2> visual;
    Relationship() = default;
    Relationship(Relationship const&) = delete;
    ~Relationship() { Reset(); }
    void Reset() noexcept {
        visual = nullptr;
        if (id) DwmUnregisterThumbnail(std::exchange(id, nullptr));
    }
};
}
