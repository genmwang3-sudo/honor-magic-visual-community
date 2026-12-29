using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace MagicCommunity;

internal static class NativeDesktopMediaFallback
{
    internal sealed record Track(string ExeName, string AppName, string Title, string Artist);

    private static readonly Dictionary<string, (string AppName, bool ArtistFirst)> KnownPlayers =
        new(StringComparer.OrdinalIgnoreCase)
        {
            ["cloudmusic.exe"] = ("网易云音乐", false),
            ["qqmusic.exe"] = ("QQ 音乐", false),
            ["kugou.exe"] = ("酷狗音乐", true),
            ["kugoumusic.exe"] = ("酷狗音乐", true),
            ["kwmusic.exe"] = ("酷我音乐", false),
            ["kuwo.exe"] = ("酷我音乐", false),
            ["spotify.exe"] = ("Spotify", true),
            ["foobar2000.exe"] = ("foobar2000", true),
        };

    private static readonly string[] TrailingSuffixes =
    [
        " - 网易云音乐",
        " - QQ音乐",
        " - QQ 音乐",
        " - 酷狗音乐",
        " - 酷我音乐",
        " - foobar2000",
        " [foobar2000]",
    ];

    private static readonly HashSet<string> IdleTitles = new(StringComparer.OrdinalIgnoreCase)
    {
        "网易云音乐",
        "QQ音乐",
        "QQ 音乐",
        "酷狗音乐",
        "酷我音乐",
        "Spotify",
        "Spotify Free",
        "Spotify Premium",
        "foobar2000",
    };

    private static readonly string[] Separators = [" - ", " – ", " — "];

    private static readonly object CacheGate = new();
    private static long cacheExpiresAt;
    private static Track? cachedTrack;

    internal static (string Title, string Artist)? ParseWindowTitle(string exeName, string windowTitle)
    {
        if (string.IsNullOrWhiteSpace(exeName) || !KnownPlayers.TryGetValue(exeName, out var info))
            return null;

        string text = (windowTitle ?? "").Trim();
        foreach (string suffix in TrailingSuffixes)
        {
            if (text.EndsWith(suffix, StringComparison.OrdinalIgnoreCase))
            {
                text = text[..^suffix.Length].Trim();
                break;
            }
        }

        if (text.Length == 0 || IdleTitles.Contains(text))
            return null;

        int sepIndex = -1;
        int sepLen = 0;
        foreach (string sep in Separators)
        {
            int idx = text.IndexOf(sep, StringComparison.Ordinal);
            if (idx > 0 && (sepIndex < 0 || idx < sepIndex))
            {
                sepIndex = idx;
                sepLen = sep.Length;
            }
        }

        if (sepIndex <= 0)
            return null;

        string left = text[..sepIndex].Trim();
        string right = text[(sepIndex + sepLen)..].Trim();
        if (left.Length == 0 || right.Length == 0)
            return null;

        return info.ArtistFirst ? (right, left) : (left, right);
    }

    internal static Track? TryDetect()
    {
        long now = Environment.TickCount64;
        lock (CacheGate)
        {
            if (now < cacheExpiresAt)
                return cachedTrack;
        }

        Track? found = ScanWindows();
        lock (CacheGate)
        {
            cachedTrack = found;
            cacheExpiresAt = Environment.TickCount64 + 1500;
        }
        return found;
    }

    private static Track? ScanWindows()
    {
        Track? result = null;
        var titleBuf = new StringBuilder(512);
        var pathBuf = new StringBuilder(1024);

        try
        {
            EnumWindows((hwnd, _) =>
            {
                if (!IsWindowVisible(hwnd) && !IsIconic(hwnd))
                    return true;

                int len = GetWindowTextLengthW(hwnd);
                if (len <= 0 || len >= 512)
                    return true;

                titleBuf.Clear();
                int copied = GetWindowTextW(hwnd, titleBuf, titleBuf.Capacity);
                if (copied <= 0)
                    return true;

                GetWindowThreadProcessId(hwnd, out uint pid);
                if (pid == 0)
                    return true;

                string? exeName = TryGetProcessExeName(pid, pathBuf);
                if (exeName is null)
                    return true;

                var parsed = ParseWindowTitle(exeName, titleBuf.ToString());
                if (parsed is null)
                    return true;

                if (KnownPlayers.TryGetValue(exeName, out var info))
                {
                    result = new Track(exeName, info.AppName, parsed.Value.Title, parsed.Value.Artist);
                    return false;
                }
                return true;
            }, IntPtr.Zero);
        }
        catch
        {
            return null;
        }

        return result;
    }

    private static string? TryGetProcessExeName(uint pid, StringBuilder buffer)
    {
        const uint ProcessQueryLimitedInformation = 0x1000;
        IntPtr handle = OpenProcess(ProcessQueryLimitedInformation, false, pid);
        if (handle == IntPtr.Zero)
            return null;

        try
        {
            buffer.Clear();
            int size = buffer.Capacity;
            if (!QueryFullProcessImageNameW(handle, 0, buffer, ref size) || size <= 0)
                return null;
            return Path.GetFileName(buffer.ToString(0, size));
        }
        finally
        {
            CloseHandle(handle);
        }
    }

    private delegate bool EnumWindowsProc(IntPtr hwnd, IntPtr lParam);

    [DllImport("user32.dll")]
    private static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);

    [DllImport("user32.dll")]
    private static extern bool IsWindowVisible(IntPtr hWnd);

    [DllImport("user32.dll")]
    private static extern bool IsIconic(IntPtr hWnd);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetWindowTextLengthW(IntPtr hWnd);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetWindowTextW(IntPtr hWnd, StringBuilder lpString, int nMaxCount);

    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint lpdwProcessId);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr OpenProcess(uint dwDesiredAccess, bool bInheritHandle, uint dwProcessId);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool QueryFullProcessImageNameW(IntPtr hProcess, int dwFlags, StringBuilder lpExeName, ref int lpdwSize);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool CloseHandle(IntPtr hObject);
}
