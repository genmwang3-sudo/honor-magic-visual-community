using System.IO;
using System.Text.Json;

namespace MagicCommunity;

// An A-class folder keeps its original references in layout, never in a fake
// shortcut or a physical staging directory. SourceDirectory reuses the existing
// C/B directory projection, watcher, sort, open and Shell safety machinery.
public sealed class VirtualFolderDirectoryLink
{
    public List<DesktopItem> OriginalItems {get;set;}=[];
    public FolderSortSettings? OriginalSort {get;set;}
}
internal static class VirtualFolderDirectory
{
    internal const int LayoutVersion=16;
    internal sealed record Plan(string Directory,FileIdentity Identity,DesktopItem[] Items);
    internal static bool Eligible(Box box)=>box.SourceShortcut is null&&(box.SourceDirectory is null||box.DirectoryLink is not null);
    internal static bool IsCommand(string? operation,string? kind)=>operation=="folder-action"&&kind is "folder-address-edit" or "folder-address-clear";
    internal static IEnumerable<DesktopItem> References(Box box)=>box.Items.Concat(box.DirectoryLink?.OriginalItems??[]);
    private static T Copy<T>(T value)=>JsonSerializer.Deserialize<T>(JsonSerializer.Serialize(value,StateStore.Json),StateStore.Json)!;
    private static string Stamp(object? value)=>JsonSerializer.Serialize(value,StateStore.Json);
    private static bool Same(string? a,string? b)=>WindowsFolderExpansion.Same(a,b);
    internal static string DirectoryPath(string value,IEnumerable<string>? desktopRoots=null)
    {
        string path=WindowsFolderExpansion.DirectoryPath(Environment.ExpandEnvironmentVariables(value.Trim().Trim('"')));
        if(path.StartsWith(@"\\",StringComparison.Ordinal)||!DesktopShortcutPolicy.LocalReady(path))
            throw new LayoutEditException("请选择已就绪本地磁盘上的普通文件夹。");
        foreach(string desktop in desktopRoots??ManagedDesktopFiles.DesktopRoots()){
            if(string.IsNullOrWhiteSpace(desktop))continue;
            string root=Path.TrimEndingDirectorySeparator(Path.GetFullPath(desktop));
            if(Same(root,path)||root.StartsWith(path+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))
                throw new LayoutEditException("不能关联桌面本身或包含桌面的上级目录；返回桌面收纳请使用专用入口。");
        }
        var ancestors=new List<string>();
        for(string? at=path;at is not null;at=Path.GetDirectoryName(at))ancestors.Add(at);
        // Inspect root-to-leaf, so a known parent junction is rejected before
        // probing its child path. No unconfirmed input is probed on the UI thread.
        foreach(string at in ancestors.AsEnumerable().Reverse())
            if((File.GetAttributes(at)&FileAttributes.ReparsePoint)!=0)
                throw new LayoutEditException("关联路径包含链接或云占位目录，请选择普通本地文件夹。");
        return WindowsFolderExpansion.RequireOrdinaryDirectory(path);
    }
    internal static Plan Prepare(string value)
    {
        string path=DirectoryPath(value);var identity=ManagedDesktopFiles.NativeIdentity(path);
        var items=WindowsFolderExpansion.Read(path);
        var plan=new Plan(path,identity,items);Verify(plan);return plan;
    }
    internal static void Verify(Plan plan)
    {
        if(!Same(DirectoryPath(plan.Directory),plan.Directory)||ManagedDesktopFiles.NativeIdentity(plan.Directory)!=plan.Identity)
            throw new LayoutEditException("读取期间目录身份已变化，原收纳内容已保留，请重新选择。");
    }
    internal static Box Require(LayoutState state,string boardId,string folderId,long revision,bool readOnly=false,bool filesBusy=false)
    {
        if(readOnly||filesBusy||state.Revision!=revision)throw new LayoutEditException("大文件夹或布局已变化，请重新打开菜单。");
        var box=state.Boards.SingleOrDefault(b=>b.Id==boardId)?.Boxes.SingleOrDefault(b=>b.Id==folderId)
            ??throw new LayoutEditException("大文件夹已变化，请重新打开菜单。");
        if(!Eligible(box))throw new LayoutEditException("仅虚拟大文件夹支持指定文件夹地址；Windows 文件夹及快捷方式保持原行为。");
        return box;
    }
    internal static void Bind(LayoutState state,string boardId,string folderId,long revision,Plan plan)
    {
        var box=Require(state,boardId,folderId,revision);Verify(plan);
        var others=state.Boards.SelectMany(b=>b.Boxes).Where(b=>b.Id!=folderId).ToArray();
        if(others.Any(b=>Same(b.SourceDirectory,plan.Directory)))throw new LayoutEditException("该目录已经展开或关联，请使用已有的大文件夹。");
        if(others.Count(b=>b.SourceDirectory is not null)>=64)throw new LayoutEditException("Windows 目录视图最多 64 个，原内容已保留。");
        if(plan.Items.Length>WindowsFolderExpansion.Limit||plan.Items.Any(i=>i.IsVirtual||!WindowsFolderExpansion.Direct(plan.Directory,i.Target)))throw new LayoutEditException("读取的直接子项无效，原内容已保留。");
        var expanded=others.Select(WindowsFolderExpansion.Origin).OfType<string>().ToHashSet(StringComparer.OrdinalIgnoreCase);
        var link=box.DirectoryLink??new VirtualFolderDirectoryLink{OriginalItems=Copy(box.Items),OriginalSort=Copy(box.SortSettings)};
        box.DirectoryLink=link;box.SourceDirectory=plan.Directory;box.Items=Copy(plan.Items.Where(i=>!expanded.Contains(i.Target)).ToList());box.SortSettings=null;
        state.SchemaVersion=Math.Max(LayoutVersion,state.SchemaVersion);
    }
    internal static void Clear(LayoutState state,string boardId,string folderId,long revision)
    {
        var box=Require(state,boardId,folderId,revision);
        var link=box.DirectoryLink??throw new LayoutEditException("当前已是桌面收纳。");
        box.Items=Copy(link.OriginalItems);box.SortSettings=Copy(link.OriginalSort);box.SourceDirectory=null;box.DirectoryLink=null;
    }
    internal static void Validate(LayoutState state)
    {
        foreach(var box in state.Boards.SelectMany(b=>b.Boxes).Where(b=>b.DirectoryLink is not null)){
            var link=box.DirectoryLink!;
            if(state.SchemaVersion<LayoutVersion||box.SourceDirectory is null||box.SourceShortcut is not null||link.OriginalItems is null||link.OriginalItems.Count>2000)
                throw new InvalidDataException("虚拟大文件夹的目录关联无效。");
            var seen=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach(var item in link.OriginalItems){StateStore.ValidateItem(item);if(item.MonitorLoanToken is not null)throw new InvalidDataException("保留的收纳成员不能持有临时屏幕身份。");if(!seen.Add(item.Target))throw new InvalidDataException("保留的原收纳项目重复。");}
            link.OriginalSort?.Validate();
        }
    }
    internal static void Protect(LayoutState before,LayoutState after,string? changingFolder)
    {
        var old=before.Boards.SelectMany(b=>b.Boxes).ToDictionary(b=>b.Id,StringComparer.Ordinal);
        var next=after.Boards.SelectMany(b=>b.Boxes).ToDictionary(b=>b.Id,StringComparer.Ordinal);
        foreach(var box in old.Values.Where(b=>b.DirectoryLink is not null)){
            if(!next.TryGetValue(box.Id,out var current))throw new LayoutEditException("请先返回桌面收纳再解散，原成员仍完整保留。");
            if(current.DirectoryLink is {} link){
                if(Stamp(link)!=Stamp(box.DirectoryLink)||box.Id!=changingFolder&&!Same(current.SourceDirectory,box.SourceDirectory))
                    throw new LayoutEditException("原收纳成员受保护，请通过指定文件夹地址修改关联。");
            }else if(box.Id!=changingFolder||current.SourceDirectory is not null||current.SourceShortcut is not null||
                Stamp(current.Items)!=Stamp(box.DirectoryLink!.OriginalItems)||Stamp(current.SortSettings)!=Stamp(box.DirectoryLink.OriginalSort))
                throw new LayoutEditException("解除关联必须无损恢复原收纳，不能移走实际目录内容。");
        }
        foreach(var box in next.Values.Where(b=>b.DirectoryLink is not null&&old.GetValueOrDefault(b.Id)?.DirectoryLink is null)){
            if(box.Id!=changingFolder||!old.TryGetValue(box.Id,out var prior)||!Eligible(prior)||
                Stamp(box.DirectoryLink!.OriginalItems)!=Stamp(prior.Items)||Stamp(box.DirectoryLink.OriginalSort)!=Stamp(prior.SortSettings))
                throw new LayoutEditException("目录关联必须保留完整原收纳，不能从普通布局编辑写入。");
        }
    }
}
