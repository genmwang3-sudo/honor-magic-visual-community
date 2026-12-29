#include "dock-progress.h"
#include <UIAutomation.h>
#include <commctrl.h>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cwchar>
#include <optional>

namespace magic::system
{
namespace
{
using Clock = std::chrono::steady_clock;
constexpr auto SampleInterval = std::chrono::milliseconds(400);
constexpr size_t PendingLimit = 96, ProgressLimit = 24, DiscoveryBatch = 6;

enum class ProgressState { Normal, Paused, Error, Indeterminate };

struct Reading
{
    int percent = 0;
    ProgressState state = ProgressState::Normal;
    bool operator==(Reading const &) const = default;
};

struct Sample
{
    HWND window{};
    DWORD pid{};
    uint64_t processCreated{};
    std::wstring executable;
    Reading progress;
    bool operator==(Sample const &) const = default;
};

bool HasClass(HWND window, wchar_t const *expected)
{
    wchar_t name[72]{};
    return GetClassNameW(window, name, ARRAYSIZE(name)) && wcscmp(name, expected) == 0;
}

bool Dialog(HWND window)
{
    return HasClass(window, L"OperationStatusWindow") || HasClass(window, L"#32770");
}

bool Candidate(HWND window)
{
    if (!window || !IsWindowVisible(window) || window == GetShellWindow() ||
        HasClass(window, L"Shell_TrayWnd") || HasClass(window, L"Shell_SecondaryTrayWnd"))
        return false;
    DWORD cloaked = 0, pid = 0;
    GetWindowThreadProcessId(window, &pid);
    DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    return pid && pid != GetCurrentProcessId() && !cloaked &&
           (!(GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) || Dialog(window));
}

std::optional<LRESULT> ControlMessage(HWND control, UINT message, WPARAM wParam = 0)
{
    DWORD_PTR result{};
    // PBM_GETRANGE with no output pointer is safe across processes.
    if (!SendMessageTimeoutW(control, message, wParam, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 40, &result))
        return std::nullopt;
    return static_cast<LRESULT>(result);
}

std::optional<Reading> Range(double value, double minimum, double maximum, ProgressState state = ProgressState::Normal)
{
    double extent = maximum - minimum;
    if (!std::isfinite(value) || !std::isfinite(extent) || extent <= 0)
        return std::nullopt;
    double fraction = (std::clamp(value, minimum, maximum) - minimum) / extent;
    return Reading{static_cast<int>(std::lround(100 * fraction)), state};
}

std::optional<Reading> ReadStandardControl(HWND control)
{
    if (!IsWindowVisible(control)) return std::nullopt;
    if (GetWindowLongPtrW(control, GWL_STYLE) & PBS_MARQUEE)
        return Reading{0, ProgressState::Indeterminate};
    auto value = ControlMessage(control, PBM_GETPOS);
    if (!value) return std::nullopt;
    auto minimum = ControlMessage(control, PBM_GETRANGE, TRUE);
    auto maximum = ControlMessage(control, PBM_GETRANGE, FALSE);
    if (!minimum || !maximum) return std::nullopt;
    auto state = ControlMessage(control, PBM_GETSTATE);
    return Range(static_cast<int>(*value), static_cast<int>(*minimum), static_cast<int>(*maximum),
        state == PBST_ERROR ? ProgressState::Error : state == PBST_PAUSED ? ProgressState::Paused : ProgressState::Normal);
}

HWND FindStandardControl(HWND window)
{
    HWND control = nullptr;
    EnumChildWindows(window, [](HWND child, LPARAM output) -> BOOL {
        if (!IsWindowVisible(child) || !HasClass(child, PROGRESS_CLASSW)) return TRUE;
        *reinterpret_cast<HWND *>(output) = child;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&control));
    return control;
}

class DialogReader
{
    winrt::com_ptr<IUIAutomation> automation;
    winrt::com_ptr<IUIAutomationCondition> progressBar;
    winrt::com_ptr<IUIAutomationCacheRequest> cache;
    bool initialized = false, available = false;
    static std::optional<double> CachedNumber(IUIAutomationElement *element, PROPERTYID property)
    {
        VARIANT value{};
        std::optional<double> result;
        if (SUCCEEDED(element->GetCachedPropertyValueEx(property, TRUE, &value)) && value.vt == VT_R8)
            result = value.dblVal;
        VariantClear(&value);
        return result;
    }
    bool Initialize()
    {
        if (initialized) return available;
        initialized = true;
        try
        {
            winrt::check_hresult(CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER,
                __uuidof(IUIAutomation), automation.put_void()));
            auto settings = automation.as<IUIAutomation2>();
            winrt::check_hresult(settings->put_AutoSetFocus(FALSE));
            winrt::check_hresult(settings->put_ConnectionTimeout(180));
            winrt::check_hresult(settings->put_TransactionTimeout(180));

            VARIANT type{};
            type.vt = VT_I4;
            type.lVal = UIA_ProgressBarControlTypeId;
            winrt::check_hresult(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, type, progressBar.put()));
            winrt::check_hresult(automation->CreateCacheRequest(cache.put()));
            winrt::check_hresult(cache->put_AutomationElementMode(AutomationElementMode_None));
            for (auto property : {UIA_RangeValueValuePropertyId, UIA_RangeValueMinimumPropertyId, UIA_RangeValueMaximumPropertyId})
                winrt::check_hresult(cache->AddProperty(property));
            available = true;
        }
        catch (winrt::hresult_error const &) { }
        return available;
    }
public:
    std::optional<Reading> Read(HWND window)
    {
        if (!Initialize()) return std::nullopt;
        winrt::com_ptr<IUIAutomationElement> root, element;
        if (FAILED(automation->ElementFromHandle(window, root.put())) || !root ||
            FAILED(root->FindFirstBuildCache(TreeScope_Descendants, progressBar.get(), cache.get(), element.put())) || !element)
            return std::nullopt;
        const auto value = CachedNumber(element.get(), UIA_RangeValueValuePropertyId);
        const auto minimum = CachedNumber(element.get(), UIA_RangeValueMinimumPropertyId);
        const auto maximum = CachedNumber(element.get(), UIA_RangeValueMaximumPropertyId);
        if (value && minimum && maximum) return Range(*value, *minimum, *maximum);
        return Reading{0, ProgressState::Indeterminate};
    }
};

