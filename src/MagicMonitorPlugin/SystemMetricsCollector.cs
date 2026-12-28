using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Net.NetworkInformation;
using System.Runtime.InteropServices;

namespace MagicMonitorPlugin;

internal sealed record HardwareSnapshot(
    int CpuPercent,
    int MemoryPercent,
    double UsedMemoryGb,
    double TotalMemoryGb,
    int? GpuPercent,
    int? GpuTempC,
    double DownloadBytesPerSec,
    double UploadBytesPerSec);

// User-mode counters only: no kernel driver, no admin rights, no WMI. A source
// the OS or hardware does not provide degrades to null/0 instead of failing.
internal sealed class SystemMetricsCollector : IDisposable
{
    private const double Gib = 1024.0 * 1024.0 * 1024.0;
    private const string GpuCounterPath = @"\GPU Engine(*)\Utilization Percentage";
    private const string EngineMarker = "engtype_";
    private const uint PdhFmtDouble = 0x00000200;
    private const uint PdhCstatusNewData = 1; // valid items carry VALID_DATA (0) or NEW_DATA (1)
    private const int PdhMoreData = unchecked((int)0x800007D2);
    private const int GpuReopenAfterFailures = 3;
    private const double TemperatureIntervalSeconds = 3.0;

    private readonly Stopwatch clock = Stopwatch.StartNew();
    private ulong idleTicks, kernelTicks, userTicks;
    private int cpuPercent;
    private MemoryStatusEx memory;
    private nint gpuQuery, gpuCounter;
    private int gpuFailures;
    private bool gpuUnavailable;
    private nint nvmlLibrary;
    private NvmlSession? nvml;
    private double lastTemperatureAt = double.NegativeInfinity;
    private int? lastTemperature;
    private ulong lastBytesReceived, lastBytesSent;
    private double lastNetworkAt;
    private bool networkPrimed;
    private bool disposed;

    public SystemMetricsCollector()
    {
        ReadCpuTimes(out idleTicks, out kernelTicks, out userTicks);
        ReadMemory();
        OpenGpuQuery();
        LoadNvml();
    }

    internal HardwareSnapshot Sample()
    {
        var (received, sent) = ReadNetworkTotals();
        double now = clock.Elapsed.TotalSeconds;
        double download = 0, upload = 0;
        // Counters only grow per adapter; a drop means an adapter reset or went away, so re-baseline.
        if (networkPrimed && received >= lastBytesReceived && sent >= lastBytesSent && now > lastNetworkAt)
        {
            download = (received - lastBytesReceived) / (now - lastNetworkAt);
            upload = (sent - lastBytesSent) / (now - lastNetworkAt);
        }
        lastBytesReceived = received; lastBytesSent = sent; lastNetworkAt = now; networkPrimed = true;

        ReadMemory();
        return new HardwareSnapshot(
            SampleCpu(),
            (int)Math.Clamp((int)memory.MemoryLoad, 0, 100),
            (memory.TotalPhysical - memory.AvailablePhysical) / Gib,
            memory.TotalPhysical / Gib,
            SampleGpu(),
            SampleGpuTemperature(),
            download,
            upload);
    }

    public void Dispose()
    {
        if (disposed) return;
        disposed = true;
        if (gpuQuery != 0) { PdhCloseQuery(gpuQuery); gpuQuery = 0; gpuCounter = 0; }
        ReleaseNvml();
    }

    private static bool ReadCpuTimes(out ulong idle, out ulong kernel, out ulong user)
    {
        if (!GetSystemTimes(out FileTime idleStamp, out FileTime kernelStamp, out FileTime userStamp))
        {
            idle = 0; kernel = 0; user = 0;
            return false;
        }
        idle = idleStamp.Value; kernel = kernelStamp.Value; user = userStamp.Value;
        return true;
    }

    private int SampleCpu()
    {
        if (!ReadCpuTimes(out ulong idle, out ulong kernel, out ulong user)) return cpuPercent;
        ulong idleDelta = idle - idleTicks;
        ulong total = (kernel - kernelTicks) + (user - userTicks);
        idleTicks = idle; kernelTicks = kernel; userTicks = user;
        // Kernel time includes idle time, so busy = kernel + user - idle.
        ulong busy = total >= idleDelta ? total - idleDelta : 0;
        if (total > 0) cpuPercent = (int)Math.Clamp(Math.Round(busy * 100.0 / total), 0, 100);
        return cpuPercent;
    }

