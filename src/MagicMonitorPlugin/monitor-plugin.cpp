#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <iphlpapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using winrt::Windows::Data::Json::JsonArray;
using winrt::Windows::Data::Json::JsonObject;
using winrt::Windows::Data::Json::JsonValue;
using winrt::Windows::Data::Json::JsonValueType;

namespace {

constexpr wchar_t const* kProtocol = L"Magic.ToolbarExtension/1";
constexpr wchar_t const* kExtensionId = L"monitor.hardware";
constexpr wchar_t const* kDisplayName = L"硬件监控";
constexpr wchar_t const* kVersion = L"1.0.0";
constexpr int kHeartbeatSeconds = 5;
constexpr int kTimeoutSeconds = 15;
constexpr uint32_t kMaxFrameBytes = 65536;
constexpr size_t kMaxContentBytes = 32768;

std::string WideToUtf8(std::wstring_view value) {
    if (value.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(std::string_view value) {
    if (value.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), out.data(), needed);
    return out;
}

std::wstring ToLower(std::wstring value) {
    for (auto& ch : value) ch = static_cast<wchar_t>(std::towlower(ch));
    return value;
}

std::wstring RandomHex(size_t byteCount, bool upper) {
    std::vector<uint8_t> bytes(byteCount);
    if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        return {};
    }
    static constexpr wchar_t kLower[] = L"0123456789abcdef";
    static constexpr wchar_t kUpper[] = L"0123456789ABCDEF";
    wchar_t const* digits = upper ? kUpper : kLower;
    std::wstring out;
    out.reserve(byteCount * 2);
    for (uint8_t b : bytes) {
        out.push_back(digits[(b >> 4) & 0x0F]);
        out.push_back(digits[b & 0x0F]);
    }
    return out;
}

bool FixedTimeEquals(std::wstring_view a, std::wstring_view b) {
    if (a.size() != b.size()) return false;
    uint16_t diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<uint16_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

uint64_t FileTimeToU64(FILETIME const& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | static_cast<uint64_t>(ft.dwLowDateTime);
}

std::wstring GetLocalAppData() {
    PWSTR raw = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &raw)) || !raw) return {};
    std::wstring path(raw);
    CoTaskMemFree(raw);
    return path;
}

