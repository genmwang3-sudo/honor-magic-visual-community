using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;

namespace MagicCommunity;

// One-shot delayed pre-reader that warms the top frequently used applications'
// .exe binaries into the Windows OS page cache at background I/O priority.
// Runs on a dedicated short-lived STA background thread (never ThreadPool) so
// THREAD_MODE_BACKGROUND_BEGIN/END cannot leak and IShellLink resolves cleanly.
internal sealed class AppPreloadEngine : IDisposable
{
    internal const int DefaultDelayMs = 45_000;
    internal const int MaxApps = 5;
    internal const long MaxBytesPerFile = 32L * 1024 * 1024;
    internal const long MaxTotalBytes = 96L * 1024 * 1024;
    internal const int MaxMemoryLoadPercent = 70;
    private const int BufferBytes = 256 * 1024;
    private const int ThreadModeBackgroundBegin = 0x00010000;
    private const int ThreadModeBackgroundEnd = 0x00020000;

    internal sealed record PreloadResult(
        string Status,
        string Reason,
        int AppsAttempted,
        int FilesWarmed,
        long TotalBytesRead,
        double ElapsedMs,
        int MemoryLoadPercent,
        IReadOnlyList<string> Targets);

    private readonly CancellationTokenSource cts = new();
    private volatile bool enabled;
    private int disposed;

    private AppPreloadEngine(bool initialEnabled)
    {
        enabled = initialEnabled;
    }

    internal static AppPreloadEngine Start(
        QuickLaunchService launcher,
        Func<bool> isEnabled,
        Action<string, object> log,
        int delayMs = DefaultDelayMs)
    {
        var engine = new AppPreloadEngine(SafeBool(isEnabled));
        _ = Task.Run(async () =>
        {
            try
            {
                await Task.Delay(Math.Max(0, delayMs), engine.cts.Token).ConfigureAwait(false);
            }
            catch (OperationCanceledException)
            {
                return;
            }
            if (engine.cts.IsCancellationRequested) return;
            if (!engine.enabled || !SafeBool(isEnabled))
            {
                SafeLog(log, "app_preload_skipped", new { reason = "disabled" });
                return;
            }

            var candidates = launcher.TopFrequentApps(MaxApps).Select(e => e.Target).ToArray();
            var thread = new Thread(() =>
            {
                try
                {
                    var result = RunOnce(
                        candidates,
                        () => CommunityPreferences.Power().Saver,
                        PureNaturalNative.IsFullscreenBusy,
                        ReadMemoryLoadPercent,
                        engine.cts.Token);
                    SafeLog(
                        log,
                        result.Status == "completed" ? "app_preload_completed" : "app_preload_skipped",
                        new
                        {
                            reason = result.Reason,
                            appsAttempted = result.AppsAttempted,
                            filesWarmed = result.FilesWarmed,
                            totalBytesRead = result.TotalBytesRead,
                            elapsedMs = Math.Round(result.ElapsedMs, 1),
                            memoryLoadPercent = result.MemoryLoadPercent,
                            targets = result.Targets
                        });
                }
                catch (Exception e) when (e is not OutOfMemoryException)
                {
                    SafeLog(log, "app_preload_skipped", new { reason = "error", error = e.GetType().Name });
                }
            })
            {
                IsBackground = true,
                Name = "MagicAppPreload"
            };
            thread.SetApartmentState(ApartmentState.STA);
            thread.Start();
        });
        return engine;
    }

    internal void SetEnabled(bool isEnabled)
    {
        enabled = isEnabled;
        if (!isEnabled) Cancel();
    }

    internal static PreloadResult RunOnce(
        IEnumerable<string> candidateTargets,
        Func<bool> lowPower,
        Func<bool> fullscreen,
        Func<int> memoryLoadPercent,
        CancellationToken ct,
        int maxApps = MaxApps,
        long maxBytesPerFile = MaxBytesPerFile,
        long maxTotalBytes = MaxTotalBytes,
        Func<string, string?>? shortcutResolver = null)
    {
        var sw = Stopwatch.StartNew();
        if (ct.IsCancellationRequested)
            return new("skipped", "cancelled", 0, 0, 0, sw.Elapsed.TotalMilliseconds, -1, []);
        if (SafeBool(lowPower))
            return new("skipped", "power-saver", 0, 0, 0, sw.Elapsed.TotalMilliseconds, -1, []);
        if (SafeBool(fullscreen))
            return new("skipped", "fullscreen", 0, 0, 0, sw.Elapsed.TotalMilliseconds, -1, []);

        int memLoad = memoryLoadPercent();
        if (memLoad >= MaxMemoryLoadPercent)
            return new("skipped", "memory-load-high", 0, 0, 0, sw.Elapsed.TotalMilliseconds, memLoad, []);

        var resolve = shortcutResolver ?? DefaultResolveShortcut;
        var executables = ResolveExecutables(candidateTargets, Math.Clamp(maxApps, 1, 16), resolve);
        if (executables.Count == 0)
            return new("skipped", "no-candidates", 0, 0, 0, sw.Elapsed.TotalMilliseconds, memLoad, []);

        var warmed = new List<string>(executables.Count);
        long totalRead = 0;
        string abortedReason = "";
        bool bgPriority = SetThreadPriority(GetCurrentThread(), ThreadModeBackgroundBegin);
        try
        {
            var buffer = new byte[BufferBytes];
            foreach (string exe in executables)
            {
                if (ct.IsCancellationRequested) { abortedReason = "cancelled"; break; }
                if (SafeBool(lowPower)) { abortedReason = "power-saver"; break; }
                if (SafeBool(fullscreen)) { abortedReason = "fullscreen"; break; }
                long remainingTotal = maxTotalBytes - totalRead;
                if (remainingTotal <= 0) break;

                long fileBudget = Math.Min(maxBytesPerFile, remainingTotal);
                long fileRead = 0;
                try
                {
                    using var stream = new FileStream(
                        exe,
                        FileMode.Open,
                        FileAccess.Read,
                        FileShare.ReadWrite | FileShare.Delete,
                        BufferBytes,
                        FileOptions.SequentialScan);
                    while (fileRead < fileBudget)
                    {
                        if (ct.IsCancellationRequested) { abortedReason = "cancelled"; break; }
                        if (SafeBool(lowPower)) { abortedReason = "power-saver"; break; }
                        if (SafeBool(fullscreen)) { abortedReason = "fullscreen"; break; }
                        int toRead = (int)Math.Min(buffer.Length, fileBudget - fileRead);
                        int read = stream.Read(buffer, 0, toRead);
                        if (read <= 0) break;
                        fileRead += read;
                    }
                    totalRead += fileRead;
                    if (fileRead > 0) warmed.Add(Path.GetFileName(exe));
                }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException or NotSupportedException)
                {
                    // Skip locked/missing individual binaries without aborting the batch.
                }
                if (abortedReason.Length > 0) break;
            }
        }
        finally
        {
            if (bgPriority) SetThreadPriority(GetCurrentThread(), ThreadModeBackgroundEnd);
        }

