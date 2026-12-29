using System.IO;
using System.Runtime.InteropServices;

namespace MagicCommunity;

// Lightweight FileSystemWatcher for the user's Downloads folder.
// Emits FileCompleted only after browser temp files are finalized/renamed and unlocked.
internal sealed class DownloadCaptureWatcher : IDisposable
{
    private static readonly string[] IgnoredExtensions =
    [
        ".crdownload", ".part", ".tmp", ".temp", ".download",
        ".opdownload", ".partial", ".!ut", ".aria2"
    ];

    private static readonly Guid DownloadsFolderId = new("374DE290-123F-4565-9164-39C4925E467B");

    private readonly FileSystemWatcher? watcher;
    private readonly object gate = new();
    private readonly Dictionary<string, long> recent = new(StringComparer.OrdinalIgnoreCase);
    private readonly CancellationTokenSource lifetime = new();
    private bool disposed;

    internal event Action<string>? FileCompleted;

    internal DownloadCaptureWatcher(string? directory = null)
    {
        string target = string.IsNullOrWhiteSpace(directory) ? ResolveDownloadsDirectory() : directory;
        if (!Directory.Exists(target)) return;

        try
        {
            watcher = new FileSystemWatcher(target)
            {
                IncludeSubdirectories = false,
                NotifyFilter = NotifyFilters.FileName | NotifyFilters.Size | NotifyFilters.CreationTime,
                EnableRaisingEvents = true
            };
            watcher.Created += OnFileEvent;
            watcher.Renamed += OnRenamedEvent;
        }
        catch
        {
            watcher?.Dispose();
            watcher = null;
        }
    }

    internal static bool IsIgnoredFileName(string? name)
    {
        if (string.IsNullOrWhiteSpace(name)) return true;
        string leaf = Path.GetFileName(name);
        if (string.IsNullOrWhiteSpace(leaf)) return true;
        if (string.Equals(leaf, "desktop.ini", StringComparison.OrdinalIgnoreCase)) return true;
        if (leaf.StartsWith("~$", StringComparison.Ordinal)) return true;
        if (leaf.StartsWith('.')) return true;

        string ext = Path.GetExtension(leaf);
        foreach (string ignored in IgnoredExtensions)
        {
            if (string.Equals(ext, ignored, StringComparison.OrdinalIgnoreCase))
                return true;
        }
        return false;
    }

    private void OnFileEvent(object sender, FileSystemEventArgs e) => ScheduleVerify(e.FullPath);

    private void OnRenamedEvent(object sender, RenamedEventArgs e) => ScheduleVerify(e.FullPath);

    private void ScheduleVerify(string fullPath)
    {
        if (disposed || IsIgnoredFileName(fullPath)) return;

        var token = lifetime.Token;
        _ = Task.Run(async () =>
        {
            try
            {
                await Task.Delay(500, token).ConfigureAwait(false);
                if (token.IsCancellationRequested || IsIgnoredFileName(fullPath)) return;

                if (!File.Exists(fullPath)) return;
                var info = new FileInfo(fullPath);
                if ((info.Attributes & (FileAttributes.Hidden | FileAttributes.Temporary | FileAttributes.Directory)) != 0)
                    return;
                if (info.Length <= 0) return;

                // Ensure the writer released its exclusive lock (common while finalizing downloads).
                using (var stream = new FileStream(fullPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                {
                    if (stream.Length <= 0) return;
                }

                long now = Environment.TickCount64;
                lock (gate)
                {
                    if (recent.TryGetValue(fullPath, out long last) && now - last < 5000)
                        return;
                    if (recent.Count > 128) recent.Clear();
                    recent[fullPath] = now;
                }

                FileCompleted?.Invoke(fullPath);
            }
            catch (OperationCanceledException) { }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException)
            {
                // Still locked by browser/AV or already removed; skip quietly.
            }
        }, token);
    }

    private static string ResolveDownloadsDirectory()
    {
        try
        {
            if (SHGetKnownFolderPath(in DownloadsFolderId, 0, IntPtr.Zero, out nint ptr) == 0 && ptr != IntPtr.Zero)
            {
                try
                {
                    string? path = Marshal.PtrToStringUni(ptr);
                    if (!string.IsNullOrWhiteSpace(path) && Directory.Exists(path))
                        return path;
                }
                finally
                {
                    Marshal.FreeCoTaskMem(ptr);
                }
            }
        }
        catch { }
        return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "Downloads");
    }

    public void Dispose()
    {
        if (disposed) return;
        disposed = true;
        lifetime.Cancel();
        if (watcher is not null)
        {
            watcher.EnableRaisingEvents = false;
            watcher.Created -= OnFileEvent;
            watcher.Renamed -= OnRenamedEvent;
            watcher.Dispose();
        }
        lifetime.Dispose();
    }

    [DllImport("shell32.dll")]
    private static extern int SHGetKnownFolderPath(in Guid rfid, uint dwFlags, IntPtr hToken, out nint ppszPath);
}
