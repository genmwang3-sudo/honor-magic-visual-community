#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
// Windows networking headers require this order; do not sort these includes.
#include <winsock2.h>
#include <windows.h>
#include "input-gesture.h"
#include "start-shortcut-policy.h"
#include "input-lock-state.h"
#include "volume-keys.h"
#include "desktop-shortcut.h"
#include "taskbar-prompt.h"
#include <array>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <powrprof.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <sddl.h>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace magic::system
{
using namespace winrt::Windows::Data::Json;
inline constexpr wchar_t Protocol[] = L"Magic.System.Native/1";
inline constexpr DWORD FrameLimit = 1024 * 1024;
struct Handle
{
    HANDLE value = nullptr;
    Handle() = default;
    explicit Handle(HANDLE h) : value(h)
    {
    }
    ~Handle()
    {
        if (value && value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
    }
    Handle(Handle const &) = delete;
    Handle &operator=(Handle const &) = delete;
    operator HANDLE() const
    {
        return value;
    }
};
struct ChangeState
{
    VolumeKeyQueue volumeKeys;
    Handle changed{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Handle stop{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    std::atomic<uint64_t> revision{1};
    std::atomic<unsigned> topics{0};
    // Snapshot of the HWNDs behind the last published tray rows.
    std::mutex trayOwnersGate;
    std::set<HWND> trayOwners;
    void TrayWindowDestroyed(HWND window)
    {
        std::scoped_lock lock(trayOwnersGate);
        if (trayOwners.erase(window)) Notify(512);
    }
    void Notify(unsigned topic = 1)
    {
        topics.fetch_or(topic);
        revision.fetch_add(1);
        SetEvent(changed);
    }
};
inline void Check(bool ok)
{
    if (!ok)
        winrt::throw_last_error();
}
inline uint64_t Ticks(FILETIME f)
{
    return (uint64_t(f.dwHighDateTime) << 32) | f.dwLowDateTime;
}
inline uint64_t Created(HANDLE process)
{
    FILETIME c{}, e{}, k{}, u{};
    Check(GetProcessTimes(process, &c, &e, &k, &u) != FALSE);
    return Ticks(c);
}
inline std::wstring Image(HANDLE process)
{
    // Window, tray and progress records keep this string after the lookup.
    // resize() on a 32K string left 64 KiB attached to each live record.
    wchar_t path[512];
    DWORD n = static_cast<DWORD>(std::size(path));
    if (QueryFullProcessImageNameW(process, 0, path, &n))
        return {path, n};
    const DWORD error = GetLastError();
    if (error != ERROR_INSUFFICIENT_BUFFER)
        winrt::throw_hresult(HRESULT_FROM_WIN32(error));
    n = 32768;
    auto full = std::make_unique_for_overwrite<wchar_t[]>(n);
    Check(QueryFullProcessImageNameW(process, 0, full.get(), &n) != FALSE);
    return {full.get(), n};
}
inline void Text(JsonObject const &o, wchar_t const *key, std::wstring_view v)
{
    o.Insert(key, JsonValue::CreateStringValue(winrt::hstring{v}));
}
inline void Number(JsonObject const &o, wchar_t const *key, double v)
{
    o.Insert(key, JsonValue::CreateNumberValue(v));
}
inline void Flag(JsonObject const &o, wchar_t const *key, bool v)
{
    o.Insert(key, JsonValue::CreateBooleanValue(v));
}
inline std::wstring RequiredText(JsonObject const &o, wchar_t const *key, size_t max = 256)
{
    auto v = o.GetNamedString(key);
    if (v.empty() || v.size() > max)
        throw std::invalid_argument("Invalid string field: " + winrt::to_string(key));
    return std::wstring(v);
}
struct WindowInfo
{
    HWND hwnd{};
    DWORD pid{};
    uint64_t created{};
    std::wstring id, title, path, aumid, applicationName;
    RECT rect{};
    UINT dpi = 96;
    bool minimized = false;
};
JsonArray ReadBatteryDetails();
void ReadPowerMode(JsonObject const &,SYSTEM_POWER_STATUS const &);
class Metrics;
class DockProgressProvider;
class DesktopParking;
class Broker
{
    static inline Broker *current = nullptr;
    std::unique_ptr<Metrics> metrics;
    std::unique_ptr<DockProgressProvider> dockProgress;
    std::map<uint64_t, std::pair<uint64_t, uint64_t>> priorNetwork;
    ULONGLONG networkTick = 0;
    ULONGLONG batteryDetailsTick = 0;
    JsonArray batteryDetails;
    HWND relay = nullptr;
    TaskbarPrompts taskbarPrompts, collectingPrompts;
    // One short-lived input target, independent of the taskbar window list.
    // Desktop/tool windows can receive input without being Dock applications.
    WindowInfo inputTarget{};
    DWORD inputThread = 0;
    ULONGLONG inputUntil = 0;
    uint64_t inputGeneration = 0;
    std::atomic<uintptr_t> movingWindow{0};
    HHOOK keyboardHook = nullptr;
    bool winHeld = false, winCombo = false;
    DWORD swallowedChord = 0, capturedChord = 0;
    bool shortcutsSubscribed = false;
    std::atomic<unsigned> shortcutModes{0}; // 1: standalone Win, 2: Win+A, 4: Win+N, 8: Win+Shift+S
    std::atomic<bool> shortcutHookActive{false};
    std::atomic<bool> volumeKeyCapture{false}, volumeKeyHookActive{false};
    unsigned capturedVolumeKeys = 0;
    DesktopShortcutChord desktopChord;
    DesktopShortcutEvents desktopEvents;
    DesktopShortcutRepair<> desktopRepair;
    std::mutex parkingConfiguration;
    std::atomic<bool> parkingActive{false};
    std::atomic<std::shared_ptr<DesktopParking>> desktopParking{};
    std::shared_ptr<DesktopParking> Parking() const {
        return parkingActive.load()?desktopParking.load():nullptr;
    }
    std::array<DesktopShortcutPress,8> desktopPresses{};
    unsigned desktopPressCount=0;
    bool desktopPressOverflow=false,desktopTimerArmed=false;
    std::atomic<bool> desktopShortcutObserverActive{false};
    std::atomic<bool> desktopRepairPending{false};
    std::array<DesktopShortcutForeground,16> desktopForegrounds{};
    unsigned desktopForegroundSerial=0;
    ULONGLONG desktopChordSeen=0;
    void RecoverDesktopTransition(DesktopShortcutForeground const &event,ULONGLONG now);
    void ArmDesktopRepair();
    std::atomic<uint64_t> quickSettingsEpoch{0}, notificationsEpoch{0}, displayEpoch{0};
    DWORD foregroundDelegate;
    bool startHotkeyRegistered = false;
    StartShortcutQueue pendingShortcutModes;
    std::atomic<uint64_t> startKeyDowns{0},startKeyUps{0},startQueued{0},startDelivered{0},startInputFailures{0},startBackupPosted{0},startBackupUsed{0},startQueueFull{0},startStateRecoveries{0},startPassThrough{0};
    unsigned winKeys = 0;
    std::atomic<uint64_t> startMenuEpoch{0},shortcutDelivery{0};
    static LRESULT CALLBACK KeyboardEvent(int, WPARAM, LPARAM);
    std::atomic<bool> wantInput{false}, rawInputActive{false}, shellInputActive{false};
    std::atomic<DWORD> rawInputError{0}, shellInputError{0};
    UINT shellInputMessage = 0, taskbarCreatedMessage = RegisterWindowMessageW(L"TaskbarCreated");
    InputSwitchGesture inputGesture;
    InputCapsCause inputCapsCause;
    unsigned inputSamplesPending = 0;
    bool inputTimerArmed = false;
    void QueueInputSamples();
    std::vector<HWINEVENTHOOK> hooks;
    HPOWERNOTIFY ac = nullptr, battery = nullptr, saver = nullptr;
    HANDLE network = nullptr;
    std::map<HWND, WindowInfo> windows;
    std::map<HWND, WindowInfo> *collecting = nullptr;
    bool systemListeners = false;
    std::atomic<bool> windowSessionEvents{false};
    std::atomic<bool> windowLimitReached{false};
    std::set<HWND> pending;
    bool overflow = false;
    std::mutex gate;
    std::mutex samplingGate;
    std::atomic<bool> wantWindows = false, wantSystem = false;
    std::atomic<unsigned> hookCount{0}, powerCount{0};
    std::atomic<bool> networkActive{false};
    std::atomic<uint64_t> events{0}, enumerations{0}, samples{0};
    mutable std::atomic<uint64_t> identityReadFailures{0};
    uint64_t priorIdle = 0, priorKernel = 0, priorUser = 0, windowGeneration = 0;
    static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);
    static void CALLBACK WindowEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    static void CALLBACK NetworkEvent(PVOID, MIB_IPINTERFACE_ROW *, MIB_NOTIFICATION_TYPE);
    static BOOL CALLBACK Enumerate(HWND, LPARAM);
    void ConfigureOnThread();
    void Refresh();
    void Flush();
    bool ReadWindow(HWND, WindowInfo &, TaskbarPrompt * = nullptr) const;
    void Signal()
    {
        wake->Notify();
    }

  public:
    std::shared_ptr<ChangeState> wake = std::make_shared<ChangeState>();
    Handle &changed = wake->changed;
    Handle &stop = wake->stop;
    explicit Broker(DWORD foregroundDelegate = 0);
    ~Broker();
    void Configure(bool windowsEnabled, bool systemEnabled, bool inputEnabled = false);
    void ConfigureShortcuts(bool enabled);
    void ConfigureVolumeKeys(bool enabled);
    void SetShortcutModes(bool win, bool winA, bool winN, bool winShiftS, std::wstring const& winDDesktop);
    void AppendInputLocks(JsonObject const &input);
    void ConfigureMetrics(bool gpu, bool storage);
    DockProgressProvider &DockProgress() { return *dockProgress; }
    JsonObject Snapshot(bool sampleSystem);
    void AppendDesktopEvents(JsonObject const& result);
    JsonObject Health();
    JsonObject Action(JsonObject const &request);
    WindowInfo ResolveWindow(std::wstring const &id);
    JsonObject CaptureInputTarget(DWORD popupProcess);
    WindowInfo ResolveInputWindow(std::wstring const &id);
    uint64_t Revision() const
    {
        return wake->revision.load();
    }
    bool SystemDemand() const
    {
        return wantSystem.load();
    }
    void ResetChanged()
    {
        std::scoped_lock lock(gate);
        ResetEvent(changed);
    }
    void Pump(HANDLE parent);
    void RequestStop()
    {
        SetEvent(stop);
        PostMessageW(relay, WM_NULL, 0, 0);
    }
};
} // namespace magic::system
