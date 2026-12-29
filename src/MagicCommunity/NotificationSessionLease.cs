using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace MagicCommunity;

// Acquired only after both notification access and the authenticated renderer
// are ready. The native guard owns restoration even if this adapter is killed.
internal sealed class NotificationSessionLease : IDisposable
{
    private const string Quiet = "Microsoft.QuietHoursProfile.AlarmsOnly";
    private readonly string journal;
    private readonly Action<string, object> log;
    private Process? guard;
    private EventWaitHandle? restore;
    private readonly object requests = new();
    private readonly TaskCompletionSource released = new(TaskCreationOptions.RunContinuationsAsynchronously);
    internal Task Released => released.Task;
    private (bool Silence, int RendererPid)? desired;
    private bool running, disposed, recovered, restorePending;
    private int guardRendererPid;
    private sealed record LeaseRecord(int Pid, long Created, string Original, bool Active);

    internal NotificationSessionLease(string root, Action<string, object> log)
    {
        journal = Path.Combine(root, "runtime/desktop/notification-session-lease.json");
        this.log = log;
    }

    internal void Request(bool silence, int rendererPid)
    {
        lock (requests)
        {
            if (disposed || desired == (silence, rendererPid)) return;
            desired = (silence, rendererPid);
            StartWorker();
        }
    }

    private void StartWorker()
    {
        if (running) return;
        var worker = new Thread(ApplyRequests) { IsBackground = true, Name = "Magic notification banner route" };
        worker.SetApartmentState(ApartmentState.STA);
        running = true;
        worker.Start();
    }

    private void ApplyRequests()
    {
        while (true)
        {
            (bool Silence, int RendererPid) request;
            lock (requests) request = desired!.Value;
            try { Apply(request.Silence, request.RendererPid); }
            catch (Exception error) when (error is not OutOfMemoryException)
            { log("notification_route_unavailable", new { request.Silence, error = error.GetType().Name, error.HResult }); }
            lock (requests)
            {
                if (request != desired) continue;
                running = false;
                if (disposed) released.TrySetResult();
                return;
            }
        }
    }

    private void Apply(bool silence, int rendererPid)
    {
        if (guard is not null && (!silence || rendererPid != guardRendererPid || restorePending || guard.HasExited))
            if (!Release()) return;
        if (!recovered)
        {
            RecoverStaleLease();
            recovered = true;
        }
        if (!silence || rendererPid == 0 || guard is not null) return;

        try
        {
            string original = Profile();
            if (original is not ("Microsoft.QuietHoursProfile.Unrestricted" or "Microsoft.QuietHoursProfile.PriorityOnly" or Quiet))
                throw new InvalidDataException("Windows 返回了未知的勿扰模式。");
            if (original == Quiet) return;
            using var adapter = Process.GetCurrentProcess();
            using var renderer = Process.GetProcessById(rendererPid);
            var record = new LeaseRecord(adapter.Id, adapter.StartTime.ToFileTimeUtc(), original, true);
            StateStore.AtomicWrite(journal, JsonSerializer.Serialize(record), null);
            string id = "Local\\MagicNotifications-" + Guid.NewGuid().ToString("N");
            restore = new(false, EventResetMode.ManualReset, id + "-restore");
            using var ready = new EventWaitHandle(false, EventResetMode.ManualReset, id + "-ready");
            var start = new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "MagicDesktopGuard.exe"))
            { UseShellExecute = false, CreateNoWindow = true };
            foreach (string argument in new[] { "--notifications", adapter.Id.ToString(),
                record.Created.ToString(), renderer.Id.ToString(), renderer.StartTime.ToFileTimeUtc().ToString(),
                id + "-restore", id + "-ready", original }) start.ArgumentList.Add(argument);
            guard = Process.Start(start) ?? throw new IOException("通知恢复守护未能启动。");
            guardRendererPid = rendererPid;
            using var ended = new ProcessWaitHandle(guard);
            int result = WaitHandle.WaitAny(new WaitHandle[] { ready, ended }, 2000);
            if (result != 0) throw new IOException("Windows 未接受临时勿扰会话。");
        }
        catch
        {
            Release();
            throw;
        }
    }

    private sealed class ProcessWaitHandle : WaitHandle
    {
        internal ProcessWaitHandle(Process process) =>
            SafeWaitHandle = new Microsoft.Win32.SafeHandles.SafeWaitHandle(process.Handle, false);
    }
    private void RecoverStaleLease()
    {
        if (!File.Exists(journal)) return;
        if (new FileInfo(journal).Length > 4096) throw new InvalidDataException("通知恢复记录超出限制。");
        var old = JsonSerializer.Deserialize<LeaseRecord>(File.ReadAllText(journal));
        if (old is not { Active: true }) return;
        bool alive;
        try { using var owner = Process.GetProcessById(old.Pid); alive = !owner.HasExited && owner.StartTime.ToFileTimeUtc() == old.Created; }
        catch (ArgumentException) { alive = false; }
        if (alive) throw new IOException("另一社区桌面会话仍持有通知恢复记录。");
        if (Profile() == Quiet) Profile(old.Original);
        StateStore.AtomicWrite(journal, JsonSerializer.Serialize(old with { Active = false }), null);
    }
    private bool Release()
    {
        if (guard is null) { restore?.Dispose(); restore = null; return true; }
        restorePending = true;
        restore?.Set();
        // A timed-out guard retains ownership until it exits. Overlapping guards
        // could restore the temporary profile as though it were the original one.
        if (!guard.WaitForExit(2000))
        {
            log("notification_restore_pending", new { });
            return false;
        }
        int exitCode = guard.ExitCode;
        bool restored = exitCode == 0;
        guard.Dispose();
        guard = null;
        guardRendererPid = 0;
        restore?.Dispose();
        restore = null;
        restorePending = false;
        if (restored)
        {
            var old = JsonSerializer.Deserialize<LeaseRecord>(File.ReadAllText(journal));
            if (old is not null) StateStore.AtomicWrite(journal, JsonSerializer.Serialize(old with { Active = false }), null);
        }
        else
        {
            recovered = false;
            log("notification_restore_unavailable", new { exitCode });
        }
        return restored;
    }
    private static string Profile(string? set = null)
    {
        if (set is not null && set is not ("Microsoft.QuietHoursProfile.Unrestricted" or
            "Microsoft.QuietHoursProfile.PriorityOnly" or Quiet)) throw new InvalidDataException("未知的通知恢复模式。");
        var type = Type.GetTypeFromCLSID(new Guid("f53321fa-34f8-4b7f-b9a3-361877cb94cf"), true)!;
        object instance = Activator.CreateInstance(type)!;
        try
        {
            var settings = (IQuietHoursSettings)instance;
            if (set is not null) Marshal.ThrowExceptionForHR(settings.Set(set));
            Marshal.ThrowExceptionForHR(settings.Get(out var value));
            try { return Marshal.PtrToStringUni(value) ?? throw new IOException("Windows 通知模式为空。"); }
            finally { Marshal.FreeCoTaskMem(value); }
        }
        finally { Marshal.FinalReleaseComObject(instance); }
    }
    [ComImport, Guid("6bff4732-81ec-4ffb-ae67-b6c1bc29631f"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IQuietHoursSettings
    {
        [PreserveSig] int Get(out IntPtr value);
        [PreserveSig] int Set([MarshalAs(UnmanagedType.LPWStr)] string value);
    }
    public void Dispose()
    {
        lock (requests)
        {
            if (disposed) return;
            disposed = true;
            if (desired is null) { released.TrySetResult(); return; }
            desired = (false, 0);
            StartWorker();
        }
    }
}
