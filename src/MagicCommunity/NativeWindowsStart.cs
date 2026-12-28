using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows.Threading;

namespace MagicCommunity;

// A bounded public-API adapter. It neither synthesizes keys nor modifies the
// Start host, Pins, policies, taskbar visibility, or the user's animations.
internal sealed class NativeWindowsStart : IDisposable
{
    internal const string Community = "community", Windows = "windows-experimental";
    // Shipping builds do not attach to Windows Start, even if an older test
    // saved the native mode. Only an explicit process-local development switch
    // can enable the retained experiment; no settings control exposes it.
    internal static bool ExperimentEnabled => AppContext.TryGetSwitch(
        "MagicCommunity.EnableWindowsStartExperiment", out bool enabled) && enabled;
    internal static string Normalize(string? value) => value == Windows ? Windows : Community;
    private readonly Dispatcher ui;
    private readonly Func<bool> queryVisible, requestActivation;
    private readonly Action unobserve, release;
    private TaskCompletionSource? opened;
    private bool disposed;
    internal bool IsVisible { get; private set; }
    internal event Action<bool>? VisibilityChanged;

    internal NativeWindowsStart(Dispatcher ui, Func<bool> queryVisible,
        Func<Action<bool>, Action> observe, Func<bool> requestActivation, Action release)
    {
        ui.VerifyAccess();
        this.ui = ui; this.queryVisible = queryVisible;
        this.requestActivation = requestActivation; this.release = release;
        unobserve = observe(Observe);
        try { IsVisible = queryVisible(); }
        catch { unobserve(); release(); throw; }
    }

    internal static NativeWindowsStart Create(Dispatcher ui)
    {
        ui.VerifyAccess();
        // Check the actual Explorer destination before claiming that the mode
        // is available. Recheck identity for every subsequent activation.
        if (!OperatingSystem.IsWindowsVersionAtLeast(10,0,22000) || ExplorerTarget.Find() is null) throw new IOException("Windows 开始菜单暂不可用。");
        var visibility = new Visibility();
        try { return new(ui, visibility.Query, visibility.Subscribe, RequestExplorer, visibility.Dispose); }
        catch { visibility.Dispose(); throw; }
    }

    private void Observe(bool visible)
    {
        if (!ui.CheckAccess())
        {
            if (!ui.HasShutdownStarted) try { ui.BeginInvoke(() => Observe(visible)); } catch(InvalidOperationException) { }
            return;
        }
        if (disposed) return;
        bool changed = IsVisible != visible; IsVisible = visible;
        if (visible) opened?.TrySetResult();
        if (changed) VisibilityChanged?.Invoke(visible);
    }

    internal Task Activate(CancellationToken cancellation) => ui.CheckAccess()
        ? ActivateOnUi(cancellation) : ui.InvokeAsync(() => ActivateOnUi(cancellation)).Task.Unwrap();

    private async Task ActivateOnUi(CancellationToken cancellation)
    {
        ui.VerifyAccess(); cancellation.ThrowIfCancellationRequested();
        ObjectDisposedException.ThrowIf(disposed, this);
        Observe(queryVisible());
        if (IsVisible) return; // SC_TASKLIST activates; do not promise a toggle.
        if (opened is not null) { await opened.Task.WaitAsync(cancellation); return; }
        var receipt = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        opened = receipt;
        try
        {
            if (!requestActivation()) throw new IOException("Windows 未接受开始菜单请求。");
            try { await receipt.Task.WaitAsync(TimeSpan.FromMilliseconds(1000), cancellation); }
            catch (TimeoutException)
            {
                // One final state query is a timeout check, not a polling loop.
                Observe(queryVisible());
                if (!IsVisible) throw new IOException("Windows 开始菜单未打开，已切回社区版开始菜单。");
            }
        }
        catch(OperationCanceledException)
        {
            receipt.TrySetCanceled();throw;
        }
        catch(Exception error)
        {
            receipt.TrySetException(error);_ = receipt.Task.Exception;throw;
        }
        finally { if (ReferenceEquals(opened, receipt)) opened = null; }
    }

    public void Dispose()
    {
        ui.VerifyAccess();
        if (disposed) return; disposed = true;
        opened?.TrySetCanceled(); opened = null;
        try { unobserve(); } finally { release(); VisibilityChanged = null; }
        // A system-owned Start surface is not ours to close during mode changes.
    }

    private static bool RequestExplorer()
    {
        var target = ExplorerTarget.Find();
        return target is not null && PostActivation(target.Window, target.ProcessId, target.Valid);
    }

    // Validation and the native post are the same path for owned-target checks.
    internal static bool PostActivation(nint window, int processId, Func<bool> valid)
    {
        if (!valid() || !IsWindow(window)) return false;
        GetWindowThreadProcessId(window, out uint actual);
        if (actual != processId || !valid()) return false;
        AllowSetForegroundWindow(actual); // User-command route only, never a key surrogate.
        return PostMessage(window, 0x0112, 0xF130, 0); // WM_SYSCOMMAND / SC_TASKLIST
    }

