using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using Magic.ToolbarExtension;
using Microsoft.Win32.SafeHandles;

namespace MagicMonitorPlugin;

internal static class Program
{
    private const string ExtensionId = "monitor.hardware";
    private const string DisplayName = "硬件监控";
    private const string Version = "1.0.0";
    private static readonly TimeSpan SampleInterval = TimeSpan.FromMilliseconds(1500);

    private static async Task<int> Main(string[] args)
    {
        try { return await (args.Contains("--validate") ? RunValidation() : Run(args)); }
        catch (Exception error)
        {
            Console.Error.WriteLine("MagicMonitorPlugin: " + error.Message);
            return 1;
        }
    }

    internal static string FormatRate(double bytesPerSec)
    {
        if (!double.IsFinite(bytesPerSec) || bytesPerSec < 1024) return "0K";
        if (bytesPerSec < 1024 * 1024) return $"{bytesPerSec / 1024.0:0}K";
        if (bytesPerSec < 1024 * 1024 * 1024) return $"{bytesPerSec / (1024.0 * 1024.0):0.0}M";
        return $"{bytesPerSec / (1024.0 * 1024.0 * 1024.0):0.0}G";
    }

    internal static ToolbarContent BuildContent(HardwareSnapshot s, bool compact, bool showDetailOverlay)
    {
        string semantic = s.CpuPercent >= 95 || s.GpuTempC >= 90 ? "busy"
            : s.CpuPercent >= 80 || s.MemoryPercent >= 85 || s.GpuPercent >= 85 || s.GpuTempC >= 80 ? "attention"
            : "positive";
        string gpuText = s.GpuPercent is int gpu && s.GpuTempC is int temp ? $"{gpu}% {temp}°C"
            : s.GpuPercent is int onlyGpu ? $"{onlyGpu}%"
            : s.GpuTempC is int onlyTemp ? $"{onlyTemp}°C"
            : "--";

        var segments = new List<ToolbarSegment>
        {
            new("cpu", [new("CPU", true), new($" {s.CpuPercent}%")], Indicator: new(semantic, 6), ClickAction: "toggle-mode", ContextAction: "show-detail"),
            new("mem", [new("内存", true), new($" {s.MemoryPercent}%")], ClickAction: "toggle-mode", ContextAction: "show-detail"),
            new("gpu", [new("GPU", true), new($" {gpuText}")], ClickAction: "toggle-mode", ContextAction: "show-detail"),
        };
        if (!compact)
            segments.Add(new("net", [new($"↓{FormatRate(s.DownloadBytesPerSec)} ↑{FormatRate(s.UploadBytesPerSec)}")], ClickAction: "toggle-mode", ContextAction: "show-detail"));

        ToolbarOverlay? overlay = showDetailOverlay
            ? new("硬件监控",
                $"内存 {s.UsedMemoryGb:0.0}/{s.TotalMemoryGb:0.0} GB · 下载 {FormatRate(s.DownloadBytesPerSec)}/s · 上传 {FormatRate(s.UploadBytesPerSec)}/s",
                1, semantic != "positive", "dismiss-overlay", new("dismiss-overlay", "关闭"))
            : null;
        return new ToolbarContent(segments.ToArray(), overlay, Gap: 8, MaxWidth: 520);
    }

    private static async Task<int> RunValidation()
    {
        // Side-effect free: no mutex, no registry, no manifest.
        using var collector = new SystemMetricsCollector();
        collector.Sample();
        await Task.Delay(400);
        HardwareSnapshot snapshot = collector.Sample();

        ToolbarProtocol.Validate(BuildContent(snapshot, compact: false, showDetailOverlay: false));
        ToolbarProtocol.Validate(BuildContent(snapshot, compact: true, showDetailOverlay: false));
        ToolbarProtocol.Validate(BuildContent(snapshot, compact: false, showDetailOverlay: true));
        ToolbarProtocol.Validate(BuildContent(new HardwareSnapshot(100, 90, 15.5, 16.0, null, null, 0, 0), compact: true, showDetailOverlay: true));

        Check(FormatRate(0) == "0K", "FormatRate(0)");
        Check(FormatRate(153600) == "150K", "FormatRate(150K)");
        Check(FormatRate(2 * 1024 * 1024) == "2.0M", "FormatRate(2M)");
        Check(FormatRate(3 * 1024.0 * 1024 * 1024) == "3.0G", "FormatRate(3G)");

        Console.WriteLine($"SAMPLE cpu={snapshot.CpuPercent} mem={snapshot.MemoryPercent} gpu={snapshot.GpuPercent?.ToString() ?? "null"} temp={snapshot.GpuTempC?.ToString() ?? "null"}");
        Console.WriteLine("VALIDATE_OK");
        return 0;
    }

    private static async Task<int> Run(string[] args)
    {
        using var mutex = new Mutex(true, @"Local\MagicMonitorPlugin-v1", out bool created);
        if (!created) return 0;

        string? hostImage = ResolveHostImage(Arg(args, "--host-image"));
        if (hostImage is null || !File.Exists(hostImage)) return 0;
        string registryRoot = Arg(args, "--registry")
            ?? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "MagicCommunity", "Extensions", "v1");