std::wstring CanonicalPath(std::wstring_view input) {
    if (input.empty()) return {};
    std::wstring in(input);
    HANDLE h = CreateFileW(in.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    std::wstring buf(4096, L'\0');
    DWORD len = GetFinalPathNameByHandleW(h, buf.data(), static_cast<DWORD>(buf.size()), FILE_NAME_NORMALIZED);
    CloseHandle(h);
    if (len == 0 || len >= buf.size()) return {};
    buf.resize(len);
    if (buf.rfind(L"\\\\?\\", 0) == 0) buf.erase(0, 4);
    if (buf.rfind(L"UNC\\", 0) == 0) return {};
    return buf;
}

std::wstring FormatFixed(double value, int decimals) {
    std::wostringstream ss;
    ss << std::fixed << std::setprecision(decimals) << value;
    return ss.str();
}

std::wstring FormatRate(double bytesPerSec) {
    if (!std::isfinite(bytesPerSec) || bytesPerSec < 1024.0) return L"0K";
    if (bytesPerSec < 1024.0 * 1024.0) return FormatFixed(bytesPerSec / 1024.0, 0) + L"K";
    if (bytesPerSec < 1024.0 * 1024.0 * 1024.0) return FormatFixed(bytesPerSec / (1024.0 * 1024.0), 1) + L"M";
    return FormatFixed(bytesPerSec / (1024.0 * 1024.0 * 1024.0), 1) + L"G";
}

struct HardwareSnapshot {
    int cpuPercent = 0;
    int memoryPercent = 0;
    double usedMemoryGb = 0.0;
    double totalMemoryGb = 0.0;
    std::optional<int> gpuPercent;
    std::optional<int> gpuTempC;
    double downloadBytesPerSec = 0.0;
    double uploadBytesPerSec = 0.0;
};

class SystemMetricsCollector {
public:
    SystemMetricsCollector() {
        FILETIME idle{}, kernel{}, user{};
        if (GetSystemTimes(&idle, &kernel, &user)) {
            hasCpuBase_ = true;
            lastIdle_ = FileTimeToU64(idle);
            lastKernel_ = FileTimeToU64(kernel);
            lastUser_ = FileTimeToU64(user);
        }
        OpenGpuPdh();
        LoadNvml();
        lastNetTick_ = std::chrono::steady_clock::now();
    }

    ~SystemMetricsCollector() {
        CloseGpuPdh();
        UnloadNvml();
    }

    SystemMetricsCollector(SystemMetricsCollector const&) = delete;
    SystemMetricsCollector& operator=(SystemMetricsCollector const&) = delete;

    HardwareSnapshot Sample() {
        HardwareSnapshot s;
        s.cpuPercent = SampleCpu();
        SampleMemory(s);
        s.gpuPercent = SampleGpuPercent();
        s.gpuTempC = SampleGpuTemp();
        SampleNetwork(s);
        return s;
    }

private:
    int SampleCpu() {
        FILETIME idle{}, kernel{}, user{};
        if (!GetSystemTimes(&idle, &kernel, &user)) return 0;
        uint64_t curIdle = FileTimeToU64(idle);
        uint64_t curKernel = FileTimeToU64(kernel);
        uint64_t curUser = FileTimeToU64(user);
        if (!hasCpuBase_) {
            hasCpuBase_ = true;
            lastIdle_ = curIdle;
            lastKernel_ = curKernel;
            lastUser_ = curUser;
            return 0;
        }
        uint64_t dIdle = curIdle >= lastIdle_ ? curIdle - lastIdle_ : 0;
        uint64_t dKernel = curKernel >= lastKernel_ ? curKernel - lastKernel_ : 0;
        uint64_t dUser = curUser >= lastUser_ ? curUser - lastUser_ : 0;
        lastIdle_ = curIdle;
        lastKernel_ = curKernel;
        lastUser_ = curUser;
        uint64_t total = dKernel + dUser;
        if (total == 0) return 0;
        uint64_t busy = total > dIdle ? total - dIdle : 0;
        double pct = static_cast<double>(busy) * 100.0 / static_cast<double>(total);
        return std::clamp(static_cast<int>(std::lround(pct)), 0, 100);
    }

    void SampleMemory(HardwareSnapshot& s) {
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        if (!GlobalMemoryStatusEx(&ms)) return;
        s.memoryPercent = std::clamp(static_cast<int>(ms.dwMemoryLoad), 0, 100);
        constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
        s.totalMemoryGb = static_cast<double>(ms.ullTotalPhys) / kGiB;
        uint64_t used = ms.ullTotalPhys > ms.ullAvailPhys ? ms.ullTotalPhys - ms.ullAvailPhys : 0;
        s.usedMemoryGb = static_cast<double>(used) / kGiB;
    }

    void OpenGpuPdh() {
        CloseGpuPdh();
        if (pdhDisabled_) return;
        if (PdhOpenQueryW(nullptr, 0, &pdhQuery_) != ERROR_SUCCESS) {
            pdhQuery_ = nullptr;
            pdhDisabled_ = true;
            return;
        }
        if (PdhAddEnglishCounterW(pdhQuery_, L"\\GPU Engine(*)\\Utilization Percentage", 0, &pdhCounter_) != ERROR_SUCCESS) {
            CloseGpuPdh();
            pdhDisabled_ = true;
            return;
        }
        PdhCollectQueryData(pdhQuery_);
        pdhFailures_ = 0;
    }

    void CloseGpuPdh() {
        if (pdhQuery_) {
            PdhCloseQuery(pdhQuery_);
            pdhQuery_ = nullptr;
            pdhCounter_ = nullptr;
        }
    }

    std::optional<int> SampleGpuPercent() {
        if (pdhDisabled_) return std::nullopt;
        if (!pdhQuery_) {
            OpenGpuPdh();
            if (!pdhQuery_) return std::nullopt;
        }
        PDH_STATUS status = PdhCollectQueryData(pdhQuery_);
        if (status != ERROR_SUCCESS) {
            if (++pdhFailures_ >= 3) OpenGpuPdh();
            return std::nullopt;
        }
        DWORD bufSize = 0;
        DWORD itemCount = 0;
        status = PdhGetFormattedCounterArrayW(pdhCounter_, PDH_FMT_DOUBLE, &bufSize, &itemCount, nullptr);
        if (status != PDH_MORE_DATA || bufSize == 0) {
            if (status != ERROR_SUCCESS && ++pdhFailures_ >= 3) OpenGpuPdh();
            return std::nullopt;
        }
        std::vector<uint8_t> buffer(bufSize);
        auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
        status = PdhGetFormattedCounterArrayW(pdhCounter_, PDH_FMT_DOUBLE, &bufSize, &itemCount, items);
        if (status != ERROR_SUCCESS) {
            if (++pdhFailures_ >= 3) OpenGpuPdh();
            return std::nullopt;
        }
        pdhFailures_ = 0;
        std::map<std::wstring, double> byEngine;
        for (DWORD i = 0; i < itemCount; ++i) {
            DWORD cs = items[i].FmtValue.CStatus;
            if (cs != PDH_CSTATUS_VALID_DATA && cs != PDH_CSTATUS_NEW_DATA) continue;
            double v = items[i].FmtValue.doubleValue;
            if (!std::isfinite(v) || v <= 0.0) continue;
            std::wstring_view name = items[i].szName ? items[i].szName : L"";
            auto pos = name.find(L"engtype_");
            std::wstring key = pos != std::wstring_view::npos ? std::wstring(name.substr(pos)) : L"other";
            byEngine[key] += v;
        }
        double peak = 0.0;
        for (auto const& [_, total] : byEngine) {
            if (total > peak) peak = total;
        }
        return std::clamp(static_cast<int>(std::lround(peak)), 0, 100);
    }

    using NvmlInitFn = int(__cdecl*)();
    using NvmlShutdownFn = int(__cdecl*)();
    using NvmlGetHandleByIndexFn = int(__cdecl*)(unsigned int, void**);
    using NvmlGetTempFn = int(__cdecl*)(void*, unsigned int, unsigned int*);

    void LoadNvml() {
        HMODULE mod = LoadLibraryW(L"nvml.dll");
        if (!mod) {
            wchar_t pf[MAX_PATH]{};
            if (GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH) > 0) {
                fs::path fallback = fs::path(pf) / L"NVIDIA Corporation" / L"NVSMI" / L"nvml.dll";
                mod = LoadLibraryW(fallback.c_str());
            }
        }
        if (!mod) return;
        auto init = reinterpret_cast<NvmlInitFn>(GetProcAddress(mod, "nvmlInit_v2"));
        auto shutdown = reinterpret_cast<NvmlShutdownFn>(GetProcAddress(mod, "nvmlShutdown"));
        auto getHandle = reinterpret_cast<NvmlGetHandleByIndexFn>(GetProcAddress(mod, "nvmlDeviceGetHandleByIndex_v2"));
        auto getTemp = reinterpret_cast<NvmlGetTempFn>(GetProcAddress(mod, "nvmlDeviceGetTemperature"));
        if (!init || !shutdown || !getHandle || !getTemp) {
            FreeLibrary(mod);
            return;
        }
        if (init() != 0) {
            FreeLibrary(mod);
            return;
        }
        void* dev = nullptr;
        if (getHandle(0, &dev) != 0 || !dev) {
            shutdown();
            FreeLibrary(mod);
            return;
        }
        nvml_ = mod;
        nvmlShutdown_ = shutdown;
        nvmlGetTemp_ = getTemp;
        nvmlDevice_ = dev;
    }

    void UnloadNvml() {
        if (nvml_) {
            if (nvmlShutdown_) nvmlShutdown_();
            FreeLibrary(nvml_);
            nvml_ = nullptr;
            nvmlShutdown_ = nullptr;
            nvmlGetTemp_ = nullptr;
            nvmlDevice_ = nullptr;
        }
    }

    std::optional<int> SampleGpuTemp() {
        if (!nvml_ || !nvmlGetTemp_ || !nvmlDevice_) return std::nullopt;
        auto now = std::chrono::steady_clock::now();
        if (hasTempSample_ && (now - lastTempAt_) < std::chrono::seconds(3)) {
            return cachedTemp_;
        }
        unsigned int temp = 0;
        if (nvmlGetTemp_(nvmlDevice_, 0, &temp) == 0 && temp < 150) {
            cachedTemp_ = static_cast<int>(temp);
        } else {
            cachedTemp_.reset();
        }
        hasTempSample_ = true;
        lastTempAt_ = now;
        return cachedTemp_;
    }

    static bool IsVirtualAdapter(std::wstring_view desc) {
        std::wstring lower = ToLower(std::wstring(desc));
        return lower.find(L"hyper-v virtual ethernet") != std::wstring::npos ||
               lower.find(L"vmware virtual ethernet") != std::wstring::npos ||
               lower.find(L"virtualbox host-only") != std::wstring::npos ||
               lower.find(L"wintun") != std::wstring::npos ||
               lower.find(L"tap-windows") != std::wstring::npos ||
               lower.find(L"meta tunnel") != std::wstring::npos ||
               lower.find(L"tunnel") != std::wstring::npos ||
               lower.find(L"loopback") != std::wstring::npos ||
               lower.find(L"wsl") != std::wstring::npos;
    }

    void SampleNetwork(HardwareSnapshot& s) {
        PMIB_IF_TABLE2 table = nullptr;
        if (GetIfTable2(&table) != NO_ERROR || !table) return;
        uint64_t rxPhys = 0, txPhys = 0, rxAny = 0, txAny = 0;
        bool hasPhys = false;
        for (ULONG i = 0; i < table->NumEntries; ++i) {
            auto const& row = table->Table[i];
            if (row.OperStatus != IfOperStatusUp) continue;
            // Skip LWF/QoS/WFP filter layers that mirror the underlying adapter's counters.
            if (row.InterfaceAndOperStatusFlags.FilterInterface) continue;
            if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK ||
                row.Type == IF_TYPE_TUNNEL ||
                row.Type == IF_TYPE_PROP_VIRTUAL) continue;
            rxAny += row.InOctets;
            txAny += row.OutOctets;
            bool isPhysicalType = row.Type == IF_TYPE_ETHERNET_CSMACD || row.Type == IF_TYPE_IEEE80211;
            if (row.InterfaceAndOperStatusFlags.HardwareInterface &&
                isPhysicalType &&
                !IsVirtualAdapter(row.Description)) {
                rxPhys += row.InOctets;
                txPhys += row.OutOctets;
                hasPhys = true;
            }
        }
        FreeMibTable(table);

        uint64_t rx = hasPhys ? rxPhys : rxAny;
        uint64_t tx = hasPhys ? txPhys : txAny;
        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - lastNetTick_).count();
        lastNetTick_ = now;
        if (!hasNetBase_ || dt <= 0.05) {
            hasNetBase_ = true;
            lastRx_ = rx;
            lastTx_ = tx;
            s.downloadBytesPerSec = 0.0;
            s.uploadBytesPerSec = 0.0;
            return;
        }
        uint64_t dRx = rx >= lastRx_ ? rx - lastRx_ : 0;
        uint64_t dTx = tx >= lastTx_ ? tx - lastTx_ : 0;
        lastRx_ = rx;
        lastTx_ = tx;
        s.downloadBytesPerSec = static_cast<double>(dRx) / dt;
        s.uploadBytesPerSec = static_cast<double>(dTx) / dt;
    }

    bool hasCpuBase_ = false;
    uint64_t lastIdle_ = 0, lastKernel_ = 0, lastUser_ = 0;

    PDH_HQUERY pdhQuery_ = nullptr;
    PDH_HCOUNTER pdhCounter_ = nullptr;
    bool pdhDisabled_ = false;
    int pdhFailures_ = 0;

    HMODULE nvml_ = nullptr;
    NvmlShutdownFn nvmlShutdown_ = nullptr;
    NvmlGetTempFn nvmlGetTemp_ = nullptr;
    void* nvmlDevice_ = nullptr;
    bool hasTempSample_ = false;
    std::chrono::steady_clock::time_point lastTempAt_{};
    std::optional<int> cachedTemp_;

    bool hasNetBase_ = false;
    uint64_t lastRx_ = 0, lastTx_ = 0;
    std::chrono::steady_clock::time_point lastNetTick_{};
};

