using System.Diagnostics;
using System.Net;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Security.Principal;
using System.Text;

namespace Magic.Interconnect.Host;

internal static class Platform
{
    internal const int TextLimit = 1_000_000;
    private static readonly byte[] Entropy = Encoding.UTF8.GetBytes("MagicCalendarLab-v2-CurrentUser");

    internal static string Credential(string input, bool protect)
    {
        if (input.Length > TextLimit) throw new InvalidDataException("credential_size");
        var source = protect ? Encoding.UTF8.GetBytes(input) : Convert.FromBase64String(input.Trim());
        try
        {
            var result = protect
                ? ProtectedData.Protect(source, Entropy, DataProtectionScope.CurrentUser)
                : ProtectedData.Unprotect(source, Entropy, DataProtectionScope.CurrentUser);
            try { return protect ? Convert.ToBase64String(result) : Encoding.UTF8.GetString(result); }
            finally { CryptographicOperations.ZeroMemory(result); }
        }
        finally { CryptographicOperations.ZeroMemory(source); }
    }

    [DllImport("shell32.dll", ExactSpelling = true)]
    private static extern int SHGetKnownFolderPath(ref Guid id, uint flags, IntPtr token, out IntPtr path);

    internal static string Downloads(bool open)
    {
        var id = new Guid("374DE290-123F-4565-9164-39C4925E467B");
        IntPtr pointer = IntPtr.Zero;
        try
        {
            // Resolve the registered path. File receipt creates it only when needed.
            Marshal.ThrowExceptionForHR(SHGetKnownFolderPath(ref id, 0x4000, IntPtr.Zero, out pointer));
            string directory = Marshal.PtrToStringUni(pointer) ?? throw new IOException("downloads_unavailable");
            if (!Path.IsPathFullyQualified(directory)) throw new IOException("downloads_unavailable");
            if (open)
            {
                Directory.CreateDirectory(directory);
                var explorer = new ProcessStartInfo(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe"))
                    { UseShellExecute = false };
                explorer.ArgumentList.Add(directory);
                Process.Start(explorer)?.Dispose();
            }
            return directory;
        }
        finally { if (pointer != IntPtr.Zero) Marshal.FreeCoTaskMem(pointer); }
    }

    internal static void SecureDirectory(string directory)
    {
        var info = new DirectoryInfo(directory);
        for (var at = info; at != null; at = at.Parent)
            if (at.Exists && at.Attributes.HasFlag(FileAttributes.ReparsePoint)) throw new IOException("session_path_redirected");
        var acl = new DirectorySecurity();
        acl.SetAccessRuleProtection(true, false);
        using var user = WindowsIdentity.GetCurrent();
        foreach (var sid in new[] {user.User!, new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null)})
            acl.AddAccessRule(new FileSystemAccessRule(sid, FileSystemRights.FullControl,
                InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit, PropagationFlags.None, AccessControlType.Allow));
        if (info.Exists) info.SetAccessControl(acl);
        else { info.Parent!.Create(); info.Create(acl); }
    }

    internal static byte[]? Previous(string path, int limit = 32768)
    {
        var file = new FileInfo(path);
        if (!file.Exists) return null;
        if (file.Length > limit || file.Attributes.HasFlag(FileAttributes.ReparsePoint)) throw new IOException("unexpected_session_record");
        return File.ReadAllBytes(path);
    }

    internal static void Atomic(string path, byte[] value)
    {
        string pending = path + ".pending-" + Guid.NewGuid().ToString("N");
        try
        {
            using (var output = new FileStream(pending, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            { output.Write(value); output.Flush(true); }
            File.Move(pending, path, true);
        }
        finally { File.Delete(pending); }
    }

    internal static void Restore(string path, byte[]? before, byte[]? written)
    {
        if (written == null || before != null && before.AsSpan().SequenceEqual(written) || Previous(path) is not { } current || !current.AsSpan().SequenceEqual(written)) return;
        if (before == null) File.Delete(path); else Atomic(path, before);
    }

    internal static void Identity(string directory, string address, string? expectedPeer, DateTimeOffset now)
    {
        if (!MagicCommunity.InterconnectLanMonitor.Private(address)) throw new IOException("invalid_lan_address");
        using var owner = new FileStream(Path.Combine(directory, "identity.lock"), FileMode.OpenOrCreate,
            FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose);
        string keyPath = Path.Combine(directory, "server-key.dpapi"), certPath = Path.Combine(directory, "server-cert.pem");
        var key = Previous(keyPath);
        var cert = Previous(certPath);
        if ((expectedPeer != null || File.Exists(Path.Combine(directory, "pairing-state-v2.json"))) && (key == null || cert == null)
            || key == null && cert != null) throw new IOException("receiver_identity_incomplete");

        using var rsa = RSA.Create(2048);
        if (key != null) rsa.ImportFromPem(Credential(Encoding.UTF8.GetString(key), false));
        byte[] publicKey = rsa.ExportSubjectPublicKeyInfo();
        string peer = Convert.ToHexStringLower(SHA256.HashData(publicKey));
        if (expectedPeer != null && peer != expectedPeer) throw new IOException("receiver_identity_changed");
        if (cert != null)
        {
            using var old = X509Certificate2.CreateFromPem(Encoding.UTF8.GetString(cert));
            if (!CryptographicOperations.FixedTimeEquals(old.PublicKey.ExportSubjectPublicKeyInfo(), publicKey))
                throw new IOException("receiver_identity_changed");
            if (old.NotAfter.ToUniversalTime() > now.UtcDateTime.AddDays(1)) return;
        }
        var request = new CertificateRequest("CN=Magic Interconnect", rsa, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
        var san = new SubjectAlternativeNameBuilder();
        san.AddIpAddress(IPAddress.Parse(address));
        request.CertificateExtensions.Add(san.Build());
        request.CertificateExtensions.Add(new X509BasicConstraintsExtension(false, false, 0, true));
        using var next = request.CreateSelfSigned(now.AddMinutes(-10), now.AddDays(90));
        var pem = Encoding.UTF8.GetBytes(next.ExportCertificatePem());
        byte[]? created = null;
        try
        {
            if (key == null)
            {
                created = Encoding.UTF8.GetBytes(Credential(rsa.ExportPkcs8PrivateKeyPem(), true));
                Atomic(keyPath, created);
            }
            Atomic(certPath, pem);
        }
        catch { Restore(keyPath, key, created); throw; }
    }
}
