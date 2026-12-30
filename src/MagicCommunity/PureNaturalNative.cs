using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading;

namespace MagicCommunity;

internal readonly record struct PrivilegeState(string Name, bool Held, int Error);
internal readonly record struct MemorySample(long TotalBytes, long AvailableBytes);

internal readonly record struct CleanResult(bool Executed, MemorySample Before, MemorySample After,
    IReadOnlyList<PrivilegeState> Privileges, int PurgeStatus, int EmptyWorkingSetsStatus)
{
    internal long AvailableDeltaBytes => After.AvailableBytes - Before.AvailableBytes;
    internal bool PrivilegeNotHeld => PurgeStatus == PureNaturalNative.StatusPrivilegeNotHeld ||
                                      EmptyWorkingSetsStatus == PureNaturalNative.StatusPrivilegeNotHeld;
    internal bool Effective => PurgeStatus == 0 || EmptyWorkingSetsStatus == 0;
}

// Deep module: the only place that owns the two memory-list privileges, the
// native system-information call and process suspend primitives. Callers pass
// no handles and receive value receipts, so scheduling and diagnostics share
// one implementation instead of duplicating privilege handling.
internal static class PureNaturalNative
{
    internal const int SystemMemoryListInformation = 80;
    internal const int MemoryPurgeStandbyList = 4;
    internal const int MemoryEmptyWorkingSets = 2;
    internal const int StatusPrivilegeNotHeld = unchecked((int)0xC0000061);
    private const uint TokenQuery = 0x0008, TokenAdjustPrivileges = 0x0020, SePrivilegeEnabled = 0x00000002;
    private const uint ProcessSuspendResume = 0x0800, ProcessSetQuota = 0x0100, ProcessQueryLimitedInformation = 0x1000;
    private const int QunsBusy = 2, QunsRunningD3dFullScreen = 3, QunsPresentationMode = 4;
    private const int GwlStyle = -16;
    private const long WsCaption = 0x00C00000, WsThickFrame = 0x00040000;
    private const uint MonitorDefaultToNearest = 2;