        string approved;
        try { approved = Canonical(hostImage); }
        catch { approved = hostImage; }
        using var self = Process.GetCurrentProcess();
        int sessionId = self.SessionId;

        // Only the host of this session may drive the provider.
        bool AllowPeer(int peerPid)
        {
            try
            {
                using var peer = Process.GetProcessById(peerPid);
                if (peer.SessionId != sessionId) return false;
                string? actual = peer.MainModule?.FileName;
                return !string.IsNullOrEmpty(actual) &&
                       string.Equals(Canonical(actual), approved, StringComparison.OrdinalIgnoreCase);
            }
            catch { return false; }
        }

        var session = new MonitorSession();
        var provider = new ToolbarProviderServer(
            registryRoot,
            ExtensionId,
            DisplayName,
            Version,
            _ => Task.FromResult(true),
            session.Invoke,
            AllowPeer);
        session.Attach(provider);

        using var exit = new CancellationTokenSource();
        int closed = 0;
        void RequestExit()
        {
            try { exit.Cancel(); }
            catch (ObjectDisposedException) { }
        }
        void Close()
        {
            if (Interlocked.Exchange(ref closed, 1) != 0) return;
            try { provider.DisposeAsync().AsTask().Wait(3000); }
            catch { }
        }
        Console.CancelKeyPress += (_, e) => { e.Cancel = true; RequestExit(); };
        AppDomain.CurrentDomain.ProcessExit += (_, _) => { RequestExit(); Close(); };
        try
        {
            using var collector = new SystemMetricsCollector();
            using var timer = new PeriodicTimer(SampleInterval);
            session.Publish(collector.Sample());
            while (await timer.WaitForNextTickAsync(exit.Token)) session.Publish(collector.Sample());
        }
        catch (OperationCanceledException) when (exit.IsCancellationRequested) { }
        finally { Close(); }
        return 0;
    }

    private static void Check(bool condition, string name)
    {
        if (!condition) throw new InvalidOperationException(name + " failed.");
    }

    private static string? Arg(string[] args, string key)
    {
        int at = Array.IndexOf(args, key);
        return at >= 0 && at + 1 < args.Length ? args[at + 1] : null;
    }

    private static string? ResolveHostImage(string? explicitPath)
    {
        if (!string.IsNullOrWhiteSpace(explicitPath))
            return Path.GetFullPath(explicitPath);

        string local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        string regPath = Path.Combine(local, "MagicCommunity", "Deployment", "installation.json");
        try
        {
            if (File.Exists(regPath))
            {
                using var doc = JsonDocument.Parse(File.ReadAllText(regPath, Encoding.UTF8));
                if (doc.RootElement.TryGetProperty("codeDirectory", out var cd) && cd.ValueKind == JsonValueKind.String)
                {
                    string candidate = Path.Combine(cd.GetString()!, "MagicCommunity.exe");
                    if (File.Exists(candidate)) return candidate;
                }
            }
        }
        catch { }

        string fallback = @"C:\Program Files\MagicCommunityDesktop\MagicCommunity.exe";
        return File.Exists(fallback) ? fallback : null;
    }

    private static string Canonical(string input)
    {
        string path = Path.GetFullPath(input);
        if (!Path.IsPathFullyQualified(input) || path.StartsWith(@"\\", StringComparison.Ordinal))
            throw new IOException();
        using var file = File.OpenHandle(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        var result = new StringBuilder(4096);
        uint count = GetFinalPathNameByHandle(file, result, (uint)result.Capacity, 0);
        if (count == 0 || count >= result.Capacity) throw new IOException();
        string final = result.ToString();
        if (final.StartsWith(@"\\?\", StringComparison.Ordinal)) final = final[4..];
        if (final.StartsWith(@"UNC\", StringComparison.OrdinalIgnoreCase) || final.IndexOf(':', 2) >= 0) throw new IOException();
        return final;
    }

    // Latest reading plus the two display flags, shared between the sampling
    // loop and the pipe thread that delivers toolbar actions.
    private sealed class MonitorSession
    {
        private readonly object gate = new();
        private ToolbarProviderServer? provider;
        private HardwareSnapshot? latest;
        private bool compact;
        private bool detail;

        public void Attach(ToolbarProviderServer value) => provider = value;

        public void Publish(HardwareSnapshot snapshot)
        {
            lock (gate) latest = snapshot;
            Flush();
        }

        public Task Invoke(string action)
        {
            lock (gate)
            {
                switch (action)
                {
                    case "toggle-mode": compact = !compact; break;
                    case "show-detail": detail = true; break;
                    case "dismiss-overlay": detail = false; break;
                    default: return Task.CompletedTask;
                }
            }
            Flush();
            return Task.CompletedTask;
        }

        private void Flush()
        {
            ToolbarContent content;
            lock (gate)
            {
                if (latest is not { } snapshot) return;
                content = BuildContent(snapshot, compact, detail);
            }
            try { provider?.Publish(content); }
            catch (Exception error) when (error is IOException or InvalidDataException) { }
        }
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern uint GetFinalPathNameByHandle(SafeFileHandle handle, StringBuilder path, uint length, uint flags);
}
