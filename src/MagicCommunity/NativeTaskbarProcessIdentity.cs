using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

// Taskbar ownership needs identity and liveness, never process-control or VM permissions.
internal static class NativeTaskbarProcessIdentity
{
    internal readonly record struct Identity(long Created,string Image);
    internal enum OwnerState { Running, Exited, PidReused, QueryFailed }
    internal readonly record struct OwnerCheck(int OwnerPid, OwnerState State, int Win32Error, string Stage)
    {
        internal bool CanRecover => State is OwnerState.Exited or OwnerState.PidReused;

        internal object Diagnostic(string phase) => new
        {
            phase,
            ownerPid = OwnerPid,
            status = State switch
            {
                OwnerState.Running => "running",
                OwnerState.Exited => "exited",
                OwnerState.PidReused => "pid-reused",
                _ => "identity-query-failed"
            },
            win32Error = Win32Error,
            stage = Stage
        };
    }

    internal const uint QueryAccess = 0x1000; // PROCESS_QUERY_LIMITED_INFORMATION
    private const uint Synchronize = 0x00100000, StillActive = 259;
    private const int AccessDenied = 5, InvalidData = 13, InvalidParameter = 87;

    internal static OwnerCheck CheckOwner(int pid, long expectedCreated, string expectedImage)
    {
        if (pid <= 0 || expectedCreated <= 0 || string.IsNullOrWhiteSpace(expectedImage) ||
            !Path.IsPathFullyQualified(expectedImage))
            return new(pid, OwnerState.QueryFailed, InvalidData, "journal-identity");

        OwnerCheck OpenFailed(int error)
        {
            if (error == InvalidParameter) return new(pid, OwnerState.Exited, error, "OpenProcess");
            if (error == AccessDenied && HasDifferentExecutable(pid, expectedImage))
                return new(pid, OwnerState.PidReused, error, "process-snapshot-image");
            return new(pid, OwnerState.QueryFailed, error, "OpenProcess");
        }

        using var process = OpenProcess(QueryAccess | Synchronize, false, pid);
        if (!process.IsInvalid)
            return CheckIdentity(process, pid, expectedCreated, expectedImage, canWait: true);

        int error = Marshal.GetLastPInvokeError();
        if (error != AccessDenied)
            return OpenFailed(error);

        // A process can allow limited queries while denying synchronization.
        // Use just the new handle for all checks, including the exit status.
        using var query = OpenProcess(QueryAccess, false, pid);
        return query.IsInvalid ? OpenFailed(Marshal.GetLastPInvokeError()) :
            CheckIdentity(query, pid, expectedCreated, expectedImage, canWait: false);
    }

    private static bool HasDifferentExecutable(int pid, string expectedImage)
    {
        // A protected process may deny OpenProcess even to limited queries.
        // A different executable in the Windows snapshot proves PID reuse.
        // A matching name alone cannot prove that the original owner is alive.
        string expected = Path.GetFileNameWithoutExtension(expectedImage);
        if (expected.Length == 0) return false;
        const uint snapshotProcesses = 2; // TH32CS_SNAPPROCESS
        using var snapshot = CreateToolhelp32Snapshot(snapshotProcesses, 0);
        if (snapshot.IsInvalid) return false;

        var entry = new ProcessEntry { Size = (uint)Marshal.SizeOf<ProcessEntry>() };
        for (bool found = Process32First(snapshot, ref entry); found; found = Process32Next(snapshot, ref entry))
        {
            if (entry.ProcessId != (uint)pid) continue;
            string? actual = Path.GetFileNameWithoutExtension(entry.Executable);
            return !string.IsNullOrEmpty(actual) && !actual.Equals(expected, StringComparison.OrdinalIgnoreCase);
        }
        return false;
    }

