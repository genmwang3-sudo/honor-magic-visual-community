using System.IO;
using System.Runtime.InteropServices;

namespace MagicCommunity;

// Deliberately isolated, opt-in Shell compatibility ABI. No app-moving API is
// exposed. The 24H2 IID/layout is accepted only for the tested Windows family;
// every session first validates the read-only desktop graph before any write.
internal sealed class ReservedDesktopShell : IDisposable
{
    private readonly IShellServices services;
    private readonly IDesktopManager manager;
    private ReservedDesktopShell()
    {
        if (!Supported)
            throw new PlatformNotSupportedException("此 Windows 版本尚未验证全屏隔离接口。");
        if (Thread.CurrentThread.GetApartmentState() != ApartmentState.STA)
            throw new InvalidOperationException("Virtual desktop Shell requires an STA owner.");
        services = (IShellServices)Activator.CreateInstance(Type.GetTypeFromCLSID(new("C2F03A33-21F5-47FA-B4BB-156362A2F239"), true)!)!;
        try
        {
            var service = new Guid("C5E0CDCA-7B6E-41B2-9FC4-D93975CC467B");
            var iid = typeof(IDesktopManager).GUID;
            manager = (IDesktopManager)services.QueryService(ref service, ref iid);
            var ids = Desktops();
            if (manager.GetCount() != ids.Length || !ids.Contains(Current()))
                throw new IOException("Windows 虚拟桌面列表校验失败。");
        }
        catch { Dispose(); throw; }
    }
    private Guid[] Desktops()
    {
        manager.GetDesktops(out var array);
        try
        {
            array.GetCount(out int count);
            if (count is < 1 or > 128) throw new IOException("Windows 虚拟桌面数量超出实验范围。");
            var result = new Guid[count];
            var iid = typeof(IDesktop).GUID;
            for (int i = 0; i < count; i++)
            {
                array.GetAt(i, ref iid, out object value);
                try { result[i] = ((IDesktop)value).GetId(); }
                finally { Release(value); }
            }
            if (result.Any(id => id == Guid.Empty) || result.Distinct().Count() != count)
                throw new IOException("Windows 虚拟桌面身份无效。");
            return result;
        }
        finally { Release(array); }
    }
    private Guid Current()
    {
        var desktop = manager.GetCurrentDesktop();
        try { return desktop.GetId(); } finally { Release(desktop); }
    }
    private Guid Create()
    {
        var desktop = manager.CreateDesktop();
        try { return desktop.GetId(); } finally { Release(desktop); }
    }
    internal static bool Supported => OperatingSystem.IsWindows() && Environment.OSVersion.Version.Build is >= 26100 and < 27000;

    // The only write is explicit enable from settings. Startup and reconnect
    // may check membership, but must not create, switch or delete desktops.
    internal static Guid Resolve(Guid saved, bool enable, Func<Guid[]> list, Func<Guid> current, Func<Guid> create)
    {
        var before = list();
        var origin = current();
        if (saved != Guid.Empty && before.Contains(saved))
        {
            if (enable && origin == saved) throw new IOException("请先返回日常桌面，再开启全屏隔离。");
            return saved;
        }
        if (!enable) return Guid.Empty;
        if (before.Length >= 128 || !before.Contains(origin)) throw new IOException("请检查 Windows 虚拟桌面列表。");
        var reserved = create();
        var after = list();
        if (reserved == Guid.Empty || before.Contains(reserved) || after.Length != before.Length + 1 ||
            !after.Contains(reserved) || !before.All(after.Contains) || current() != origin)
            throw new IOException("专用桌面未通过校验。请在 Windows 任务视图中核对后重试。");
        return reserved;
    }

    // A session can begin while Explorer is still publishing the saved desktop.
    // Both probes are read-only and share the caller's startup deadline.
    internal static async Task<bool> CheckSavedAsync(Guid saved, Func<Task<Guid>> readOnly, Action retry, CancellationToken token)
    {
        if (saved == Guid.Empty) return false;
        token.ThrowIfCancellationRequested();
        try
        {
            var first = await readOnly().ConfigureAwait(false);
            if (first != Guid.Empty) return first == saved;
        }
        catch (IOException) when (!token.IsCancellationRequested) { }
        retry();
        await Task.Delay(80, token).ConfigureAwait(false);
        return await readOnly().ConfigureAwait(false) == saved;
    }

    internal static Task<Guid> ReserveAsync(Guid saved, bool enable, CancellationToken cancellation)
    {
        var result = new TaskCompletionSource<Guid>(TaskCreationOptions.RunContinuationsAsynchronously);
        var worker = new Thread(() =>
        {
            try
            {
                cancellation.ThrowIfCancellationRequested();
                using var shell = new ReservedDesktopShell();
                result.TrySetResult(Resolve(saved, enable, shell.Desktops, shell.Current, () =>
                {
                    cancellation.ThrowIfCancellationRequested();
                    return shell.Create();
                }));
            }
            catch (Exception e) when (e is not OutOfMemoryException)
            {
                result.TrySetException(new IOException("无法确认 Win+D 专用桌面。" + e.Message, e));
            }
        }) { Name = "Magic.DesktopReservation", IsBackground = true };
        worker.SetApartmentState(ApartmentState.STA);
        worker.Start();
        return result.Task.WaitAsync(cancellation);
    }

    private static void Release(object? value) { if (value is not null && Marshal.IsComObject(value)) Marshal.ReleaseComObject(value); }
    public void Dispose() { Release(manager); Release(services); }

    [ComImport, Guid("6D5140C1-7436-11CE-8034-00AA006009FA"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IShellServices
    {
        [return: MarshalAs(UnmanagedType.IUnknown)] object QueryService(ref Guid service, ref Guid iid);
    }
    [ComImport, Guid("92CA9DCD-5622-4BBA-A805-5E9F541BD8C9"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IDesktopArray
    {
        void GetCount(out int count);
        void GetAt(int index, ref Guid iid, [MarshalAs(UnmanagedType.Interface)] out object value);
    }
    [ComImport, Guid("3F07F4BE-B107-441A-AF0F-39D82529072C"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IDesktop
    {
        void IsViewVisible(nint view, [MarshalAs(UnmanagedType.Bool)] out bool visible);
        Guid GetId();
    }
    [ComImport, Guid("53F5CA0B-158F-4124-900C-057158060B27"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IDesktopManager
    {
        int GetCount();
        void MoveViewToDesktop(nint view, IDesktop desktop); // ABI slot only; never called.
        void CanViewMoveDesktops(nint view, out int canMove); // ABI slot only.
        IDesktop GetCurrentDesktop();
        void GetDesktops(out IDesktopArray desktops);
        [PreserveSig] int GetAdjacentDesktop(IDesktop from, int direction, out IDesktop desktop);
        void ReservedSwitchSlot(IDesktop desktop); // ABI slot only.
        void ReservedSwitchAndMoveSlot(IDesktop desktop); // ABI slot only; never called.
        IDesktop CreateDesktop();
    }
}
