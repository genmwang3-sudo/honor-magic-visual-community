using System.IO;
using System.Security.Cryptography;
using System.Text;
namespace MagicCommunity;

internal sealed record DesktopShortcutInfo(bool Missing,string LaunchKey="",string WatchDirectory="",string WatchName="");

// Runs on DesktopIcons' existing STA. Never resolves/repairs a Shell link,
// launches its target, scans an installation, or deletes a user file.
internal static class DesktopShortcutPolicy
{
    internal static bool Eligible(DesktopItem item)=>!item.IsVirtual&&!item.IsFolder&&item.Target.EndsWith(".lnk",StringComparison.OrdinalIgnoreCase)&&Path.IsPathFullyQualified(item.Target)&&!item.Target.StartsWith(@"\\",StringComparison.Ordinal);
    internal static bool LocalReady(string path){try{return Path.IsPathFullyQualified(path)&&!path.StartsWith(@"\\",StringComparison.Ordinal)&&new DriveInfo(Path.GetPathRoot(path)!) is {DriveType:DriveType.Fixed,IsReady:true};}catch(Exception e)when(e is IOException or UnauthorizedAccessException or ArgumentException){return false;}}
    private static bool DefinitelyMissing(string path){
        if(!LocalReady(path))return false;
        try{File.GetAttributes(path);return false;}
        catch(Exception e)when(e is FileNotFoundException or DirectoryNotFoundException){
            // A disconnected junction/mount is not an uninstalled application.
            string? parent=Path.GetDirectoryName(path);
            for(int i=0;parent is not null&&i<64;i++,parent=Path.GetDirectoryName(parent))try{if((File.GetAttributes(parent)&FileAttributes.ReparsePoint)!=0)return false;}catch(FileNotFoundException){}catch(DirectoryNotFoundException){}catch(Exception failure)when(failure is IOException or UnauthorizedAccessException){return false;}
            return parent is null;
        }catch(Exception e)when(e is IOException or UnauthorizedAccessException or ArgumentException){return false;}
    }
    internal static DesktopShortcutInfo Read(string path){
        if(!LocalReady(path))return new(false);
        if(DefinitelyMissing(path))return new(true);
        if(!File.Exists(path)||new FileInfo(path).Length>1048576)return new(false);
        var link=ApplicationIconIdentity.ReadShortcut(path);string target=Environment.ExpandEnvironmentVariables(link.Path);
        if(!LocalReady(target)||!Path.GetExtension(target).Equals(".exe",StringComparison.OrdinalIgnoreCase))return new(false);
        // Watch only this executable (or its first missing path segment), not a
        // recursive installation tree. This also detects uninstallers that leave
        // both desktop and Start-menu shortcuts untouched.
        string watched=target;string? parent=Path.GetDirectoryName(watched);
        for(int i=0;parent is not null&&!Directory.Exists(parent)&&i<64;i++){watched=parent;parent=Path.GetDirectoryName(parent);}
        string directoryToWatch=parent??"",nameToWatch=Path.GetFileName(watched);
        if(DefinitelyMissing(target))return new(true,"",directoryToWatch,nameToWatch);
        if(!File.Exists(target))return new(false);
        string directory=Environment.ExpandEnvironmentVariables(link.Directory);
        if(Path.IsPathFullyQualified(directory))directory=Path.GetFullPath(directory);
        string launch=Path.GetFullPath(target).ToUpperInvariant()+"\0"+link.Arguments+"\0"+directory.ToUpperInvariant();
        return new(false,Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(launch))),directoryToWatch,nameToWatch);
    }
    private static string Key(DesktopItem item,DesktopShortcutInfo? info)=>info is {Missing:false,LaunchKey.Length:>0}?(item.Name.EndsWith(".lnk",StringComparison.OrdinalIgnoreCase)?item.Name[..^4]:item.Name).ToUpperInvariant()+"\0"+info.LaunchKey:"";
    internal static List<DesktopItem> Filter(IEnumerable<DesktopItem> items,Func<DesktopItem,DesktopShortcutInfo?>? lookup,LayoutState state){
        var boxItems = state.Boards.SelectMany(board => board.Boxes)
            .SelectMany(box => box.SourceShortcut is { } shortcut ? box.Items.Prepend(shortcut) : box.Items);
        var preferred = state.Boards.SelectMany(board => board.RootItems).Concat(boxItems)
            .Select(item => item.Target).Distinct(StringComparer.OrdinalIgnoreCase)
            .Select((path, index) => (path, index)).ToDictionary(row => row.path, row => row.index, StringComparer.OrdinalIgnoreCase);
        var seen=new HashSet<string>(StringComparer.Ordinal);var paths=new HashSet<string>(StringComparer.OrdinalIgnoreCase);var kept=new List<DesktopItem>();
        foreach(var item in items.OrderBy(i=>preferred.GetValueOrDefault(i.Target,int.MaxValue))){
            if(!paths.Add(item.Target))continue;
            var info=lookup?.Invoke(item);if(info?.Missing==true)continue;string key=Key(item,info);
            if(key.Length==0||seen.Add(key))kept.Add(item);
        }return kept;
    }
    internal static int Prune(LayoutState state,Func<DesktopItem,DesktopShortcutInfo?>? lookup){
        int removed=0;
        foreach(var board in state.Boards){int before=removed;var seen=new HashSet<string>(StringComparer.Ordinal);var paths=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach(var item in board.RootItems.ToArray()){
                // Same-path references share one grid identity. Retain the
                // survivor's placements when removing a duplicate reference.
                if(!paths.Add(item.Target)){board.RootItems.Remove(item);removed++;continue;}
                var info=lookup?.Invoke(item);string key=Key(item,info);
                if(info?.Missing==true||key.Length>0&&!seen.Add(key)){board.RootItems.Remove(item);DesktopPages.Forget(board,DesktopGridActions.ItemKey(item));removed++;}
            }
            foreach(var box in board.Boxes)removed+=box.Items.RemoveAll(item=>lookup?.Invoke(item)?.Missing==true);
            if(removed!=before)DesktopGridActions.ReconcileBoard(board);
        }return removed;
    }
}