JsonObject MakeRun(std::wstring const& text, bool bold = false) {
    JsonObject run;
    run.Insert(L"text", JsonValue::CreateStringValue(text));
    run.Insert(L"bold", JsonValue::CreateBooleanValue(bold));
    return run;
}

void OpenTaskManager() {
    wchar_t sysDir[MAX_PATH]{};
    UINT n = GetSystemDirectoryW(sysDir, MAX_PATH);
    std::wstring path = (n > 0 && n < MAX_PATH) ? (std::wstring(sysDir) + L"\\taskmgr.exe") : L"taskmgr.exe";
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

JsonObject MakeSegment(std::wstring const& id, std::vector<JsonObject> const& runs,
                       std::wstring const& indicatorSemantic = L"") {
    JsonObject seg;
    seg.Insert(L"id", JsonValue::CreateStringValue(id));
    JsonArray arr;
    for (auto const& r : runs) arr.Append(r);
    seg.Insert(L"runs", arr);
    if (!indicatorSemantic.empty()) {
        JsonObject ind;
        ind.Insert(L"semantic", JsonValue::CreateStringValue(indicatorSemantic));
        ind.Insert(L"size", JsonValue::CreateNumberValue(6));
        seg.Insert(L"indicator", ind);
    }
    seg.Insert(L"clickAction", JsonValue::CreateStringValue(L"open-taskmgr"));
    seg.Insert(L"contextAction", JsonValue::CreateStringValue(L"toggle-mode"));
    return seg;
}

JsonObject BuildContent(HardwareSnapshot const& s, bool compact, bool showDetailOverlay) {
    bool high = s.cpuPercent >= 95 || (s.gpuTempC && *s.gpuTempC >= 90);
    bool warn = s.cpuPercent >= 80 || s.memoryPercent >= 85 ||
                (s.gpuPercent && *s.gpuPercent >= 85) || (s.gpuTempC && *s.gpuTempC >= 80);
    std::wstring semantic = high ? L"busy" : (warn ? L"attention" : L"positive");

    std::wstring gpuText;
    if (s.gpuPercent && s.gpuTempC) {
        gpuText = std::to_wstring(*s.gpuPercent) + L"% · " + std::to_wstring(*s.gpuTempC) + L"°C";
    } else if (s.gpuPercent) {
        gpuText = std::to_wstring(*s.gpuPercent) + L"%";
    } else if (s.gpuTempC) {
        gpuText = std::to_wstring(*s.gpuTempC) + L"°C";
    } else {
        gpuText = L"--";
    }

    JsonArray segments;
    segments.Append(MakeSegment(L"cpu", {MakeRun(L"CPU", true), MakeRun(L" " + std::to_wstring(s.cpuPercent) + L"%")}, semantic));
    segments.Append(MakeSegment(L"mem", {MakeRun(L"内存", true), MakeRun(L" " + std::to_wstring(s.memoryPercent) + L"%")}));
    segments.Append(MakeSegment(L"gpu", {MakeRun(L"GPU", true), MakeRun(L" " + gpuText)}));
    if (!compact) {
        std::wstring netText = L"↓" + FormatRate(s.downloadBytesPerSec) + L"  ↑" + FormatRate(s.uploadBytesPerSec);
        segments.Append(MakeSegment(L"net", {MakeRun(netText)}));
    }

    JsonObject content;
    content.Insert(L"segments", segments);
    if (showDetailOverlay) {
        JsonObject trailing;
        trailing.Insert(L"id", JsonValue::CreateStringValue(L"dismiss-overlay"));
        trailing.Insert(L"label", JsonValue::CreateStringValue(L"关闭"));

        std::wstring detail = L"内存 " + FormatFixed(s.usedMemoryGb, 1) + L"/" + FormatFixed(s.totalMemoryGb, 1) +
                              L" GB · 下载 " + FormatRate(s.downloadBytesPerSec) + L"/s · 上传 " +
                              FormatRate(s.uploadBytesPerSec) + L"/s";
        JsonObject overlay;
        overlay.Insert(L"source", JsonValue::CreateStringValue(L"硬件监控"));
        overlay.Insert(L"text", JsonValue::CreateStringValue(detail));
        overlay.Insert(L"count", JsonValue::CreateNumberValue(1));
        overlay.Insert(L"attention", JsonValue::CreateBooleanValue(semantic != L"positive"));
        overlay.Insert(L"clickAction", JsonValue::CreateStringValue(L"dismiss-overlay"));
        overlay.Insert(L"trailingAction", trailing);
        content.Insert(L"overlay", overlay);
    }
    content.Insert(L"gap", JsonValue::CreateNumberValue(14.0));
    content.Insert(L"maxWidth", JsonValue::CreateNumberValue(560));
    content.Insert(L"blinkPeriodMs", JsonValue::CreateNumberValue(700));
    return content;
}

bool ValidateContent(JsonObject const& content, std::string& error) {
    auto raw = WideToUtf8(content.Stringify());
    if (raw.empty() || raw.size() > kMaxContentBytes) {
        error = "content exceeds 32768 bytes";
        return false;
    }
    auto segs = content.GetNamedArray(L"segments");
    if (segs.Size() < 1 || segs.Size() > 16) {
        error = "segments count out of range";
        return false;
    }
    auto noCtrl = [](std::wstring_view text) {
        for (wchar_t ch : text) {
            if (ch < 0x20 || ch == 0x7F) return false;
        }
        return true;
    };
    for (auto const& sv : segs) {
        auto seg = sv.GetObject();
        auto runs = seg.GetNamedArray(L"runs");
        if (runs.Size() < 1 || runs.Size() > 8) {
            error = "runs count out of range";
            return false;
        }
        for (auto const& rv : runs) {
            auto text = rv.GetObject().GetNamedString(L"text");
            if (text.size() > 256 || !noCtrl(text)) {
                error = "invalid run text";
                return false;
            }
        }
    }
    if (content.HasKey(L"overlay") && content.Lookup(L"overlay").ValueType() == JsonValueType::Object) {
        auto ov = content.GetNamedObject(L"overlay");
        if (!noCtrl(ov.GetNamedString(L"source")) || !noCtrl(ov.GetNamedString(L"text"))) {
            error = "invalid overlay text";
            return false;
        }
    }
    return true;
}

JsonObject MakeFrame(std::wstring const& type, JsonObject const& payload, std::wstring const& requestId = L"") {
    JsonObject frame;
    frame.Insert(L"protocol", JsonValue::CreateStringValue(kProtocol));
    frame.Insert(L"type", JsonValue::CreateStringValue(type));
    if (!requestId.empty()) frame.Insert(L"requestId", JsonValue::CreateStringValue(requestId));
    frame.Insert(L"payload", payload);
    return frame;
}

bool ReadExactOverlapped(HANDLE pipe, void* buf, DWORD count, DWORD timeoutMs, std::atomic<bool> const& stop) {
    auto* out = static_cast<uint8_t*>(buf);
    DWORD done = 0;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (done < count && !stop.load()) {
        auto remain = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if (remain <= 0) return false;
        HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ev) return false;
        OVERLAPPED ov{};
        ov.hEvent = ev;
        DWORD chunk = 0;
        BOOL ok = ReadFile(pipe, out + done, count - done, &chunk, &ov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING) {
                CloseHandle(ev);
                return false;
            }
            DWORD waited = WaitForSingleObject(ev, static_cast<DWORD>(std::min<long long>(remain, 200)));
            while (waited == WAIT_TIMEOUT) {
                if (stop.load()) {
                    CancelIoEx(pipe, &ov);
                    WaitForSingleObject(ev, 500);
                    CloseHandle(ev);
                    return false;
                }
                remain = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
                if (remain <= 0) {
                    CancelIoEx(pipe, &ov);
                    WaitForSingleObject(ev, 500);
                    CloseHandle(ev);
                    return false;
                }
                waited = WaitForSingleObject(ev, static_cast<DWORD>(std::min<long long>(remain, 200)));
            }
            if (waited != WAIT_OBJECT_0 || !GetOverlappedResult(pipe, &ov, &chunk, FALSE)) {
                CloseHandle(ev);
                return false;
            }
        }
        CloseHandle(ev);
        if (chunk == 0) return false;
        done += chunk;
    }
    return done == count;
}