    private static OwnerCheck CheckIdentity(SafeProcessHandle process, int pid, long expectedCreated,
        string expectedImage, bool canWait)
    {
        OwnerCheck Activity()
        {
            if (canWait)
            {
                uint result = WaitForSingleObject(process, 0);
                return result switch
                {
                    0 => new(pid, OwnerState.Exited, 0, "WaitForSingleObject"),
                    258 => new(pid, OwnerState.Running, 0, "WaitForSingleObject"),
                    uint.MaxValue => new(pid, OwnerState.QueryFailed, Marshal.GetLastPInvokeError(), "WaitForSingleObject"),
                    _ => new(pid, OwnerState.QueryFailed, InvalidData, "WaitForSingleObject")
                };
            }

            if (!GetExitCodeProcess(process, out uint exit))
                return new(pid, OwnerState.QueryFailed, Marshal.GetLastPInvokeError(), "GetExitCodeProcess");
            return new(pid, exit == StillActive ? OwnerState.Running : OwnerState.Exited, 0, "GetExitCodeProcess");
        }

        OwnerCheck IdentityFailed(int error, string stage)
        {
            // The owner can exit after the first liveness check. Recheck the
            // same process object before treating an identity error as unknown.
            var activity = Activity();
            return new(pid, activity.State == OwnerState.Exited ? OwnerState.Exited : OwnerState.QueryFailed, error, stage);
        }

        var before = Activity();
        if (before.State != OwnerState.Running)
            return before;
        if (!GetProcessTimes(process, out long created, out _, out _, out _))
            return IdentityFailed(Marshal.GetLastPInvokeError(), "GetProcessTimes");
        if (created != expectedCreated)
            return new(pid, OwnerState.PidReused, 0, "creation-time");

        if (!TryReadImage(process, out string image, out int error))
            return IdentityFailed(error, "QueryFullProcessImageName");
        if (!image.Equals(expectedImage, StringComparison.OrdinalIgnoreCase))
            return new(pid, OwnerState.PidReused, 0, "image");

        var after = Activity();
        return after.State == OwnerState.Running ? new(pid, OwnerState.Running, 0, "identity") : after;
    }

    internal static bool TryRead(int pid, out Identity identity, out int error)
    {
        identity = default;
        error = 0;
        using var process = OpenProcess(QueryAccess, false, pid);
        if (process.IsInvalid) { error = Marshal.GetLastPInvokeError(); return false; }
        if (!GetExitCodeProcess(process, out uint exit)) { error = Marshal.GetLastPInvokeError(); return false; }
        if (exit != StillActive) { error = 1168; return false; }
        if (!GetProcessTimes(process, out long created, out _, out _, out _)) { error = Marshal.GetLastPInvokeError(); return false; }
        if (!TryReadImage(process, out string image, out error)) return false;
        identity = new(created, image);
        return true;
    }

    private static bool TryReadImage(SafeProcessHandle process, out string image, out int error)
    {
        var path = new StringBuilder(32768);
        uint length = (uint)path.Capacity;
        if (!QueryFullProcessImageName(process, 0, path, ref length))
        {
            error = Marshal.GetLastPInvokeError();
            image = "";
            return false;
        }
        error = 0;
        image = path.ToString();
        return true;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct ProcessEntry
    {
        internal uint Size, Usage, ProcessId;
        internal UIntPtr DefaultHeapId;
        internal uint ModuleId, ThreadCount, ParentProcessId;
        internal int BasePriority;
        internal uint Flags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)] internal string Executable;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern SafeFileHandle CreateToolhelp32Snapshot(uint flags, uint processId);
    [DllImport("kernel32.dll", EntryPoint = "Process32FirstW", ExactSpelling = true)]
    private static extern bool Process32First(SafeFileHandle snapshot, ref ProcessEntry entry);
    [DllImport("kernel32.dll", EntryPoint = "Process32NextW", ExactSpelling = true)]
    private static extern bool Process32Next(SafeFileHandle snapshot, ref ProcessEntry entry);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern SafeProcessHandle OpenProcess(uint access, bool inherit, int pid);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern uint WaitForSingleObject(SafeProcessHandle process, uint timeout);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool GetProcessTimes(SafeProcessHandle process, out long created, out long exited, out long kernel, out long user);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool GetExitCodeProcess(SafeProcessHandle process, out uint exitCode);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] private static extern bool QueryFullProcessImageName(SafeProcessHandle process, uint flags, StringBuilder path, ref uint length);
}