        sw.Stop();
        string status = warmed.Count > 0 ? "completed" : "skipped";
        string reason = abortedReason.Length > 0 ? abortedReason : (warmed.Count > 0 ? "ok" : "nothing-read");
        return new(status, reason, executables.Count, warmed.Count, totalRead, sw.Elapsed.TotalMilliseconds, memLoad, warmed);
    }

    private static List<string> ResolveExecutables(IEnumerable<string> targets, int maxApps, Func<string, string?> resolveShortcut)
    {
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var result = new List<string>(maxApps);
        foreach (string raw in targets)
        {
            if (result.Count >= maxApps) break;
            if (string.IsNullOrWhiteSpace(raw)) continue;
            string trimmed = raw.Trim();
            if (trimmed.StartsWith("shell:", StringComparison.OrdinalIgnoreCase) ||
                trimmed.StartsWith("uwp:", StringComparison.OrdinalIgnoreCase) ||
                trimmed.StartsWith("builtin:", StringComparison.OrdinalIgnoreCase) ||
                trimmed.StartsWith(@"\\", StringComparison.Ordinal))
                continue;

            string candidate = Environment.ExpandEnvironmentVariables(trimmed);
            if (!Path.IsPathFullyQualified(candidate)) continue;

            if (Path.GetExtension(candidate).Equals(".lnk", StringComparison.OrdinalIgnoreCase))
            {
                string? resolved = resolveShortcut(candidate);
                if (string.IsNullOrWhiteSpace(resolved)) continue;
                candidate = Environment.ExpandEnvironmentVariables(resolved.Trim());
            }

            if (candidate.StartsWith(@"\\", StringComparison.Ordinal) ||
                !Path.IsPathFullyQualified(candidate) ||
                !Path.GetExtension(candidate).Equals(".exe", StringComparison.OrdinalIgnoreCase))
                continue;

            string full;
            try
            {
                full = Path.GetFullPath(candidate);
                if (!File.Exists(full)) continue;
                if ((File.GetAttributes(full) & FileAttributes.ReparsePoint) != 0) continue;
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException)
            {
                continue;
            }

            if (seen.Add(full)) result.Add(full);
        }
        return result;
    }

    private static string? DefaultResolveShortcut(string shortcutPath)
    {
        try
        {
            return ApplicationIconIdentity.ReadShortcut(shortcutPath).Path;
        }
        catch (Exception e) when (e is not OutOfMemoryException)
        {
            return null;
        }
    }

    private static int ReadMemoryLoadPercent()
    {
        try
        {
            var sample = PureNaturalNative.ReadMemory();
            return sample.TotalBytes > 0
                ? (int)Math.Clamp(Math.Round((1.0 - (double)sample.AvailableBytes / sample.TotalBytes) * 100.0), 0, 100)
                : 100;
        }
        catch (Exception e) when (e is not OutOfMemoryException)
        {
            return 100;
        }
    }

    private static bool SafeBool(Func<bool> fn)
    {
        try { return fn(); }
        catch (Exception e) when (e is not OutOfMemoryException) { return true; }
    }

    private static void SafeLog(Action<string, object> log, string name, object payload)
    {
        try { log(name, payload); }
        catch (Exception e) when (e is not OutOfMemoryException) { }
    }

    private void Cancel()
    {
        try { cts.Cancel(); }
        catch (ObjectDisposedException) { }
    }

    public void Dispose()
    {
        if (Interlocked.Exchange(ref disposed, 1) != 0) return;
        Cancel();
        cts.Dispose();
    }

    [DllImport("kernel32.dll")] private static extern IntPtr GetCurrentThread();
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool SetThreadPriority(IntPtr thread, int priority);
}