bool WriteExactOverlapped(HANDLE pipe, void const* buf, DWORD count) {
    auto const* src = static_cast<uint8_t const*>(buf);
    DWORD done = 0;
    while (done < count) {
        HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ev) return false;
        OVERLAPPED ov{};
        ov.hEvent = ev;
        DWORD chunk = 0;
        BOOL ok = WriteFile(pipe, src + done, count - done, &chunk, &ov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING) {
                CloseHandle(ev);
                return false;
            }
            DWORD waited = WaitForSingleObject(ev, 3000);
            if (waited != WAIT_OBJECT_0 || !GetOverlappedResult(pipe, &ov, &chunk, FALSE)) {
                CancelIoEx(pipe, &ov);
                CloseHandle(ev);
                return false;
            }
        }
        CloseHandle(ev);
        if (chunk == 0) return false;
        done += chunk;
    }
    return true;
}

bool WriteFrame(HANDLE pipe, JsonObject const& frame, std::mutex& writeMutex) {
    std::string body = WideToUtf8(frame.Stringify());
    if (body.empty() || body.size() > kMaxFrameBytes) return false;
    uint32_t len = static_cast<uint32_t>(body.size());
    std::array<uint8_t, 4> hdr{
        static_cast<uint8_t>(len & 0xFF),
        static_cast<uint8_t>((len >> 8) & 0xFF),
        static_cast<uint8_t>((len >> 16) & 0xFF),
        static_cast<uint8_t>((len >> 24) & 0xFF),
    };
    std::lock_guard<std::mutex> lock(writeMutex);
    return WriteExactOverlapped(pipe, hdr.data(), 4) && WriteExactOverlapped(pipe, body.data(), len);
}

