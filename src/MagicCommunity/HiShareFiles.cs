using System.IO;
using System.Security.Cryptography;
using System.Text.Json;

namespace MagicCommunity;

internal sealed class HiShareProblem(string message) : Exception(message);

internal sealed class HiShareFiles
{
    internal const string CliDigest = "BF1020E7693F37A6F725ABD5AD267E25F628484145E141A480C609C1FFFC14D0";
    private const string TrayDigest = "893AD4A5A32058A0B2D102C693834075AF7D4C1EEA8693A54C35BDBA1B81166B";
    private readonly Action<string, string> write;
    private readonly string home;
    private string Binding => Path.Combine(home, "cli.json");
    internal string Provider => Path.Combine(home, "provider");
    internal string Pending => Path.Combine(home, "pending");

    internal HiShareFiles(string root, Action<string, string> atomicWrite)
    {
        home = Path.Combine(root, "data", "hishare");
        write = atomicWrite;
    }

    internal string? Remembered()
    {
        try
        {
            if (!File.Exists(Binding)) return null;
            using var reader = File.OpenRead(Binding);
            return reader.Length <= 65536 ? JsonSerializer.Deserialize<string?>(reader) : null;
        }
        catch (Exception e) when (e is IOException or JsonException or UnauthorizedAccessException) { return null; }
    }

    internal async Task Link(string selected, CancellationToken token)
    {
        using var verified = await Verify(selected, token);
        token.ThrowIfCancellationRequested();
        write(Binding, JsonSerializer.Serialize(verified.Name));
    }

    internal void Forget() => write(Binding, "null");

    internal static async Task<FileStream> Verify(string? path, CancellationToken token)
    {
        if (string.IsNullOrWhiteSpace(path)) throw new HiShareProblem("请先选择 HiShare 1.8.6 命令行程序。");
        string plain = LocalPath(path);
        if (!Path.GetExtension(plain).Equals(".exe", StringComparison.OrdinalIgnoreCase))
            throw new HiShareProblem("请选择 HiShare 1.8.6 的 CLI 可执行文件。");
        if (!File.Exists(plain)) throw new HiShareProblem("已关联的程序已移动或无法读取，请重新选择。");
        FileStream file;
        try { file = OpenPlain(plain); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        { throw new HiShareProblem("已关联的程序已移动或无法读取，请重新选择。"); }
        try
        {
            if (file.Length is < 1 or > 4 * 1024 * 1024)
                throw new HiShareProblem("程序与已核验的 1.8.6 CLI 不符，请重新选择。");
            string digest = Convert.ToHexString(await SHA256.HashDataAsync(file, token).ConfigureAwait(false));
            if (digest == TrayDigest) throw new HiShareProblem("选中的是托盘版，请选择 HiShare-cli-1.8.6.exe。");
            if (digest != CliDigest) throw new HiShareProblem("程序摘要与 1.8.6 CLI 不符，请重新选择原版文件。");
            return file; // Hold against replacement until the child exits.
        }
        catch { file.Dispose(); throw; }
    }

    internal static string LocalPath(string path)
    {
        if (!Path.IsPathFullyQualified(path) || path.Length < 3 || !char.IsAsciiLetter(path[0]) ||
            path[1] != ':' || path[2] != '\\' || path.AsSpan(2).Contains(':') || path.Any(char.IsControl))
            throw new HiShareProblem("请选择本机磁盘上的普通文件。");
        string full = Path.GetFullPath(path);
        if (new DriveInfo(Path.GetPathRoot(full)!).DriveType is not (DriveType.Fixed or DriveType.Removable))
            throw new HiShareProblem("请选择本机磁盘上的文件。");
        return full;
    }

    private static void CheckParents(string path)
    {
        for (var dir = new DirectoryInfo(path); dir != null; dir = dir.Parent)
            if ((dir.Attributes & FileAttributes.ReparsePoint) != 0)
                throw new HiShareProblem("请选择本机实际目录中的文件。");
    }

    internal static FileStream OpenPlain(string path)
    {
        path = LocalPath(path);
        CheckParents(Path.GetDirectoryName(path)!);
        if ((File.GetAttributes(path) & (FileAttributes.Directory | FileAttributes.ReparsePoint | FileAttributes.Device)) != 0)
            throw new HiShareProblem("请选择普通文件。");
        return new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 65536, true);
    }