    private void ReadMemory()
    {
        var status = new MemoryStatusEx { Length = (uint)Marshal.SizeOf<MemoryStatusEx>() };
        if (GlobalMemoryStatusEx(ref status)) memory = status;
    }

    private void OpenGpuQuery()
    {
        gpuQuery = 0; gpuCounter = 0; gpuFailures = 0;
        if (PdhOpenQueryW(null, 0, out nint query) != 0) { gpuUnavailable = true; return; }
        // Rate counters need two collections; the first one is only the baseline.
        if (PdhAddEnglishCounterW(query, GpuCounterPath, 0, out nint counter) == 0 && PdhCollectQueryData(query) == 0)
        {
            gpuQuery = query; gpuCounter = counter;
            return;
        }
        PdhCloseQuery(query);
        gpuUnavailable = true;
    }

    private int? SampleGpu()
    {
        if (gpuUnavailable) return null;
        if (PdhCollectQueryData(gpuQuery) != 0 || !TryReadGpu(out int? percent))
        {
            // GPU processes come and go; a wildcard counter set left stale by that only recovers when reopened.
            if (++gpuFailures >= GpuReopenAfterFailures) OpenGpuQuery();
            return null;
        }
        gpuFailures = 0;
        return percent;
    }

    private bool TryReadGpu(out int? percent)
    {
        percent = null;
        uint size = 0;
        if (PdhGetFormattedCounterArrayW(gpuCounter, PdhFmtDouble, ref size, out _, 0) is not (0 or PdhMoreData)) return false;
        if (size == 0) { percent = 0; return true; }
        nint buffer = Marshal.AllocHGlobal((nint)size);
        try
        {
            if (PdhGetFormattedCounterArrayW(gpuCounter, PdhFmtDouble, ref size, out uint count, buffer) != 0) return false;
            int stride = Marshal.SizeOf<PdhFmtCounterValueItemW>();
            var engines = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
            for (int i = 0; i < count; i++)
            {
                var item = Marshal.PtrToStructure<PdhFmtCounterValueItemW>(buffer + i * stride);
                double value = item.FmtValue.DoubleValue;
                if (item.FmtValue.CStatus > PdhCstatusNewData || !double.IsFinite(value) || value <= 0) continue;
                string engine = EngineOf(item.Name);
                engines[engine] = engines.GetValueOrDefault(engine) + value;
            }
            // Sum per engine (closest to Task Manager's GPU total), then report the busiest engine.
            if (count == 0) percent = 0;
            else if (engines.Count > 0) percent = (int)Math.Clamp(Math.Round(engines.Values.Max()), 0, 100);
            return true;
        }
        finally { Marshal.FreeHGlobal(buffer); }
    }

    private static string EngineOf(nint name)
    {
        // Instance names look like pid_1234_luid_0x..._0x..._phys_0_eng_0_engtype_3D.
        string instance = Marshal.PtrToStringUni(name) ?? "";
        int at = instance.LastIndexOf(EngineMarker, StringComparison.Ordinal);
        return at < 0 ? instance : instance[(at + EngineMarker.Length)..];
    }