bool ReadFrame(HANDLE pipe, JsonObject& out, DWORD timeoutMs, std::atomic<bool> const& stop) {
    std::array<uint8_t, 4> hdr{};
    if (!ReadExactOverlapped(pipe, hdr.data(), 4, timeoutMs, stop)) return false;
    uint32_t len = static_cast<uint32_t>(hdr[0]) | (static_cast<uint32_t>(hdr[1]) << 8) |
                   (static_cast<uint32_t>(hdr[2]) << 16) | (static_cast<uint32_t>(hdr[3]) << 24);
    if (len == 0 || len > kMaxFrameBytes) return false;
    std::string body(len, '\0');
    if (!ReadExactOverlapped(pipe, body.data(), len, timeoutMs, stop)) return false;
    try {
        out = JsonObject::Parse(Utf8ToWide(body));
        return out.GetNamedString(L"protocol", L"") == kProtocol;
    } catch (...) {
        return false;
    }
}

std::wstring ResolveHostImage(std::wstring const& explicitPath) {
    if (!explicitPath.empty()) return CanonicalPath(explicitPath);
    std::wstring local = GetLocalAppData();
    if (!local.empty()) {
        fs::path regPath = fs::path(local) / L"MagicCommunity" / L"Deployment" / L"installation.json";
        if (fs::exists(regPath)) {
            std::ifstream in(regPath, std::ios::binary);
            std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (!data.empty() && data.size() <= 65536) {
                try {
                    auto obj = JsonObject::Parse(Utf8ToWide(data));
                    auto cd = obj.GetNamedString(L"codeDirectory", L"");
                    if (!cd.empty()) {
                        fs::path cand = fs::path(std::wstring(cd)) / L"MagicCommunity.exe";
                        if (fs::exists(cand)) return CanonicalPath(cand.wstring());
                    }
                } catch (...) {
                }
            }
        }
    }
    fs::path fallback = L"C:\\Program Files\\MagicCommunityDesktop\\MagicCommunity.exe";
    return fs::exists(fallback) ? CanonicalPath(fallback.wstring()) : std::wstring{};
}

