using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

internal static class NativeWindowsStartStyleIdentity
{
    internal static bool SameUserSession(int pid)
    {
        using var own = WindowsIdentity.GetCurrent();
        using var process = OpenProcess(0x1000, false, pid);
        if (process.IsInvalid || !ProcessIdToSessionId((uint)pid, out uint session) ||
            !ProcessIdToSessionId((uint)Environment.ProcessId, out uint ownSession) || session != ownSession ||
            !OpenProcessToken(process, 8, out var token)) return false;
        using (token)
        using (var identity = new WindowsIdentity(token.DangerousGetHandle()))
            return own.User is { } user && identity.User == user;
    }

    internal static bool Matches(int pid, ulong created, string expectedImage)
    {
        try
        {
            return created <= long.MaxValue && NativeTaskbarProcessIdentity.TryRead(pid, out var read, out _) &&
                read.Created == (long)created && StringComparer.OrdinalIgnoreCase.Equals(ResolveImage(read.Image), ResolveImage(expectedImage)) &&
                SameUserSession(pid) && NativeTaskbarProcessIdentity.CheckOwner(pid, read.Created, read.Image).State == NativeTaskbarProcessIdentity.OwnerState.Running;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or Win32Exception or ArgumentException) { return false; }
    }

    private static string ResolveImage(string image)
    {
        using var file = File.OpenHandle(image, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        var text = new StringBuilder(32768);
        uint length = GetFinalPathNameByHandle(file, text, (uint)text.Capacity, 0);
        if (length == 0 || length >= text.Capacity) throw new Win32Exception();
        string path = text.ToString();
        return path.StartsWith(@"\\?\UNC\", StringComparison.OrdinalIgnoreCase) ? @"\\" + path[8..] :
            path.StartsWith(@"\\?\", StringComparison.Ordinal) ? path[4..] : path;
    }

    internal static NativeStartStyleTarget? FindTarget()
    {
        string expected = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows),
            "SystemApps", "Microsoft.Windows.StartMenuExperienceHost_cw5n1h2txyewy", "StartMenuExperienceHost.exe");
        NativeStartStyleTarget? found = null;
        foreach (var process in Process.GetProcessesByName("StartMenuExperienceHost"))
            using (process)
            {
                try
                {
                    if (!NativeTaskbarProcessIdentity.TryRead(process.Id, out var identity, out _) || identity.Created <= 0 ||
                        !Matches(process.Id, (ulong)identity.Created, expected)) continue;
                    // Ambiguous identities must be resolved by the next real
                    // visibility event, not by choosing a random process.
                    if (found is not null) return null;
                    found = new(process.Id, (ulong)identity.Created);
                }
                catch (Exception error) when (error is Win32Exception or InvalidOperationException or ArgumentException or UnauthorizedAccessException) { }
            }
        return found;
    }

    [DllImport("kernel32.dll", SetLastError = true)] private static extern SafeProcessHandle OpenProcess(uint access, bool inherit, int pid);
    [DllImport("advapi32.dll", SetLastError = true)] private static extern bool OpenProcessToken(SafeProcessHandle process, uint access, out SafeAccessTokenHandle token);
    [DllImport("kernel32.dll", SetLastError = true)] private static extern bool ProcessIdToSessionId(uint pid, out uint session);
    [DllImport("kernel32.dll", EntryPoint = "GetFinalPathNameByHandleW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern uint GetFinalPathNameByHandle(SafeFileHandle file, StringBuilder text, uint count, uint flags);
}
