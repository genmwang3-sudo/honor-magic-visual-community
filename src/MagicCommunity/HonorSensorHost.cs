using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography.X509Certificates;

namespace MagicCommunity;

// Ordinary temperature reads and explicit, user-confirmed performance access
// share one OEM process. Merely opening the panel never requests elevation.
internal sealed class HonorSensorHost
{
    internal static readonly string PathName = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "HONOR", "MagicAnimation", "MagicFunctionHost.exe");
    private static readonly string[] ModeFiles =
        ["MagicFunctionHost.exe", "PerfModeSdk.dll", "Util.dll", "secure_c.dll", "log4cplus.dll"];

    // Presence only. It never grants trust. Authorize pins and verifies the
    // publisher of every file again before the OEM process can start.
    internal static string? MissingModeFile(Func<string, bool> exists)
    {
        var directory = Path.GetDirectoryName(PathName)!;
        foreach (string file in ModeFiles)
            if (!exists(Path.Combine(directory, file))) return file;
        return null;
    }
    private readonly object gate = new();
    private bool launched;
    private long retryAfter;

    internal nint Resolve(Func<bool> signedIn, Func<nint> find, Func<bool> launch)
    {
        lock (gate)
        {
            if (!signedIn()) return 0;
            var window = find();
            if (window != 0 || authorizing || launched || Environment.TickCount64 < retryAfter) return window;
            // CPU and GPU can arrive together. Avoid starting a second host
            // or bringing one back over and over after a user closes it.
            if (!signedIn()) return 0;
            retryAfter = Environment.TickCount64 + 300_000;
            if (!launch()) return 0;
            launched = true;
            for (int i = 0; i < 40; ++i)
            {
                if ((window = find()) != 0) return signedIn() ? window : 0;
                Thread.Sleep(50);
            }
            return 0;
        }
    }

    // A temperature worker may own one ordinary instance. Never close an
    // externally started host or an elevated instance, even at the same path.
    private int ownedPid;
    private long ownedStart;
    private bool authorizing;

    internal bool Start()
    {
        if (!HonorPcManager.ServicesVisible || !SafeLocation() || HasHost()) return false;
        using var image = File.Open(PathName, FileMode.Open, FileAccess.Read, FileShare.Read);
        if (!TrustedPublisher(image) || !HonorPcManager.ServicesVisible) return false;
        using var started = Process.Start(new ProcessStartInfo(PathName)
        {
            UseShellExecute = false, CreateNoWindow = true, WindowStyle = ProcessWindowStyle.Hidden,
            WorkingDirectory = Path.GetDirectoryName(PathName)!
        });
        if (started == null) return false;
        ownedStart = started.StartTime.ToFileTimeUtc();
        ownedPid = started.Id;
        return true;
    }

    internal static bool VerifiedImage()
    {
        if (!SafeLocation()) return false;
        using var image = File.Open(PathName, FileMode.Open, FileAccess.Read, FileShare.Read);
        return TrustedPublisher(image);
    }

    private static bool SafeLocation()
    {
        if (!Path.IsPathFullyQualified(PathName) || !File.Exists(PathName)) return false;
        var directory = new FileInfo(PathName).Directory!;
        return (File.GetAttributes(PathName) & FileAttributes.ReparsePoint) == 0 &&
            (directory.Attributes & FileAttributes.ReparsePoint) == 0 &&
            (directory.Parent!.Attributes & FileAttributes.ReparsePoint) == 0;
    }

    private static bool HasHost()
    {
        using var current = Process.GetCurrentProcess();
        var hosts = Process.GetProcessesByName("MagicFunctionHost");
        try { return hosts.Any(host => host.SessionId == current.SessionId); }
        finally { foreach (var host in hosts) host.Dispose(); }
    }

    // Startup and explicit "授权读取" share this one consent path. Lock all
    // images until the vendor window belongs to the launched PID.
    private bool triedAuthorization;
    internal bool Authorize(Func<bool> current, Func<int> hostPid, Func<int, bool> closeOwned, bool startup = false)
    {
        lock (gate)
        {
            if (authorizing || (startup && triedAuthorization)) return false;
            triedAuthorization = true;
            authorizing = true;
        }
        List<FileStream> pinned = [];
        try
        {
            if (!current() || !SafeLocation()) return false;
            // A manager launched elsewhere owns its own lifetime. Never close
            // it or open another prompt just because the desktop restarted.
            if (startup && ownedPid == 0 && HasHost()) return false;
            string directory = Path.GetDirectoryName(PathName)!;
            foreach (string file in ModeFiles)
            {
                var path = Path.Combine(directory, file);
                if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0) return false;
                var image = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.Read);
                pinned.Add(image);
                if (!TrustedPublisher(image)) return false;
            }
            int pid = hostPid();
            if (pid != 0)
            {
                if (pid < 0 || pid != ownedPid) return false;
                using var previous = Process.GetProcessById(pid);
                if (previous.StartTime.ToFileTimeUtc() != ownedStart || previous.HasExited ||
                    !current() || !closeOwned(pid) || !previous.WaitForExit(1800)) return false;
                // On cancellation leave on-demand, unprivileged temperature recovery available.
                lock (gate) { launched = false; retryAfter = 0; ownedPid = 0; }
            }
            if (HasHost() || !current()) return false;
            using var started = Process.Start(new ProcessStartInfo(PathName)
            {
                UseShellExecute = true, Verb = "runas", WindowStyle = ProcessWindowStyle.Hidden,
                WorkingDirectory = directory
            });
            if (started == null) return false;
            for (int i = 0; i < 50 && current(); i++)
            {
                if (hostPid() == started.Id) return true;
                Thread.Sleep(50);
            }
            return false;
        }
        catch (Exception ex) when (ex is not OutOfMemoryException) { return false; }
        finally
        {
            foreach (var image in pinned) image.Dispose();
            lock (gate) authorizing = false;
        }
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct TrustFile
    {
        internal uint Size;
        [MarshalAs(UnmanagedType.LPWStr)] internal string Path;
        internal nint Handle, Subject;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct TrustData
    {
        internal uint Size;
        internal nint Callback, Client;
        internal uint Ui, Revocation, Choice;
        internal nint File;
        internal uint Action;
        internal nint State, Url;
        internal uint Flags, Context;
        internal nint Signature;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct CertificatePrefix { internal uint Size; internal nint Context; }

    // Verify the same locked file we start. Resolve the leaf of the chain
    // accepted by Windows, not a second unverified certificate from the PE.
    internal static bool TrustedPublisher(FileStream image)
    {
        var file = new TrustFile { Size = (uint)Marshal.SizeOf<TrustFile>(), Path = image.Name,
            Handle = image.SafeFileHandle.DangerousGetHandle() };
        var policy = new Guid("00AAC56B-CD44-11D0-8CC2-00C04FC295EE");
        var data = new TrustData { Size = (uint)Marshal.SizeOf<TrustData>(), Ui = 2, Choice = 1,
            Action = 1, Flags = 0x1000, File = Marshal.AllocHGlobal((int)file.Size) }; // cache only, no UI
        try
        {
            Marshal.StructureToPtr(file, data.File, false);
            if (WinVerifyTrust(-1, ref policy, ref data) != 0 || data.State == 0) return false;
            var provider = WTHelperProvDataFromStateData(data.State);
            var signer = provider == 0 ? 0 : WTHelperGetProvSignerFromChain(provider, 0, false, 0);
            var leaf = signer == 0 ? 0 : WTHelperGetProvCertFromChain(signer, 0);
            if (leaf == 0) return false;
            var cert = Marshal.PtrToStructure<CertificatePrefix>(leaf);
            if (cert.Size < Marshal.SizeOf<CertificatePrefix>() || cert.Context == 0) return false;
            using var x509 = new X509Certificate2(cert.Context);
            return string.Equals(x509.GetNameInfo(X509NameType.SimpleName, false),
                "Honor Device Co.,Ltd.", StringComparison.OrdinalIgnoreCase);
        }
        finally
        {
            data.Action = 2;
            if (data.State != 0) WinVerifyTrust(-1, ref policy, ref data);
            Marshal.DestroyStructure<TrustFile>(data.File);
            Marshal.FreeHGlobal(data.File);
            GC.KeepAlive(image);
        }
    }

    [DllImport("wintrust.dll", ExactSpelling = true)]
    private static extern int WinVerifyTrust(nint hwnd, ref Guid action, ref TrustData data);
    [DllImport("wintrust.dll", ExactSpelling = true)]
    private static extern nint WTHelperProvDataFromStateData(nint state);
    [DllImport("wintrust.dll", ExactSpelling = true)]
    private static extern nint WTHelperGetProvSignerFromChain(nint data, uint index, bool counter, uint counterIndex);
    [DllImport("wintrust.dll", ExactSpelling = true)]
    private static extern nint WTHelperGetProvCertFromChain(nint signer, uint index);
}