struct Task
{
    HWND control = nullptr;
    Sample sample;
};

std::optional<Reading> ReadTask(HWND window, HWND &control, DialogReader *dialogs)
{
    if (!control || !IsChild(window, control) || !IsWindowVisible(control) || !HasClass(control, PROGRESS_CLASSW))
        control = FindStandardControl(window);
    if (control) return ReadStandardControl(control);
    // Only inspect bounded dialog trees. Large app surfaces and browser pages are not traversed.
    return dialogs && Dialog(window) ? dialogs->Read(window) : std::nullopt;
}

std::optional<Task> Discover(HWND window, DialogReader *dialogs)
{
    if (!Candidate(window)) return std::nullopt;
    Task task;
    auto reading = ReadTask(window, task.control, dialogs);
    if (!reading) return std::nullopt;
    DWORD pid = 0, ownerPid = 0;
    GetWindowThreadProcessId(window, &pid);
    HWND owner = GetAncestor(window, GA_ROOTOWNER);
    GetWindowThreadProcessId(owner, &ownerPid);
    if (!owner || ownerPid != pid || !IsWindowVisible(owner)) owner = window;
    Handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    if (!process.value) return std::nullopt;
    try { task.sample = {owner, pid, Created(process), Image(process), *reading}; }
    catch (winrt::hresult_error const &) { return std::nullopt; }
    return task;
}
} // namespace

struct DockProgressProvider::Impl
{
    std::shared_ptr<ChangeState> changes;
    std::mutex lifecycle, gate;
    std::condition_variable wake;
    std::atomic<bool> enabled = false;
    std::thread worker;
    std::set<HWND> pending;
    std::vector<Sample> snapshot;

    explicit Impl(std::shared_ptr<ChangeState> state) : changes(std::move(state)) {}

    void Queue(HWND window)
    {
        std::scoped_lock lock(gate);
        if (enabled && pending.size() < PendingLimit && pending.insert(window).second) wake.notify_one();
    }

    void Publish(std::map<HWND, Task> const &active)
    {
        std::vector<Sample> next;
        for (auto const &[window, task] : active) next.push_back(task.sample);
        std::scoped_lock lock(gate);
        if (next == snapshot) return;
        snapshot = std::move(next);
        changes->Notify(DockProgressProvider::Topic);
    }