    internal static FileStream OpenPayload(string path)
    {
        if (IsClipboardName(path)) throw new HiShareProblem("HiShare 将此保留名称用于剪贴板，请为普通文件改名后再发送。");
        var file = OpenPlain(path);
        if (file.Length <= 10L * 1024 * 1024 * 1024) return file;
        file.Dispose();
        throw new HiShareProblem("单文件上限为 10 GiB。");
    }

    private static bool IsClipboardName(string path) =>
        Path.GetFileName(path).Equals("Huawei Share.txt", StringComparison.OrdinalIgnoreCase);

    internal FileStream PrepareConfirmation()
    {
        string settings = Path.Combine(Provider, "HiShare", "config.json");
        Directory.CreateDirectory(Path.GetDirectoryName(settings)!);
        CheckParents(Path.GetDirectoryName(settings)!);
        write(settings, "{\"auto_accept\":false}");
        return OpenPlain(settings); // Applies only to this adapter's private upstream profile.
    }

    internal string NewIntake()
    {
        string dir = Path.Combine(home, "incoming", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(dir);
        CheckParents(dir);
        return dir;
    }

    private static bool OwnFile(string path, string directory) =>
        Path.IsPathFullyQualified(path) && Path.GetFullPath(path).StartsWith(
            Path.GetFullPath(directory) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);

    // Only the CLI's completed-file output reaches here. Partial downloads stay in this run's intake.
    internal bool Collect(string intake, string candidate)
    {
        if (!OwnFile(candidate, intake) || IsClipboardName(candidate)) return false;
        using (OpenPlain(candidate)) { }
        Directory.CreateDirectory(Pending);
        CheckParents(Pending);
        string name = Path.GetFileName(candidate);
        for (int i = 0; i < 1000; i++)
        {
            string target = Path.Combine(Pending, i == 0 ? name :
                $"{Path.GetFileNameWithoutExtension(name)} ({i}){Path.GetExtension(name)}");
            try { File.Move(candidate, target); return true; }
            catch (IOException) when (File.Exists(target)) { }
        }
        throw new HiShareProblem("暂存区存在过多同名文件。");
    }

    internal string[] Waiting()
    {
        if (!Directory.Exists(Pending)) return [];
        CheckParents(Pending);
        return Directory.EnumerateFiles(Pending).Where(p =>
            (File.GetAttributes(p) & FileAttributes.ReparsePoint) == 0).Take(100).ToArray();
    }

    internal async Task<bool> Save(string source, string destination, CancellationToken token)
    {
        if (!OwnFile(source, Pending) || !string.Equals(Path.GetDirectoryName(Path.GetFullPath(source)), Pending,
                StringComparison.OrdinalIgnoreCase)) throw new HiShareProblem("暂存文件已失效。");
        destination = LocalPath(destination);
        string dir = Path.GetDirectoryName(destination)!;
        CheckParents(dir);
        if (OwnFile(destination, home) || File.Exists(destination))
            throw new HiShareProblem("请选择暂存区以外的新文件名。");
        string temp = Path.Combine(dir, ".hishare-" + Guid.NewGuid().ToString("N") + ".tmp");
        using (var input = OpenPlain(source))
        {
            using var target = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None, 65536, true);
            try { await input.CopyToAsync(target, token); await target.FlushAsync(token); }
            catch { target.Dispose(); File.Delete(temp); throw; }
        }
        try { token.ThrowIfCancellationRequested(); File.Move(temp, destination); }
        finally { if (File.Exists(temp)) File.Delete(temp); }
        try { File.Delete(source); return true; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
    }

    internal void EndIntake(string dir)
    {
        string parent = Path.Combine(home, "incoming");
        if (Path.GetDirectoryName(dir) != parent || !Guid.TryParseExact(Path.GetFileName(dir), "N", out _) ||
            !Directory.Exists(dir)) return;
        CheckParents(dir);
        // Windows Directory.Delete does not follow directory reparse points.
        Directory.Delete(dir, recursive: true);
    }
}