bool AllowPeerProcess(DWORD peerPid, DWORD mySessionId, std::wstring const& approvedHost) {
    DWORD peerSession = 0;
    if (!ProcessIdToSessionId(peerPid, &peerSession) || peerSession != mySessionId) return false;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, peerPid);
    if (!proc) return false;
    std::wstring path(32768, L'\0');
    DWORD len = static_cast<DWORD>(path.size());
    BOOL ok = QueryFullProcessImageNameW(proc, 0, path.data(), &len);
    CloseHandle(proc);
    if (!ok || len == 0) return false;
    path.resize(len);
    std::wstring canon = CanonicalPath(path);
    return !canon.empty() && _wcsicmp(canon.c_str(), approvedHost.c_str()) == 0;
}

HANDLE CreateCurrentUserPipe(std::wstring const& fullPipeName) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return INVALID_HANDLE_VALUE;
    DWORD needed = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    std::vector<uint8_t> buf(needed);
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (needed > 0 && GetTokenInformation(token, TokenUser, buf.data(), needed, &needed)) {
        auto* user = reinterpret_cast<TOKEN_USER*>(buf.data());
        LPWSTR sidStr = nullptr;
        if (ConvertSidToStringSidW(user->User.Sid, &sidStr) && sidStr) {
            std::wstring sddl = std::wstring(L"D:(A;;GA;;;") + sidStr + L")";
            ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr);
            LocalFree(sidStr);
        }
    }
    CloseHandle(token);
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = sd;
    sa.bInheritHandle = FALSE;
    HANDLE pipe = CreateNamedPipeW(
        fullPipeName.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1,
        kMaxFrameBytes,
        kMaxFrameBytes,
        0,
        sd ? &sa : nullptr);
    if (sd) LocalFree(sd);
    return pipe;
}

bool IsFullscreenBusy() {
    QUERY_USER_NOTIFICATION_STATE state{};
    if (SUCCEEDED(SHQueryUserNotificationState(&state)) &&
        (state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE)) {
        return true;
    }
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindowVisible(fg) || IsIconic(fg)) return false;
    wchar_t cls[80]{};
    GetClassNameW(fg, cls, 80);
    std::wstring_view name(cls);
    if (name == L"Progman" || name == L"WorkerW" ||
        name == L"Shell_TrayWnd" || name == L"Shell_SecondaryTrayWnd") return false;
    LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
    if (IsZoomed(fg) && (style & WS_CAPTION) == WS_CAPTION) return false;
    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONULL);
    if (!mon) return false;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi)) return false;
    RECT client{};
    if (!GetClientRect(fg, &client)) return false;
    MapWindowPoints(fg, nullptr, reinterpret_cast<POINT*>(&client), 2);
    return client.left <= mi.rcMonitor.left + 2 &&
           client.top <= mi.rcMonitor.top + 2 &&
           client.right >= mi.rcMonitor.right - 2 &&
           client.bottom >= mi.rcMonitor.bottom - 2;
}

