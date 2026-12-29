using System.IO;
using Microsoft.Win32;

namespace MagicCommunity;

internal sealed record StartRecentItem(string Id, string Name, string Link, long LastWriteTicks);

internal static class WindowsStartRecent
{
    private const string Explorer = @"Software\Microsoft\Windows\CurrentVersion\Explorer";
    private const string ExplorerPolicy = @"Software\Microsoft\Windows\CurrentVersion\Policies\Explorer";
    private static string Folder => Environment.GetFolderPath(Environment.SpecialFolder.Recent);

    private static bool Enabled()
    {
        using var advanced = Registry.CurrentUser.OpenSubKey(Explorer + @"\Advanced");
        using var userPolicy = Registry.CurrentUser.OpenSubKey(ExplorerPolicy);
        using var machinePolicy = Registry.LocalMachine.OpenSubKey(ExplorerPolicy);
        return advanced?.GetValue("Start_TrackDocs") is not 0 &&
            userPolicy?.GetValue("NoRecentDocsHistory") is not 1 &&
            machinePolicy?.GetValue("NoRecentDocsHistory") is not 1 &&
            userPolicy?.GetValue("NoRecentDocsMenu") is not 1 &&
            machinePolicy?.GetValue("NoRecentDocsMenu") is not 1;
    }

    private static bool Usable(FileInfo link) =>
        link.Exists && link.Extension.Equals(".lnk", StringComparison.OrdinalIgnoreCase) &&
        !link.Attributes.HasFlag(FileAttributes.ReparsePoint) && link.Length is > 0 and <= 1_048_576;

    internal static StartRecentItem[] Read(CancellationToken cancellation)
    {
        try
        {
            if (!Enabled() || !WindowsStartSearch.IsLocalPath(Folder)) return [];
            return ReadDirectory(Folder, cancellation);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or System.Security.SecurityException)
        { return []; }
    }

    internal static StartRecentItem[] ReadDirectory(string directory, CancellationToken cancellation)
    {
        var links = new List<FileInfo>();
        foreach (var link in new DirectoryInfo(directory).EnumerateFiles("*.lnk", SearchOption.TopDirectoryOnly))
        {
            cancellation.ThrowIfCancellationRequested();
            try { if (Usable(link)) links.Add(link); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
        }
        return links.OrderByDescending(link => link.LastWriteTimeUtc)
            .ThenBy(link => link.Name, StringComparer.OrdinalIgnoreCase).Take(4)
            .Select(link => {
                string name = Path.GetFileNameWithoutExtension(link.Name);
                if (name.Length > 128) name = name[..(char.IsHighSurrogate(name[127]) ? 127 : 128)];
                return new StartRecentItem("apps-recent:" + WindowsStartCatalog.Id(link.FullName), name, link.FullName, link.LastWriteTimeUtc.Ticks);
            }).ToArray();
    }

    internal static bool CanOpen(string path)
    {
        try
        {
            return Enabled() && WindowsStartSearch.IsLocalPath(Folder) && WindowsStartSearch.IsLocalPath(path) &&
                string.Equals(Path.GetDirectoryName(path), Folder, StringComparison.OrdinalIgnoreCase) && Usable(new FileInfo(path));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or System.Security.SecurityException)
        { return false; }
    }
}