    void Run()
    {
        HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        struct Uninitialize { bool ready; ~Uninitialize() { if (ready) CoUninitialize(); } } uninitialize{SUCCEEDED(apartment)};
        DialogReader dialogs;
        auto *reader = uninitialize.ready ? &dialogs : nullptr;

        EnumWindows([](HWND window, LPARAM param) -> BOOL {
            if (IsWindowVisible(window)) reinterpret_cast<Impl *>(param)->Queue(window);
            return TRUE;
        }, reinterpret_cast<LPARAM>(this));

        std::map<HWND, Task> active;
        auto nextSample = Clock::now() + SampleInterval;
        while (enabled)
        {
            std::vector<HWND> discoveries;
            {
                std::unique_lock lock(gate);
                auto ready = [&] { return !enabled || !pending.empty(); };
                if (active.empty()) wake.wait(lock, ready);
                else wake.wait_until(lock, nextSample, ready);
                if (!enabled) break;
                while (!pending.empty() && discoveries.size() < DiscoveryBatch)
                {
                    auto first = pending.begin();
                    discoveries.push_back(*first);
                    pending.erase(first);
                }
            }

            if (Clock::now() >= nextSample)
            {
                for (auto task = active.begin(); task != active.end() && enabled; )
                {
                    auto window = task->first;
                    auto &entry = task->second;
                    DWORD pid{};
                    GetWindowThreadProcessId(window, &pid);
                    auto reading = pid == entry.sample.pid && Candidate(window) ?
                        ReadTask(window, entry.control, reader) : std::nullopt;
                    if (!reading) task = active.erase(task);
                    else { entry.sample.progress = *reading; ++task; }
                }
                nextSample = Clock::now() + SampleInterval;
            }

            const bool wasIdle = active.empty();
            for (auto window : discoveries)
            {
                if (!enabled || active.size() >= ProgressLimit) break;
                if (!active.contains(window))
                    if (auto task = Discover(window, reader)) active.emplace(window, std::move(*task));
            }
            if (wasIdle && !active.empty()) nextSample = Clock::now() + SampleInterval;
            if (enabled) Publish(active);
        }
    }

    void SetEnabled(bool requested)
    {
        std::scoped_lock lock(lifecycle);
        if (requested == enabled) return;
        if (requested)
        {
            enabled = true;
            try { worker = std::thread([this] { Run(); }); }
            catch (...) { enabled = false; throw; }
        }
        else
        {
            // Serialize the condition change with the worker's transition into wait.
            {
                std::scoped_lock pendingLock(gate);
                enabled = false;
            }
            wake.notify_one();
            if (worker.joinable()) worker.join();
            std::scoped_lock pendingLock(gate);
            pending.clear();
            snapshot.clear();
        }
    }
};

DockProgressProvider::DockProgressProvider(std::shared_ptr<ChangeState> state) : impl(std::make_unique<Impl>(std::move(state))) {}
DockProgressProvider::~DockProgressProvider() { impl->SetEnabled(false); }

JsonObject DockProgressProvider::Subscribe(bool enabled)
{
    impl->SetEnabled(enabled);
    JsonObject result;
    Flag(result, L"available", true);
    Flag(result, L"subscribed", impl->enabled);
    return result;
}

void DockProgressProvider::Observe(DWORD event, HWND window)
{
    if (!impl->enabled) return;
    if (event == EVENT_OBJECT_NAMECHANGE)
    {
        if (!HasClass(window, L"OperationStatusWindow")) return;
    }
    else if (event != EVENT_OBJECT_SHOW && event != EVENT_SYSTEM_FOREGROUND && event != EVENT_OBJECT_UNCLOAKED)
        return;
    HWND root = GetAncestor(window, GA_ROOT);
    if (root && (root == window || HasClass(window, PROGRESS_CLASSW))) impl->Queue(root);
}

JsonObject DockProgressProvider::Read() const
{
    JsonArray samples;
    std::scoped_lock lock(impl->gate);
    for (auto const &value : impl->snapshot)
    {
        JsonObject row;
        Text(row, L"hwnd", std::to_wstring(reinterpret_cast<uintptr_t>(value.window)));
        Number(row, L"pid", value.pid);
        Text(row, L"processCreated", std::to_wstring(value.processCreated));
        Text(row, L"executable", value.executable);
        Number(row, L"fraction", value.progress.percent / 100.0);
        auto state = value.progress.state;
        Text(row, L"state", state == ProgressState::Indeterminate ? L"indeterminate" :
             state == ProgressState::Paused ? L"paused" : state == ProgressState::Error ? L"error" : L"normal");
        samples.Append(row);
    }
    JsonObject result;
    result.Insert(L"operations", samples);
    return result;
}
} // namespace magic::system
