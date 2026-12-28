using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using Microsoft.Win32;
using OwnerCheck = MagicCommunity.NativeTaskbarProcessIdentity.OwnerCheck;
using OwnerState = MagicCommunity.NativeTaskbarProcessIdentity.OwnerState;

namespace MagicCommunity;

internal sealed class NativeTaskbarLease : IAsyncDisposable
{
    private readonly EventWaitHandle stop, show, hide, ready, expired, visible, visibilityChanged;
    private Process? guard;
    private RegisteredWaitHandle? expiry, visibilityWait;
    private string? recoveryJournal;
    private int closing;
    internal int ProcessId => guard?.Id ?? 0;
    internal bool IsAlive => guard is { HasExited: false };
    private NativeTaskbarLease(string prefix)
    {
        stop = new(false, EventResetMode.ManualReset, prefix + "-stop"); show = new(false, EventResetMode.ManualReset, prefix + "-show"); hide = new(false, EventResetMode.ManualReset, prefix + "-hide"); ready = new(false, EventResetMode.ManualReset, prefix + "-ready"); expired = new(false, EventResetMode.ManualReset, prefix + "-expired");
        visible = new(false, EventResetMode.ManualReset, prefix + "-visible");
        visibilityChanged = new(false, EventResetMode.AutoReset, prefix + "-visibility");
    }
    internal static async Task<NativeTaskbarLease> Start(string executable, string sha256, int rendererPid, int backendPid, DateTimeOffset? expires, string directory, Action? onExpired = null, IntPtr fixtureWindow = default, bool continuous = false,CancellationToken cancellation=default, Action<OwnerCheck>? reportOwner = null, Action? onVisibilityChanged = null)
    {
        for (int attempt = 0; ; attempt++)
        {
            try { return await Acquire(); }
            catch (GuardNotSettledException) when (attempt == 0 && continuous && fixtureWindow == IntPtr.Zero)
            {
                // Only exit 3 guarantees that the native guard touched no Explorer state.
                await Task.Delay(240, cancellation);
            }
        }
        async Task<NativeTaskbarLease> Acquire()
        {
            cancellation.ThrowIfCancellationRequested();
            using (var file = File.OpenRead(executable)) if (sha256.Length != 64 || !Convert.ToHexString(SHA256.HashData(file)).Equals(sha256, StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException("Taskbar guard hash differs.");
            if (continuous ? expires.HasValue : !expires.HasValue || expires <= DateTimeOffset.UtcNow || expires > DateTimeOffset.UtcNow.AddHours(1)) throw new InvalidDataException("Taskbar acceptance deadline differs from its explicit mode.");
            Directory.CreateDirectory(directory); string prefix = "Local\\MagicTaskbar-" + Guid.NewGuid().ToString("N"); var lease = new NativeTaskbarLease(prefix);
            try
            {
                string guardLog = Path.Combine(directory, "taskbar-" + Guid.NewGuid().ToString("N") + ".jsonl");
                if (fixtureWindow == IntPtr.Zero)
                {
                    OwnerCheck? last = null;
                    void Report(OwnerCheck check)
                    {
                        if (check == last) return;
                        last = check;
                        reportOwner?.Invoke(check);
                    }
                    lease.recoveryJournal = await NativeTaskbarRecovery.WaitForAvailable(
                        () => NativeTaskbarRecovery.Begin(directory, guardLog, Report), cancellation);
                }
                var start = new ProcessStartInfo(Path.GetFullPath(executable)) { UseShellExecute = false, CreateNoWindow = true };
                void Pair(string key, string value) { start.ArgumentList.Add(key); start.ArgumentList.Add(value); }
                void Owner(string option, int pid) { if(!NativeTaskbarProcessIdentity.TryRead(pid,out var identity,out int error))throw new System.ComponentModel.Win32Exception(error);Pair(option,pid.ToString());Pair(option=="--parent"?"--created":option+"-created",identity.Created.ToString());Pair(option=="--parent"?"--image":option+"-image",identity.Image); }
                if (lease.recoveryJournal is not null)
                {
                    var original = NativeTaskbarRecovery.Original(lease.recoveryJournal);
                    Pair("--original-state", original.Appbar.ToString());
                    if (original.CenterTaskbar) Pair("--center-taskbar", "1");
                }
                Owner("--parent", Environment.ProcessId); Owner("--renderer", rendererPid); Owner("--backend", backendPid); Pair("--events", prefix); Pair("--mode",continuous ? "continuous" : "timed"); Pair("--expires", expires?.UtcDateTime.ToFileTimeUtc().ToString() ?? "0"); Pair("--log", guardLog); if (fixtureWindow != IntPtr.Zero) Pair("--fixture", fixtureWindow.ToInt64().ToString());
                lease.guard = Process.Start(start) ?? throw new IOException("Taskbar guard did not start.");
                // Avoid a scheduled blocking worker racing the process-exit timeout on cold boot.
                var signal = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
                var registration = ThreadPool.RegisterWaitForSingleObject(lease.ready,
                    (_, expired) => signal.TrySetResult(!expired), null, 6000, true);
                try
                {
                    using var wait = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
                    var ended = lease.guard.WaitForExitAsync(wait.Token);
                    await Task.WhenAny(signal.Task, ended);
                    wait.Cancel();
                    cancellation.ThrowIfCancellationRequested();
                    if (lease.guard.HasExited)
                    {
                        if (lease.guard.ExitCode == 3)
                        {
                            if (lease.recoveryJournal is { } journal)
                            {
                                NativeTaskbarRecovery.CancelBeforeMutation(journal, guardLog);
                                lease.recoveryJournal = null;
                            }
                            throw new GuardNotSettledException();
                        }
                        throw new IOException($"Taskbar guard exited before readiness (exit={lease.guard.ExitCode}, log={Path.GetFileName(guardLog)}).");
                    }
                    if (!signal.Task.IsCompletedSuccessfully || !signal.Task.Result)
                        throw new IOException($"Taskbar guard readiness timeout (6000 ms, log={Path.GetFileName(guardLog)}).");
                }
                finally { registration.Unregister(null); }
                lease.expiry = ThreadPool.RegisterWaitForSingleObject(lease.expired, (_, timedOut) => { if (!timedOut && Volatile.Read(ref lease.closing) == 0) onExpired?.Invoke(); }, null, Timeout.Infinite, true);
                if (onVisibilityChanged is not null)
                    lease.visibilityWait = ThreadPool.RegisterWaitForSingleObject(lease.visibilityChanged,
                        (_, timedOut) => { if (!timedOut && Volatile.Read(ref lease.closing) == 0) onVisibilityChanged(); },
                        null, Timeout.Infinite, false);
                lease.guard.EnableRaisingEvents = true;
                lease.guard.Exited += (_, _) => { if (Volatile.Read(ref lease.closing) == 0) { try { if (lease.recoveryJournal is not null) NativeTaskbarRecovery.Complete(lease.recoveryJournal); } catch { } onExpired?.Invoke(); } };
                return lease;
            }
            catch { await lease.DisposeAsync(); throw; }
        }
    }
    private sealed class GuardNotSettledException() : IOException("Explorer taskbar changed before lease acquisition (exit=3).");
    internal void RequestStop() { if (Volatile.Read(ref closing) == 0) try { stop.Set(); } catch (ObjectDisposedException) { } }
    internal bool WindowsEntryVisible
    {
        get
        {
            try { return Volatile.Read(ref closing) == 0 && visible.WaitOne(0); }
            catch (ObjectDisposedException) { return false; }
        }
    }
    internal void RevealWindowsEntry() { ObjectDisposedException.ThrowIf(Volatile.Read(ref closing) != 0, this); show.Set(); }
    internal void HideWindowsEntry() { ObjectDisposedException.ThrowIf(Volatile.Read(ref closing) != 0, this); hide.Set(); }
    public async ValueTask DisposeAsync()
    {
        if (Interlocked.Exchange(ref closing, 1) != 0) return;
        expiry?.Unregister(null); expiry = null;
        visibilityWait?.Unregister(null); visibilityWait = null;
        try
        {
            stop.Set();
            if (guard is not null) { using var wait = new CancellationTokenSource(5000); await guard.WaitForExitAsync(wait.Token); }
            if (recoveryJournal is not null) NativeTaskbarRecovery.Complete(recoveryJournal);
        }
        finally
        {
            guard?.Dispose(); guard = null;
            stop.Dispose(); show.Dispose(); hide.Dispose(); ready.Dispose(); expired.Dispose(); visible.Dispose(); visibilityChanged.Dispose();
        }
    }
}

// Durable intent is written before changing Explorer state. Recovery only
// restores a dead owner's exact lease while Windows still has the leased value.
internal static class NativeTaskbarRecovery
{
    internal sealed class NotReady(string details):IOException("No validated Windows taskbar is available. "+details){}
    internal sealed class LeaseUnavailable(OwnerCheck owner) : IOException(
        owner.State == OwnerState.Running
            ? $"Another native taskbar lease is still active. (ownerPid={owner.OwnerPid}, win32Error={owner.Win32Error})"
            : $"无法确认旧任务栏接管进程。请保留启动诊断日志。（ownerPid={owner.OwnerPid}, win32Error={owner.Win32Error}, stage={owner.Stage}）")
    {
        internal OwnerCheck Owner { get; } = owner;
    }

    internal static async Task<string> WaitForAvailable(Func<string> capture,CancellationToken cancellation=default,int timeoutMs=5000)
    {
        if(timeoutMs is <0 or >5000)throw new ArgumentOutOfRangeException(nameof(timeoutMs));
        long started=Environment.TickCount64;
        while(true){
            cancellation.ThrowIfCancellationRequested();
            try{return capture();}
            catch (IOException error) when (error is NotReady or LeaseUnavailable)
            {
                long remaining = timeoutMs - (Environment.TickCount64 - started);
                if (remaining <= 0) throw;
                await Task.Delay((int)Math.Min(200, remaining), cancellation);
            }
        }
    }
    private sealed record Window(long Hwnd, int Pid, long Created, bool Visible);
    private sealed record Record(int SchemaVersion, bool Active, int OwnerPid, long OwnerCreated, string OwnerImage,
        uint OriginalState, uint LeasedState, Window[] Windows, string GuardLog, bool CenterTaskbar = false);
    private const string ExplorerAdvanced = @"Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced";
    private const string AlignmentValue = "TaskbarAl";
    private static readonly object gate = new();
    internal static void RecoverStale(string directory, Action<OwnerCheck>? report = null)
    {
        lock (gate) CheckExistingLease(Path.Combine(directory, "lease.json"), report);
    }

    private static OwnerCheck? CheckExistingLease(string path, Action<OwnerCheck>? report)
    {
        Record record;
        try { record = Read(path); }
        catch (FileNotFoundException) { return null; }
        catch (DirectoryNotFoundException) { return null; }
        if (!record.Active) return null;

        var owner = NativeTaskbarProcessIdentity.CheckOwner(record.OwnerPid, record.OwnerCreated, record.OwnerImage);
        report?.Invoke(owner);
        if (!owner.CanRecover) return owner;
        Restore(path, record);
        return null;
    }

    internal static (uint Appbar, bool CenterTaskbar) Original(string journal)
    {
        var record = Read(journal);
        return (record.OriginalState, record.CenterTaskbar);
    }

    private static bool HasLeftAlignment()
    {
        if (!OperatingSystem.IsWindowsVersionAtLeast(10, 0, 22000)) return false;
        try
        {
            using var settings = Registry.CurrentUser.OpenSubKey(ExplorerAdvanced);
            return settings?.GetValue(AlignmentValue) is 0;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or System.Security.SecurityException)
        {
            return false;
        }
    }
    internal static string Begin(string directory, string guardLog, Action<OwnerCheck>? report = null)
    {
        lock (gate)
        {
            string path = Path.Combine(directory, "lease.json");
            if (CheckExistingLease(path, report) is { } existing) throw new LeaseUnavailable(existing);
            uint original = State(); if (original > 3) throw new InvalidDataException("Unknown Windows taskbar state.");
            var windows=Capture(out string details);
            if(windows.Count==0)throw new NotReady(details);using var owner = Process.GetCurrentProcess(); var record = new Record(1, true, owner.Id, owner.StartTime.ToFileTimeUtc(), ProcessImage(owner), original, original | 1, windows.ToArray(), guardLog, HasLeftAlignment()); Write(path, record); return path;
        }
    }
    internal static void CancelBeforeMutation(string path, string guardLog)
    {
        lock (gate)
        {
            var record = Read(path);
            using var owner = Process.GetCurrentProcess();
            if (!record.Active || record.OwnerPid != Environment.ProcessId ||
                record.OwnerCreated != owner.StartTime.ToFileTimeUtc() ||
                !record.OwnerImage.Equals(ProcessImage(owner), StringComparison.OrdinalIgnoreCase) ||
                !record.GuardLog.Equals(guardLog, StringComparison.OrdinalIgnoreCase))
                throw new IOException("Taskbar lease ownership changed.");
            Write(path, record with { Active = false });
        }
    }
    internal static void Complete(string path) { lock (gate) { var record = Read(path); if (record.Active && record.OwnerPid == Environment.ProcessId) { using var owner = Process.GetCurrentProcess(); if (record.OwnerCreated == owner.StartTime.ToFileTimeUtc() && record.OwnerImage.Equals(ProcessImage(owner), StringComparison.OrdinalIgnoreCase)) Restore(path, record); } } }
    private static Record Read(string path) { if (new FileInfo(path).Length > 16384 || (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0) throw new InvalidDataException("Taskbar recovery record exceeds bound or is a link."); var record = System.Text.Json.JsonSerializer.Deserialize<Record>(File.ReadAllBytes(path)) ?? throw new InvalidDataException(); if (record.SchemaVersion != 1 || record.OriginalState > 3 || record.LeasedState != (record.OriginalState | 1) || record.Windows.Length > 32 || !Path.GetFullPath(record.GuardLog).StartsWith(Path.GetDirectoryName(Path.GetFullPath(path))! + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException("Taskbar recovery record differs."); return record; }
    private static void Write(string path, Record record) { string temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp"; byte[] data = System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(record); using (var file = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None, 4096, FileOptions.WriteThrough)) { file.Write(data); file.Flush(true); } File.Move(temp, path, true); }
    internal static bool ShouldRestore(uint original, uint leased, uint current, bool userChanged, bool temporary = false) =>
        !userChanged && original != current && (current == leased || temporary && current == (leased & ~1u));

    internal static (bool UserChanged, bool Temporary) AppbarOutcome(string log)
    {
        if (!File.Exists(log)) return default;
        if ((File.GetAttributes(log) & FileAttributes.ReparsePoint) != 0)
            throw new InvalidDataException("Taskbar outcome record is a link.");
        // New guards repeat both ownership flags on every line. A partial last
        // write or a long-running session only requires the last complete record.
        using var file = new FileStream(log, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
        file.Position = Math.Max(0, file.Length - 4096);
        using var reader = new StreamReader(file);
        foreach (var line in reader.ReadToEnd().Split('\n').Reverse())
        {
            if (line.Length == 0) continue;
            try
            {
                using var json = System.Text.Json.JsonDocument.Parse(line);
                var root = json.RootElement;
                if (root.ValueKind == System.Text.Json.JsonValueKind.Object &&
                    root.TryGetProperty("temporaryAutohide", out var temporary) &&
                    root.TryGetProperty("userChanged", out var changed) &&
                    temporary.ValueKind is System.Text.Json.JsonValueKind.True or System.Text.Json.JsonValueKind.False &&
                    changed.ValueKind is System.Text.Json.JsonValueKind.True or System.Text.Json.JsonValueKind.False)
                    return (changed.GetBoolean(), temporary.GetBoolean());
            }
            catch (System.Text.Json.JsonException) { }
        }
        return (UserChanged(log), false);
    }
    internal static bool UserChanged(string log)
    {
        if (!File.Exists(log)) return false;
        var info = new FileInfo(log);
        if ((info.Attributes & FileAttributes.ReparsePoint) != 0) throw new InvalidDataException("Taskbar outcome record is a link.");
        // Older guards could grow this log without bound after a reveal timeout.
        // Treat an oversized history conservatively: preserve current appbar
        // preferences, but still recover verified windows and end the dead lease.
        if (info.Length > 65536) return true;
        foreach (string line in File.ReadLines(log))
        {
            try { using var value = System.Text.Json.JsonDocument.Parse(line); if (value.RootElement.TryGetProperty("userChanged", out var changed) && changed.ValueKind == System.Text.Json.JsonValueKind.True) return true; }
            catch (System.Text.Json.JsonException) { }
        }
        return false;
    }
    // The guard records its intent before changing the preference. Older logs
    // and guards that never acquired alignment have no such record.
    internal static bool HasAlignmentLease(IEnumerable<string> lines)
    {
        bool acquired = false;
        foreach (string line in lines)
        {
            try
            {
                using var json = System.Text.Json.JsonDocument.Parse(line);
                if (json.RootElement.ValueKind != System.Text.Json.JsonValueKind.Object ||
                    !json.RootElement.TryGetProperty("phase", out var value) ||
                    value.ValueKind != System.Text.Json.JsonValueKind.String) continue;
                switch (value.GetString())
                {
                    case "alignment-acquiring": acquired = true; break;
                    case "alignment-released":
                    case "alignment-user-changed": acquired = false; break;
                }
            }
            catch (System.Text.Json.JsonException) { }
        }
        return acquired;
    }

    private static void RestoreAlignment(Record record)
    {
        if (!record.CenterTaskbar || !OperatingSystem.IsWindowsVersionAtLeast(10, 0, 22000)) return;
        var log = new FileInfo(record.GuardLog);
        if (!log.Exists || log.Length > 65536 || (log.Attributes & FileAttributes.ReparsePoint) != 0) return;
        using (var stream = new FileStream(log.FullName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
        using (var reader = new StreamReader(stream))
        {
            if (!HasAlignmentLease(reader.ReadToEnd().Split('\n'))) return;
        }
        using var settings = Registry.CurrentUser.OpenSubKey(ExplorerAdvanced, writable: true);
        if (settings?.GetValue(AlignmentValue) is not 1) return;
        settings.SetValue(AlignmentValue, 0, RegistryValueKind.DWord);
        var tray = FindWindow("Shell_TrayWnd", null);
        if (Verified(tray, out _, out _))
            SendMessageTimeout(tray, 0x001A, IntPtr.Zero, "TraySettings", 0x0002, 150, out _);
    }

    private static void Restore(string path, Record record)
    {
        var outcome = AppbarOutcome(record.GuardLog);
        uint current = State(); // Require a verified shell before attempting any recovery.
        try
        {
            if (ShouldRestore(record.OriginalState, record.LeasedState, current, outcome.UserChanged, outcome.Temporary))
            {
                var tray = FindWindow("Shell_TrayWnd", null);
                if (!Verified(tray, out _, out _)) throw new IOException("Windows taskbar is unavailable for lease recovery.");
                var data = new Appbar { Size = (uint)Marshal.SizeOf<Appbar>(), Window = tray, Param = new IntPtr(record.OriginalState) };
                SHAppBarMessage(10, ref data);
                if (State() != record.OriginalState) throw new IOException("Windows taskbar state was not restored; recovery record retained.");
            }
            RestoreAlignment(record);
        }
        finally
        {
            // Failure to reset a preference must not also prevent a visible taskbar.
            RestoreVisibility(record.Windows);
        }
        Write(path, record with { Active = false });
    }
    private static void RestoreVisibility(Window[] windows)
    {
        // Explorer may show a newly created tray after the initial snapshot.
        // Never re-hide it behind a guard that already restored that window.
        // Retry surviving hidden windows together; a successful post alone
        // cannot retire the durable lease. No wait on a normal guard exit.
        ReadOnlySpan<int> delays = [0, 16, 48, 128];
        foreach (int delay in delays)
        {
            if (delay > 0) Thread.Sleep(delay);
            bool missed = false;
            foreach (var window in windows)
            {
                if (!window.Visible) continue;
                var handle = new IntPtr(window.Hwnd);
                if (!Verified(handle, out int pid, out long created, out bool tray, out int error))
                {
                    // A detached monitor is gone. A live but temporarily
                    // unreadable secondary tray still needs a later check.
                    if (tray && pid == window.Pid && error != 0 && !IsWindowVisible(handle)) missed = true;
                    continue;
                }
                if (pid != window.Pid || created != window.Created || IsWindowVisible(handle)) continue;
                ShowWindowAsync(handle, 4); // SW_SHOWNOACTIVATE
                if (!IsWindowVisible(handle)) missed = true;
            }
            if (!missed) return;
        }
        throw new NotReady("Windows taskbar visibility was not restored; recovery record retained.");
    }
    private static string ProcessImage(Process process) { if(!NativeTaskbarProcessIdentity.TryRead(process.Id,out var identity,out int error))throw new System.ComponentModel.Win32Exception(error);return identity.Image; }
    internal static string DescribeAvailability(){Capture(out string details);return details;}
    private static List<Window> Capture(out string details)
    {
        var windows=new List<Window>();int matched=0,failed=0,lastError=0;
        Marshal.SetLastPInvokeError(0);
        bool enumerated=EnumWindows((h,_)=>{if(Verified(h,out int pid,out long created,out bool taskbar,out int error))windows.Add(new(h.ToInt64(),pid,created,IsWindowVisible(h)));if(taskbar){matched++;if(error!=0){failed++;lastError=error;}}return windows.Count<32;},IntPtr.Zero);
        int enumError=enumerated||windows.Count>=32?0:Marshal.GetLastPInvokeError();
        details=$"classes={matched}; verified={windows.Count}; identityFailures={failed}; win32={lastError}; enumeration={enumerated}; enumError={enumError}; build={Environment.OSVersion.Version.Build}";return windows;
    }
    private static bool Verified(IntPtr window,out int pid,out long created)=>Verified(window,out pid,out created,out _,out _);
    private static bool Verified(IntPtr window,out int pid,out long created,out bool taskbar,out int error)
    {
        pid=0;created=0;error=0;var cls=new StringBuilder(128);GetClassName(window,cls,cls.Capacity);taskbar=cls.ToString() is "Shell_TrayWnd" or "Shell_SecondaryTrayWnd";if(!taskbar)return false;
        GetWindowThreadProcessId(window,out uint owner);pid=(int)owner;
        if(!NativeTaskbarProcessIdentity.TryRead(pid,out var identity,out error))return false;
        created=identity.Created;GetWindowThreadProcessId(window,out uint current);
        if(current!=owner){error=1168;return false;}
        if(!identity.Image.Equals(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows),"explorer.exe"),StringComparison.OrdinalIgnoreCase)){error=13;return false;}
        return true;
    }
    private static uint State()
    {
        // An absent/replaced Explorer must not turn GETSTATE's zero into a
        // manual preference or let Restore retire the durable recovery record.
        var tray = FindWindow("Shell_TrayWnd", null);
        if (!Verified(tray, out int pid, out long created))
            throw new NotReady("Windows taskbar state is unavailable; recovery record retained.");
        var data = new Appbar { Size = (uint)Marshal.SizeOf<Appbar>(), Window = tray };
        ulong value = SHAppBarMessage(4, ref data).ToUInt64();
        if (value > 3 || !Verified(tray, out int afterPid, out long afterCreated) || pid != afterPid || created != afterCreated)
            throw new NotReady("Windows taskbar identity changed during state query; recovery record retained.");
        return (uint)value;
    }
    private delegate bool Enumerate(IntPtr h, IntPtr context);
    [StructLayout(LayoutKind.Sequential)] private struct Rect { internal int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] private struct Appbar { internal uint Size; internal IntPtr Window; internal uint Callback, Edge; internal Rect Rect; internal IntPtr Param; }
    [DllImport("user32.dll",SetLastError=true)] private static extern bool EnumWindows(Enumerate callback, IntPtr context);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] private static extern bool ShowWindowAsync(IntPtr h, int command);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetClassName(IntPtr h, StringBuilder text, int count);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern IntPtr FindWindow(string className, string? title);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern IntPtr SendMessageTimeout(IntPtr window, uint message,
        IntPtr wParam, string setting, uint flags, uint timeout, out IntPtr result);
    [DllImport("shell32.dll")] private static extern UIntPtr SHAppBarMessage(uint message, ref Appbar data);
}