    private void LoadNvml()
    {
        string legacyPath = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "NVIDIA Corporation", "NVSMI", "nvml.dll");
        if (!NativeLibrary.TryLoad("nvml.dll", out nvmlLibrary) && !NativeLibrary.TryLoad(legacyPath, out nvmlLibrary)) { nvmlLibrary = 0; return; }
        if (TryExport("nvmlInit_v2", out NvmlInit? init) && TryExport("nvmlShutdown", out NvmlShutdown? shutdown) &&
            TryExport("nvmlDeviceGetHandleByIndex_v2", out NvmlDeviceGetHandleByIndex? getHandle) &&
            TryExport("nvmlDeviceGetTemperature", out NvmlDeviceGetTemperature? getTemperature) && init() == 0)
        {
            if (getHandle(0, out nint device) == 0) { nvml = new NvmlSession(shutdown, getTemperature, device); return; }
            shutdown();
        }
        ReleaseNvml();
    }

    private void ReleaseNvml()
    {
        if (nvml is { } session) session.Shutdown();
        nvml = null;
        if (nvmlLibrary == 0) return;
        NativeLibrary.Free(nvmlLibrary);
        nvmlLibrary = 0;
    }

    private bool TryExport<T>(string name, [NotNullWhen(true)] out T? function) where T : Delegate
    {
        if (!NativeLibrary.TryGetExport(nvmlLibrary, name, out nint symbol)) { function = null; return false; }
        function = Marshal.GetDelegateForFunctionPointer<T>(symbol);
        return true;
    }

    private int? SampleGpuTemperature()
    {
        if (nvml is not { } session) return null;
        double now = clock.Elapsed.TotalSeconds;
        // NVML calls can wake a sleeping discrete GPU; keep them to one per interval.
        if (now - lastTemperatureAt < TemperatureIntervalSeconds) return lastTemperature;
        lastTemperatureAt = now;
        lastTemperature = session.GetTemperature(session.Device, 0, out uint celsius) == 0 ? (int)celsius : null;
        return lastTemperature;
    }

    private static (ulong Received, ulong Sent) ReadNetworkTotals()
    {
        ulong received = 0, sent = 0;
        try
        {
            foreach (NetworkInterface adapter in NetworkInterface.GetAllNetworkInterfaces())
            {
                if (adapter.OperationalStatus != OperationalStatus.Up ||
                    adapter.NetworkInterfaceType is NetworkInterfaceType.Loopback or NetworkInterfaceType.Tunnel) continue;
                try
                {
                    IPInterfaceStatistics statistics = adapter.GetIPStatistics();
                    received += (ulong)statistics.BytesReceived;
                    sent += (ulong)statistics.BytesSent;
                }
                catch (NetworkInformationException) { }
            }
        }
        catch (NetworkInformationException) { }
        return (received, sent);
    }

    private sealed record NvmlSession(NvmlShutdown Shutdown, NvmlDeviceGetTemperature GetTemperature, nint Device);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NvmlInit();
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NvmlShutdown();
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NvmlDeviceGetHandleByIndex(uint index, out nint device);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NvmlDeviceGetTemperature(nint device, uint sensorType, out uint temperature);

    [StructLayout(LayoutKind.Sequential)]
    private struct FileTime
    {
        public uint Low;
        public uint High;
        public ulong Value => ((ulong)High << 32) | Low;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MemoryStatusEx
    {
        public uint Length;
        public uint MemoryLoad;
        public ulong TotalPhysical, AvailablePhysical, TotalPageFile, AvailablePageFile, TotalVirtual, AvailableVirtual, AvailableExtendedVirtual;
    }

    // DWORD CStatus, 4 bytes of padding, then the union (double is the widest member).
    [StructLayout(LayoutKind.Explicit, Size = 16)]
    private struct PdhFmtCounterValue
    {
        [FieldOffset(0)] public uint CStatus;
        [FieldOffset(8)] public double DoubleValue;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct PdhFmtCounterValueItemW
    {
        public nint Name;
        public PdhFmtCounterValue FmtValue;
    }

    [DllImport("kernel32.dll")]
    private static extern bool GetSystemTimes(out FileTime idle, out FileTime kernel, out FileTime user);

    [DllImport("kernel32.dll")]
    private static extern bool GlobalMemoryStatusEx(ref MemoryStatusEx buffer);

    [DllImport("pdh.dll", CharSet = CharSet.Unicode)]
    private static extern int PdhOpenQueryW([MarshalAs(UnmanagedType.LPWStr)] string? dataSource, nint userData, out nint query);

    [DllImport("pdh.dll", CharSet = CharSet.Unicode)]
    private static extern int PdhAddEnglishCounterW(nint query, [MarshalAs(UnmanagedType.LPWStr)] string path, nint userData, out nint counter);

    [DllImport("pdh.dll")]
    private static extern int PdhCollectQueryData(nint query);

    [DllImport("pdh.dll")]
    private static extern int PdhCloseQuery(nint query);

    [DllImport("pdh.dll")]
    private static extern int PdhGetFormattedCounterArrayW(nint counter, uint format, ref uint bufferSize, out uint itemCount, nint buffer);
}