int RunValidation() {
    if (FormatRate(0) != L"0K" || FormatRate(153600) != L"150K" ||
        FormatRate(2.0 * 1024.0 * 1024.0) != L"2.0M" ||
        FormatRate(3.0 * 1024.0 * 1024.0 * 1024.0) != L"3.0G") {
        fprintf(stderr, "FormatRate check failed\n");
        return 1;
    }

    SystemMetricsCollector collector;
    (void)collector.Sample();
    Sleep(450);
    auto snap = collector.Sample();

    std::string err;
    for (bool compact : {false, true}) {
        auto c = BuildContent(snap, compact, false);
        if (!ValidateContent(c, err)) {
            fprintf(stderr, "Validate failed: %s\n", err.c_str());
            return 1;
        }
    }
    auto ov = BuildContent(snap, false, true);
    if (!ValidateContent(ov, err)) {
        fprintf(stderr, "Validate overlay failed: %s\n", err.c_str());
        return 1;
    }

    printf("SAMPLE cpu=%d mem=%d gpu=%s temp=%s down=%s up=%s\n",
           snap.cpuPercent,
           snap.memoryPercent,
           snap.gpuPercent ? std::to_string(*snap.gpuPercent).c_str() : "null",
           snap.gpuTempC ? std::to_string(*snap.gpuTempC).c_str() : "null",
           WideToUtf8(FormatRate(snap.downloadBytesPerSec)).c_str(),
           WideToUtf8(FormatRate(snap.uploadBytesPerSec)).c_str());
    printf("VALIDATE_OK\n");
    fflush(stdout);
    return 0;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool validate = false;
    std::wstring hostArg, registryArg;
    for (int i = 1; i < argc; ++i) {
        std::wstring_view arg = argv[i];
        if (arg == L"--validate") validate = true;
        else if (arg == L"--host-image" && i + 1 < argc) hostArg = argv[++i];
        else if (arg == L"--registry" && i + 1 < argc) registryArg = argv[++i];
    }
    if (argv) LocalFree(argv);

    if (validate) return RunValidation();

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\MagicMonitorPlugin-v1");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    std::wstring approvedHost = ResolveHostImage(hostArg);
    if (approvedHost.empty()) {
        CloseHandle(mutex);
        return 0;
    }

    std::wstring registryRoot = registryArg.empty()
                                    ? (fs::path(GetLocalAppData()) / L"MagicCommunity" / L"Extensions" / L"v1").wstring()
                                    : fs::absolute(registryArg).wstring();

    std::wstring sessionId = RandomHex(16, false);
    std::wstring token = RandomHex(32, true);
    std::wstring pipeName = L"MagicToolbarExtension-" + sessionId;
    std::wstring fullPipeName = L"\\\\.\\pipe\\" + pipeName;
    DWORD myPid = GetCurrentProcessId();
    DWORD mySessionId = 0;
    ProcessIdToSessionId(myPid, &mySessionId);

    FILETIME created{}, exited{}, kernel{}, user{};
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    uint64_t createdU64 = FileTimeToU64(created);

    fs::path manifestDir = fs::path(registryRoot) / kExtensionId;
    fs::path manifestPath = manifestDir / L"manifest.json";
    fs::path manifestTmp = manifestPath;
    manifestTmp += L".tmp";

    std::string manifestJson =
        std::string("{\"schemaVersion\":1,\"protocol\":\"") + WideToUtf8(kProtocol) +
        "\",\"id\":\"" + WideToUtf8(kExtensionId) +
        "\",\"displayName\":\"" + WideToUtf8(kDisplayName) +
        "\",\"version\":\"" + WideToUtf8(kVersion) +
        "\",\"surface\":\"toolbar\",\"pipeName\":\"" + WideToUtf8(pipeName) +
        "\",\"sessionId\":\"" + WideToUtf8(sessionId) +
        "\",\"token\":\"" + WideToUtf8(token) +
        "\",\"providerPid\":" + std::to_string(myPid) +
        ",\"providerCreated\":" + std::to_string(createdU64) +
        ",\"heartbeatSeconds\":" + std::to_string(kHeartbeatSeconds) +
        ",\"timeoutSeconds\":" + std::to_string(kTimeoutSeconds) + "}";

    std::atomic<bool> stop{false};
    std::mutex stateMutex;
    std::mutex writeMutex;
    std::atomic<HANDLE> activePipe{INVALID_HANDLE_VALUE};
    bool compact = false;
    bool showDetail = false;
    int64_t revision = 0;
    std::string lastContentJson;
    JsonObject latestSnapshot;
    bool hasSnapshot = false;
    bool granted = false;

    auto publish = [&](HardwareSnapshot const& snap, bool force) {
        JsonObject content = BuildContent(snap, compact, showDetail);
        std::string err;
        if (!ValidateContent(content, err)) return;
        std::string serialized = WideToUtf8(content.Stringify());
        JsonObject frame;
        HANDLE pipe = INVALID_HANDLE_VALUE;
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            if (!force && serialized == lastContentJson) return;
            lastContentJson = serialized;
            JsonObject payload;
            payload.Insert(L"revision", JsonValue::CreateNumberValue(static_cast<double>(++revision)));
            payload.Insert(L"content", content);
            latestSnapshot = payload;
            hasSnapshot = true;
            pipe = activePipe.load();
            if (pipe == INVALID_HANDLE_VALUE) return;
            frame = MakeFrame(L"snapshot", payload);
        }
        WriteFrame(pipe, frame, writeMutex);
    };

    SystemMetricsCollector collector;
    HardwareSnapshot lastSnap = collector.Sample();
    publish(lastSnap, true);

    std::error_code ec;
    fs::create_directories(manifestDir, ec);
    {
        std::ofstream out(manifestTmp, std::ios::binary | std::ios::trunc);
        out.write(manifestJson.data(), static_cast<std::streamsize>(manifestJson.size()));
    }
    MoveFileExW(manifestTmp.c_str(), manifestPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);

    std::thread sampler([&]() {
        bool wasFullscreen = false;
        while (!stop.load()) {
            int sleepTicks = wasFullscreen ? 25 : 15;
            for (int i = 0; i < sleepTicks && !stop.load(); ++i) Sleep(100);
            if (stop.load()) break;
            if (IsFullscreenBusy()) {
                wasFullscreen = true;
                continue;
            }
            if (wasFullscreen) {
                wasFullscreen = false;
            }
            HardwareSnapshot snap = collector.Sample();
            {
                std::lock_guard<std::mutex> lock(stateMutex);
                lastSnap = snap;
            }
            publish(snap, false);
        }
    });

    while (!stop.load()) {
        HANDLE pipe = CreateCurrentUserPipe(fullPipeName);
        if (pipe == INVALID_HANDLE_VALUE) {
            Sleep(500);
            continue;
        }
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        BOOL connected = ConnectNamedPipe(pipe, &ov);
        if (!connected) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                while (!stop.load()) {
                    DWORD w = WaitForSingleObject(ov.hEvent, 250);
                    if (w == WAIT_OBJECT_0) {
                        DWORD dummy = 0;
                        connected = GetOverlappedResult(pipe, &ov, &dummy, FALSE);
                        break;
                    }
                }
                if (stop.load()) {
                    CancelIoEx(pipe, &ov);
                    CloseHandle(ov.hEvent);
                    CloseHandle(pipe);
                    break;
                }
            } else if (err == ERROR_PIPE_CONNECTED) {
                connected = TRUE;
            }
        }
        CloseHandle(ov.hEvent);

        if (!connected) {
            CloseHandle(pipe);
            continue;
        }

        ULONG peerPid = 0;
        if (!GetNamedPipeClientProcessId(pipe, &peerPid) || !AllowPeerProcess(peerPid, mySessionId, approvedHost)) {
            DisconnectNamedPipe(pipe);
            CloseHandle(pipe);
            continue;
        }

        JsonObject first;
        if (!ReadFrame(pipe, first, 3000, stop) ||
            first.GetNamedString(L"type", L"") != L"hello" ||
            first.GetNamedString(L"requestId", L"").empty()) {
            DisconnectNamedPipe(pipe);
            CloseHandle(pipe);
            continue;
        }

        auto hello = first.GetNamedObject(L"payload", JsonObject{});
        if (hello.GetNamedString(L"extensionId", L"") != kExtensionId ||
            hello.GetNamedString(L"sessionId", L"") != sessionId ||
            !FixedTimeEquals(hello.GetNamedString(L"token", L""), token)) {
            DisconnectNamedPipe(pipe);
            CloseHandle(pipe);
            continue;
        }

        {
            std::lock_guard<std::mutex> lock(stateMutex);
            activePipe.store(pipe);
            granted = false;
        }

        JsonObject welcomePayload;
        welcomePayload.Insert(L"extensionId", JsonValue::CreateStringValue(kExtensionId));
        welcomePayload.Insert(L"heartbeatSeconds", JsonValue::CreateNumberValue(kHeartbeatSeconds));
        welcomePayload.Insert(L"timeoutSeconds", JsonValue::CreateNumberValue(kTimeoutSeconds));
        bool alive = WriteFrame(pipe, MakeFrame(L"welcome", welcomePayload, std::wstring(first.GetNamedString(L"requestId"))), writeMutex);

        if (alive) {
            JsonObject snapFrame;
            bool sendSnap = false;
            {
                std::lock_guard<std::mutex> lock(stateMutex);
                if (hasSnapshot) {
                    snapFrame = MakeFrame(L"snapshot", latestSnapshot);
                    sendSnap = true;
                }
            }
            if (sendSnap) alive = WriteFrame(pipe, snapFrame, writeMutex);
        }

        while (alive && !stop.load()) {
            JsonObject frame;
            if (!ReadFrame(pipe, frame, static_cast<DWORD>(kTimeoutSeconds * 1000), stop)) break;
            auto type = frame.GetNamedString(L"type", L"");
            auto reqId = frame.GetNamedString(L"requestId", L"");
            if (reqId.empty()) break;

            bool ok = false;
            std::wstring reason;
            if (type == L"ping") {
                ok = true;
            } else if (type == L"host-state") {
                auto payload = frame.GetNamedObject(L"payload", JsonObject{});
                bool mounted = payload.GetNamedBoolean(L"mounted", false);
                bool visible = payload.GetNamedBoolean(L"visible", false);
                if (visible && !mounted) break;
                {
                    std::lock_guard<std::mutex> lock(stateMutex);
                    granted = mounted;
                }
                ok = true;
            } else if (type == L"action") {
                auto payload = frame.GetNamedObject(L"payload", JsonObject{});
                int64_t actRev = static_cast<int64_t>(payload.GetNamedNumber(L"revision", -1));
                auto actId = payload.GetNamedString(L"id", L"");
                HardwareSnapshot snapCopy;
                bool validAction = false;
                bool openTaskMgr = false;
                {
                    std::lock_guard<std::mutex> lock(stateMutex);
                    if (granted && actRev == revision) {
                        if (actId == L"open-taskmgr") {
                            openTaskMgr = true;
                            validAction = true;
                        } else if (actId == L"toggle-mode") {
                            compact = !compact;
                            validAction = true;
                        } else if (actId == L"show-detail") {
                            showDetail = true;
                            validAction = true;
                        } else if (actId == L"dismiss-overlay") {
                            showDetail = false;
                            validAction = true;
                        }
                        snapCopy = lastSnap;
                    }
                }
                if (validAction) {
                    if (openTaskMgr) OpenTaskManager();
                    else publish(snapCopy, true);
                    ok = true;
                } else {
                    reason = L"stale-or-unoffered-action";
                }
            } else {
                reason = L"unsupported-message";
            }

            JsonObject ack;
            ack.Insert(L"ok", JsonValue::CreateBooleanValue(ok));
            if (!reason.empty()) ack.Insert(L"reason", JsonValue::CreateStringValue(reason));
            else ack.Insert(L"reason", JsonValue::CreateNullValue());
            alive = WriteFrame(pipe, MakeFrame(L"ack", ack, std::wstring(reqId)), writeMutex);
        }

        {
            std::lock_guard<std::mutex> lock(stateMutex);
            activePipe.store(INVALID_HANDLE_VALUE);
            granted = false;
        }
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
    }

    stop.store(true);
    if (sampler.joinable()) sampler.join();

    // Only delete our own manifest if its sessionId matches.
    if (fs::exists(manifestPath)) {
        std::ifstream in(manifestPath, std::ios::binary);
        std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        try {
            auto obj = JsonObject::Parse(Utf8ToWide(data));
            if (obj.GetNamedString(L"sessionId", L"") == sessionId) {
                fs::remove(manifestPath, ec);
            }
        } catch (...) {
        }
    }
    CloseHandle(mutex);
    return 0;
}