    private sealed record ExplorerTarget(nint Window, int ProcessId, long Created, string Image)
    {
        internal static ExplorerTarget? Find()
        {
            nint window = FindWindow("Shell_TrayWnd", null);
            if (window == 0) return null;
            try
            {
                GetWindowThreadProcessId(window, out uint pid);
                using var process = Process.GetProcessById(checked((int)pid));
                var target = new ExplorerTarget(window, process.Id, process.StartTime.ToFileTimeUtc(), process.MainModule?.FileName ?? "");
                return target.Valid() ? target : null;
            }
            catch (Exception e) when (e is InvalidOperationException or ArgumentException or System.ComponentModel.Win32Exception) { return null; }
        }
        internal bool Valid()
        {
            var name = new StringBuilder(128);
            if (!IsWindow(Window) || GetAncestor(Window, 2) != Window ||
                GetClassName(Window, name, name.Capacity) == 0 || name.ToString() != "Shell_TrayWnd") return false;
            GetWindowThreadProcessId(Window, out uint pid);
            if (pid != ProcessId) return false;
            try
            {
                using var process = Process.GetProcessById(ProcessId);
                using var current = Process.GetCurrentProcess();
                return process.SessionId == current.SessionId && process.StartTime.ToFileTimeUtc() == Created &&
                    string.Equals(process.MainModule?.FileName, Image, StringComparison.OrdinalIgnoreCase) &&
                    string.Equals(Path.GetFullPath(Image), Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe"), StringComparison.OrdinalIgnoreCase);
            }
            catch (Exception e) when (e is InvalidOperationException or ArgumentException or System.ComponentModel.Win32Exception) { return false; }
        }
    }

    private sealed class Visibility : IDisposable
    {
        private IAppVisibility? api;
        private NativeStartVisibilitySink? sink;
        private uint cookie;
        internal Visibility() => api = (IAppVisibility)Activator.CreateInstance(Type.GetTypeFromCLSID(new("7E5FE3D9-985F-4908-91F9-EE19F9FD1514"), true)!)!;
        internal bool Query() { Marshal.ThrowExceptionForHR(api!.IsLauncherVisible(out bool visible)); return visible; }
        internal Action Subscribe(Action<bool> changed)
        {
            sink = new(changed); Marshal.ThrowExceptionForHR(api!.Advise(sink, out cookie));
            return () => { if (sink is null) return; var old = cookie; sink.Clear(); sink = null; cookie = 0; Marshal.ThrowExceptionForHR(api!.Unadvise(old)); };
        }
        public void Dispose()
        {
            if (api is null) return;
            try { if (sink is not null) { sink.Clear(); sink = null; api.Unadvise(cookie); } }
            finally { Marshal.FinalReleaseComObject(api); api = null; }
        }
    }
    [ComImport, Guid("2246EA2D-CAEA-4444-A3C4-6DE827E44313"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IAppVisibility
    {
        [PreserveSig] int GetAppVisibilityOnMonitor(nint monitor, out int mode);
        [PreserveSig] int IsLauncherVisible([MarshalAs(UnmanagedType.Bool)] out bool visible);
        [PreserveSig] int Advise(INativeStartVisibilityEvents callback, out uint cookie);
        [PreserveSig] int Unadvise(uint cookie);
    }
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] private static extern nint FindWindow(string name, string? title);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] private static extern int GetClassName(nint window, StringBuilder name, int count);
    [DllImport("user32.dll")] private static extern nint GetAncestor(nint window, uint kind);
    [DllImport("user32.dll")] private static extern bool IsWindow(nint window);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint window, out uint process);
    [DllImport("user32.dll")] private static extern bool AllowSetForegroundWindow(uint process);
    [DllImport("user32.dll", SetLastError=true)] private static extern bool PostMessage(nint window, uint message, nint w, nint l);
}

// CCW callback interfaces and their implementing types must be public. They
// are never registered or activated as COM classes; only Advise receives one.
[ComVisible(true), Guid("6584CE6B-7D82-49C2-89C9-C6BC02BA8C38"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface INativeStartVisibilityEvents
{
    [PreserveSig] int AppVisibilityOnMonitorChanged(nint monitor, int previous, int current);
    [PreserveSig] int LauncherVisibilityChange([MarshalAs(UnmanagedType.Bool)] bool visible);
}
[ComVisible(true), ClassInterface(ClassInterfaceType.None)]
public sealed class NativeStartVisibilitySink : INativeStartVisibilityEvents
{
    private Action<bool>? callback;
    internal NativeStartVisibilitySink(Action<bool> changed) => callback=changed;
    internal void Clear() => callback=null;
    public int AppVisibilityOnMonitorChanged(nint monitor, int previous, int current) => 0;
    public int LauncherVisibilityChange(bool visible) { callback?.Invoke(visible); return 0; }
}