    internal static MemorySample ReadMemory()
    {
        var status = new MemoryStatusEx { Length = (uint)Marshal.SizeOf<MemoryStatusEx>() };
        if (!GlobalMemoryStatusEx(ref status))
            throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error(), "GlobalMemoryStatusEx failed.");
        return new MemorySample((long)status.TotalPhysical, (long)status.AvailablePhysical);
    }

    internal static IReadOnlyList<PrivilegeState> EnablePrivileges()
    {
        var states = new List<PrivilegeState>(2);
        using var process = Process.GetCurrentProcess();
        if (!OpenProcessToken(process.Handle, TokenQuery | TokenAdjustPrivileges, out IntPtr token))
        {
            int error = Marshal.GetLastWin32Error();
            states.Add(new PrivilegeState("SeIncreaseQuotaPrivilege", false, error));
            states.Add(new PrivilegeState("SeProfileSingleProcessPrivilege", false, error));
            return states;
        }
        try
        {
            foreach (string name in new[] { "SeIncreaseQuotaPrivilege", "SeProfileSingleProcessPrivilege" })
            {
                if (!LookupPrivilegeValueW(null, name, out Luid luid))
                {
                    states.Add(new PrivilegeState(name, false, Marshal.GetLastWin32Error()));
                    continue;
                }
                var request = new TokenPrivileges { Count = 1, Luid = luid, Attributes = SePrivilegeEnabled };
                bool adjusted = AdjustTokenPrivileges(token, false, ref request,
                    (uint)Marshal.SizeOf<TokenPrivileges>(), IntPtr.Zero, out _);
                int error = Marshal.GetLastWin32Error();
                states.Add(new PrivilegeState(name, adjusted && error == 0, adjusted && error == 0 ? 0 : error));
            }
        }
        finally { CloseHandle(token); }
        return states;
    }

    // One confirmed transaction: privileges, both list commands, before/after
    // memory. STATUS_PRIVILEGE_NOT_HELD stays in the receipt instead of throwing.
    internal static CleanResult Clean()
    {
        var privileges = EnablePrivileges();
        var before = ReadMemory();
        int purge = MemoryPurgeStandbyList;
        int purgeStatus = NtSetSystemInformation(SystemMemoryListInformation, ref purge, sizeof(int));
        int empty = MemoryEmptyWorkingSets;
        int emptyStatus = NtSetSystemInformation(SystemMemoryListInformation, ref empty, sizeof(int));
        Thread.Sleep(500);
        var after = ReadMemory();
        return new CleanResult(true, before, after, privileges, purgeStatus, emptyStatus);
    }

    private static readonly HashSet<string> ProtectedFreezeProcessNames = new(StringComparer.OrdinalIgnoreCase)
    {
        "MagicSystemNative",
        "MagicDesktopComposition",
        "MagicDesktopGuard",
        "MagicTaskbarGuard",
        "MagicWindowAction",
        "MagicMemoryService",
        "MagicEarlyStartupService",
        "MagicNotificationPermission",
        "MagicNativeEntry",
        "MagicMonitorPlugin",
        "MagicAiQuotaPlugin",
        "BiliDynamicCardService",
        "node",
        "conhost"
    };

    internal static bool IsProtectedFreezeProcess(string? imageName)
    {
        if (string.IsNullOrWhiteSpace(imageName)) return true;
        string name = System.IO.Path.GetFileNameWithoutExtension(imageName.Trim());
        return string.IsNullOrEmpty(name) || ProtectedFreezeProcessNames.Contains(name);
    }

    private static string? ProcessImageName(int pid)
    {
        try
        {
            using var process = Process.GetProcessById(pid);
            return process.ProcessName;
        }
        catch (Exception error) when (error is ArgumentException or InvalidOperationException or System.ComponentModel.Win32Exception)
        {
            return null;
        }
    }

    internal static bool Suspend(int pid)
    {
        if (IsProtectedFreezeProcess(ProcessImageName(pid))) return false;
        IntPtr handle = OpenProcess(ProcessSuspendResume, false, pid);
        if (handle == IntPtr.Zero) return false;
        try { return NtSuspendProcess(handle) == 0; }
        finally { CloseHandle(handle); }
    }

    internal static bool Resume(int pid)
    {
        IntPtr handle = OpenProcess(ProcessSuspendResume, false, pid);
        if (handle == IntPtr.Zero) return false;
        try { return NtResumeProcess(handle) == 0; }
        finally { CloseHandle(handle); }
    }

    // Direct children of this process only. Scheduling never receives a name or
    // an arbitrary PID, so it cannot target user applications.
    internal static IReadOnlyList<int> Children(int parentPid)
    {
        var result = new List<int>();
        IntPtr snapshot = CreateToolhelp32Snapshot(Th32csSnapProcess, 0);
        if (snapshot == IntPtr.Zero || snapshot == new IntPtr(-1)) return result;
        try
        {
            var entry = new ProcessEntry32 { Size = (uint)Marshal.SizeOf<ProcessEntry32>() };
            if (!Process32FirstW(snapshot, ref entry)) return result;
            do
            {
                if (entry.ParentProcessId == parentPid && entry.ProcessId != parentPid && result.Count < 32)
                    result.Add((int)entry.ProcessId);
            } while (Process32NextW(snapshot, ref entry));
        }
        finally { CloseHandle(snapshot); }
        return result;
    }

    // Direct non-core child processes eligible for optional suspend.
    internal static IReadOnlyList<int> FreezableChildren(int parentPid)
    {
        var result = new List<int>();
        IntPtr snapshot = CreateToolhelp32Snapshot(Th32csSnapProcess, 0);
        if (snapshot == IntPtr.Zero || snapshot == new IntPtr(-1)) return result;
        try
        {
            var entry = new ProcessEntry32 { Size = (uint)Marshal.SizeOf<ProcessEntry32>() };
            if (!Process32FirstW(snapshot, ref entry)) return result;
            do
            {
                if (entry.ParentProcessId == parentPid && entry.ProcessId != parentPid &&
                    !IsProtectedFreezeProcess(entry.ExeFile) && result.Count < 32)
                    result.Add((int)entry.ProcessId);
            } while (Process32NextW(snapshot, ref entry));
        }
        finally { CloseHandle(snapshot); }
        return result;
    }

    // Gentle working-set trim of a process this app owns or shares a session with: the pages
    // move to the standby list and re-fault on demand. No suspend and no quota.
    internal static bool TrimProcess(int pid)
    {
        IntPtr handle = OpenProcess(ProcessSetQuota | ProcessQueryLimitedInformation, false, pid);
        if (handle == IntPtr.Zero) return false;
        try { return EmptyWorkingSet(handle) || SetProcessWorkingSetSize(handle, (nint)(-1), (nint)(-1)); }
        finally { CloseHandle(handle); }
    }

    // The shell answers QUNS_BUSY for any borderless window that covers a monitor, including
    // this app's own desktop windows, so that state alone cannot tell a game from the desktop
    // takeover. Exclusive D3D and presentation mode are unambiguous; a busy shell is a game only
    // while a foreign full-screen window has the foreground.
    internal static bool IsFullscreenBusy()
    {
        if (SHQueryUserNotificationState(out int state) != 0) return false;
        if (state is QunsRunningD3dFullScreen or QunsPresentationMode) return true;
        return ForegroundIsForeignFullscreen();
    }

    private static bool ForegroundIsForeignFullscreen()
    {
        IntPtr window = GetForegroundWindow();
        // A hidden or minimized foreground window is a hand-off, not a game covering the monitor.
        if (window == IntPtr.Zero || !IsWindowVisible(window) || IsIconic(window)) return false;
        GetWindowThreadProcessId(window, out uint pid);
        if (pid == 0 || OwnedByProcessGroup((int)pid)) return false;
        var name = new System.Text.StringBuilder(64);
        GetClassNameW(window, name, name.Capacity);
        // The native desktop, wallpaper host, and taskbar cover the monitor but are no game.
        if (name.ToString() is "Progman" or "WorkerW" or "Shell_TrayWnd" or "Shell_SecondaryTrayWnd") return false;
        long style = GetWindowLongPtr(window, GwlStyle).ToInt64();
        var monitor = new MonitorInfo { Size = Marshal.SizeOf<MonitorInfo>() };
        if (!GetMonitorInfoW(MonitorFromWindow(window, MonitorDefaultToNearest), ref monitor)) return false;
        // The client area, not the window rect: a titled window can be sized past the monitor.
        if (!GetClientRect(window, out NativeRect client)) return false;
        MapWindowPoints(window, IntPtr.Zero, ref client, 2);
        return CoversMonitor(client, monitor.Monitor, IsZoomed(window) && ((style & WsCaption) == WsCaption || (style & WsThickFrame) != 0));
    }

    // ±2 px, the rule of NativeTrueFullscreen in src/composition-trial/native-shell.h.
    internal static bool CoversMonitor(NativeRect client, NativeRect monitor, bool maximizedWithFrame) =>
        !maximizedWithFrame && client.Left <= monitor.Left + 2 && client.Top <= monitor.Top + 2 &&
        client.Right >= monitor.Right - 2 && client.Bottom >= monitor.Bottom - 2;

    private static bool OwnedByProcessGroup(int pid)
    {
        if (pid == Environment.ProcessId) return true;
        foreach (int child in Children(Environment.ProcessId))
            if (child == pid) return true;
        return false;
    }

    internal static int ForegroundProcessId()
    {
        IntPtr window = GetForegroundWindow();
        if (window == IntPtr.Zero) return 0;
        GetWindowThreadProcessId(window, out uint pid);
        return (int)pid;
    }

    // Same-session explorer.exe only; another user's or a service session's shell is never touched.
    internal static IReadOnlyList<int> CurrentSessionExplorers()
    {
        var result = new List<int>();
        using var current = Process.GetCurrentProcess();
        int session = current.SessionId;
        foreach (var process in Process.GetProcessesByName("explorer"))
        {
            using (process)
            {
                try { if (process.SessionId == session) result.Add(process.Id); }
                catch (Exception error) when (error is InvalidOperationException or System.ComponentModel.Win32Exception) { /* Exited or unreadable meanwhile. */ }
            }
        }
        return result;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MemoryStatusEx
    {
        public uint Length, MemoryLoad;
        public ulong TotalPhysical, AvailablePhysical, TotalPageFile, AvailablePageFile, TotalVirtual, AvailableVirtual, AvailableExtendedVirtual;
    }
    [StructLayout(LayoutKind.Sequential)] private struct Luid { public uint LowPart; public int HighPart; }
    [StructLayout(LayoutKind.Sequential)] private struct TokenPrivileges { public uint Count; public Luid Luid; public uint Attributes; }
    // Field widths and order follow PROCESSENTRY32W in tlhelp32.h: the heap id is pointer
    // sized, so a 4-byte pid field read one slot early is the child's thread count, not its parent.
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct ProcessEntry32
    {
        public uint Size, Usage, ProcessId;
        public nuint DefaultHeapId;
        public uint ModuleId, Threads, ParentProcessId;
        public int PriorityClass;
        public uint Flags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)] public string ExeFile;
    }
    [StructLayout(LayoutKind.Sequential)] internal struct NativeRect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct MonitorInfo { public int Size; public NativeRect Monitor, Work; public uint Flags; }

    private const uint Th32csSnapProcess = 0x00000002;

    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool GlobalMemoryStatusEx(ref MemoryStatusEx value);
    [DllImport("ntdll.dll")] private static extern int NtSetSystemInformation(int informationClass, ref int information, int length);
    [DllImport("ntdll.dll")] private static extern int NtSuspendProcess(IntPtr process);
    [DllImport("ntdll.dll")] private static extern int NtResumeProcess(IntPtr process);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool CloseHandle(IntPtr handle);
    [DllImport("advapi32.dll", SetLastError = true)] private static extern bool OpenProcessToken(IntPtr process, uint access, out IntPtr token);
    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool LookupPrivilegeValueW(string? system, string name, out Luid luid);
    [DllImport("advapi32.dll", SetLastError = true)]
    private static extern bool AdjustTokenPrivileges(IntPtr token, bool disableAll, ref TokenPrivileges state,
        uint length, IntPtr previous, out uint returned);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern IntPtr CreateToolhelp32Snapshot(uint flags, uint pid);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool Process32FirstW(IntPtr snapshot, ref ProcessEntry32 entry);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool Process32NextW(IntPtr snapshot, ref ProcessEntry32 entry);
    [DllImport("kernel32.dll", EntryPoint = "K32EmptyWorkingSet", SetLastError = true)]
    private static extern bool EmptyWorkingSet(IntPtr process);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetProcessWorkingSetSize(IntPtr process, nint minimum, nint maximum);
    [DllImport("shell32.dll")] private static extern int SHQueryUserNotificationState(out int state);
    [DllImport("user32.dll")] private static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] private static extern bool IsIconic(IntPtr window);
    [DllImport("user32.dll")] private static extern bool GetClientRect(IntPtr window, out NativeRect rect);
    [DllImport("user32.dll")] private static extern int MapWindowPoints(IntPtr from, IntPtr to, ref NativeRect points, uint count);
    [DllImport("user32.dll")] private static extern bool IsZoomed(IntPtr window);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")] private static extern IntPtr GetWindowLongPtr(IntPtr window, int index);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetClassNameW(IntPtr window, System.Text.StringBuilder name, int max);
    [DllImport("user32.dll")] private static extern IntPtr MonitorFromWindow(IntPtr window, uint flags);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern bool GetMonitorInfoW(IntPtr monitor, ref MonitorInfo info);
}
