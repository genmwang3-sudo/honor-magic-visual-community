using System.IO;

namespace MagicCommunity;

internal sealed record DesktopDirectorySnapshot(HashSet<string> Visible, HashSet<string> Hidden, HashSet<string> All, HashSet<string> ReadableRoots)
{
    internal bool ConfirmsMissing(DesktopItem item) =>
        !item.IsVirtual && Path.IsPathFullyQualified(item.Target) &&
        Path.GetDirectoryName(item.Target) is { } parent && ReadableRoots.Contains(parent) &&
        !All.Contains(item.Target);
}

// A refresh can expose an empty/partial Explorer view before it is rebuilt.
// Reject that frame; never interpret it as authoritative deletion of positions.
public static class DesktopEnumerationGuard
{
    internal static bool IsMissingLocalReference(string target)
    {
        if(!Path.IsPathFullyQualified(target)||target.StartsWith(@"\\",StringComparison.Ordinal))return false;
        try
        {
            target=Path.TrimEndingDirectorySeparator(Path.GetFullPath(target));
            if(new DriveInfo(Path.GetPathRoot(target)!) is not {DriveType:DriveType.Fixed,IsReady:true})return false;
            try { _=File.GetAttributes(target);return false; }
            catch(Exception error) when(error is FileNotFoundException or DirectoryNotFoundException) { }

            // A missing file in a reachable local directory can be cleaned up.
            // An offline mount, redirected folder or inaccessible parent is inconclusive.
            var parent=Path.GetDirectoryName(target);
            if(parent is null)return false;
            for(;parent is not null;parent=Path.GetDirectoryName(parent))
                if((File.GetAttributes(parent)&(FileAttributes.Directory|FileAttributes.ReparsePoint))!=FileAttributes.Directory)return false;
            return true;
        }
        catch(Exception error) when(error is IOException or UnauthorizedAccessException or ArgumentException) { return false; }
    }

    internal static DesktopEnumerationSnapshot VerifyRootReferences(DesktopEnumerationSnapshot snapshot,string[] targets)
    {
        if(snapshot.PhysicalDesktop is null||targets.Length==0)return snapshot;
        var live=snapshot.Items.Select(item=>item.Target).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var missing=targets.Where(target=>!live.Contains(target)&&!snapshot.HiddenTargets.Contains(target))
            .Distinct(StringComparer.OrdinalIgnoreCase).Where(IsMissingLocalReference)
            .ToHashSet(StringComparer.OrdinalIgnoreCase);
        return snapshot with {MissingRootTargets=missing};
    }

    internal static DesktopDirectorySnapshot ReadPhysicalDesktop(IEnumerable<string> roots)
    {
        var result = new DesktopDirectorySnapshot(
            new(StringComparer.OrdinalIgnoreCase), new(StringComparer.OrdinalIgnoreCase),
            new(StringComparer.OrdinalIgnoreCase), new(StringComparer.OrdinalIgnoreCase));
        try
        {
            var paths = roots.Where(path => !string.IsNullOrWhiteSpace(path))
                .Select(path => Path.TrimEndingDirectorySeparator(Path.GetFullPath(path)))
                .Distinct(StringComparer.OrdinalIgnoreCase);
            foreach (string root in paths)
            {
                if (!Directory.Exists(root)) continue;
                foreach (string path in Directory.EnumerateFileSystemEntries(root))
                {
                    // Even a hidden entry still exists. A name that disappears
                    // while attributes are read is retried on the next refresh.
                    string fullPath = Path.GetFullPath(path);
                    result.All.Add(fullPath);
                    try
                    {
                        var entries=(File.GetAttributes(fullPath)&FileAttributes.Hidden)==0?result.Visible:result.Hidden;
                        entries.Add(fullPath);
                    }
                    catch (FileNotFoundException) { }
                    catch (DirectoryNotFoundException) { }
                }
                result.ReadableRoots.Add(root);
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            throw new DesktopEnumerationUnavailableException("桌面目录快照尚不可用。", error);
        }
        return result;
    }
    public static void Validate(IEnumerable<string> rawTargets,IEnumerable<string> visibleTargets,IEnumerable<string> physicalTargets)
    {
        var raw=rawTargets.ToHashSet(StringComparer.OrdinalIgnoreCase);var visible=visibleTargets.ToHashSet(StringComparer.OrdinalIgnoreCase);var physical=physicalTargets.ToHashSet(StringComparer.OrdinalIgnoreCase);
        if(!visible.IsSubsetOf(raw)||!physical.IsSubsetOf(raw)||!physical.IsSubsetOf(visible))
            throw new DesktopEnumerationUnavailableException($"桌面视图仍在刷新：Shell {raw.Count}，视图 {visible.Count}，文件系统 {physical.Count}；保留现有布局。");
    }
}
public sealed class DesktopEnumerationUnavailableException(string message,Exception? inner=null):Exception(message,inner);
