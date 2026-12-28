using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

// Only IDs from the authenticated layout select a background. Client-supplied
// paths never determine a Shell destination. One operation retains its original
// target even if the user opens another menu while a Shell dialog is completing.
internal static class DesktopFolderContext
{
    internal static object Forward(object body,JsonElement request,bool background=true)
    {
        if(!background||!request.TryGetProperty("folder",out var folder)||folder.ValueKind==JsonValueKind.Null)return body;
        if(folder.ValueKind!=JsonValueKind.String||string.IsNullOrWhiteSpace(folder.GetString())||
            !request.TryGetProperty("menuRevision",out var revision)||!revision.TryGetInt64(out long version)||version<0)
            throw new InvalidDataException("文件夹菜单来源无效，请重新打开菜单。");
        var fields=JsonSerializer.SerializeToElement(body).EnumerateObject().ToDictionary(p=>p.Name,p=>(object)p.Value.Clone());
        fields["folder"]=folder.GetString()!;fields["menuRevision"]=version;
        if(request.TryGetProperty("requestId",out var id))fields["requestId"]=id.Clone();
        return fields;
    }
    internal sealed record Snapshot(string Board,string Folder,long Revision,Box Original);
    internal sealed record Target(Snapshot Scope,string Directory,FileIdentity Identity,FileIdentity? ShortcutIdentity)
    {
        internal bool Virtual=>Scope.Original.SourceDirectory is null;
        internal IDisposable Hold()
        {
            var pins=new Pins();
            try{
                pins.Add(Directory,3);
                if(Scope.Original.SourceShortcut is {} shortcut)pins.Add(shortcut.Target,1);
                ValidateIo(this);return pins;
            }catch{pins.Dispose();throw;}
        }
    }
    internal static Snapshot Capture(LayoutState state,string board,string folder,long revision)
    {
        if(string.IsNullOrWhiteSpace(board)||string.IsNullOrWhiteSpace(folder)||folder.Length>128||revision!=state.Revision)
            throw new LayoutEditException("文件夹或布局已变化，请重新打开菜单。");
        var box=state.Boards.SingleOrDefault(b=>b.Id==board)?.Boxes.SingleOrDefault(b=>b.Id==folder)
            ??throw new LayoutEditException("当前大文件夹已不存在，请重新打开菜单。");
        return new(board,folder,revision,FolderSort.Copy(box));
    }
    internal static Box ValidateState(LayoutState state,Snapshot scope,bool writing,bool readOnly,bool filesBusy)
    {
        var box=Capture(state,scope.Board,scope.Folder,scope.Revision).Original;
        if(FolderSort.Stamp(box)!=FolderSort.Stamp(scope.Original))throw new LayoutEditException("菜单对应的文件夹已变化，请重新打开菜单。");
        if(writing&&(readOnly||filesBusy))throw new LayoutEditException("布局只读或文件操作尚未完成，未新建文件。");
        if(writing&&box.Items.Count>=2000)throw new LayoutEditException("该大文件夹已有 2000 个项目，请先整理内容。");
        return box;
    }
    internal static Target Resolve(Snapshot scope,string desktopDirectory)
    {
        string directory=scope.Original.SourceDirectory is {} source
            ?WindowsFolderExpansion.RequireOrdinaryDirectory(source)
            :Path.TrimEndingDirectorySeparator(Path.GetFullPath(desktopDirectory));
        if(!System.IO.Directory.Exists(directory))throw new LayoutEditException("新建目标目录已不存在。");
        FileIdentity? shortcutId=null;
        if(scope.Original.SourceShortcut is {} shortcut){
            VerifyShortcut(shortcut,directory);shortcutId=ManagedDesktopFiles.NativeIdentity(shortcut.Target);
        }
        return new(scope,directory,ManagedDesktopFiles.NativeIdentity(directory),shortcutId);
    }
    private static void VerifyShortcut(DesktopItem shortcut,string directory)
    {
        if(!DesktopShortcutPolicy.Eligible(shortcut)||!File.Exists(shortcut.Target)||(File.GetAttributes(shortcut.Target)&FileAttributes.ReparsePoint)!=0)
            throw new LayoutEditException("关联快捷方式已不存在或已变化。");
        string resolved=Environment.ExpandEnvironmentVariables(ApplicationIconIdentity.ReadShortcut(shortcut.Target).Path);
        if(!DesktopShortcutPolicy.LocalReady(resolved)||!WindowsFolderExpansion.Same(WindowsFolderExpansion.DirectoryPath(resolved),directory))
            throw new LayoutEditException("快捷方式目标已变化，请重新展开后操作。");
    }
    internal static void ValidateIo(Target target)
    {
        if(!target.Virtual)WindowsFolderExpansion.RequireOrdinaryDirectory(target.Directory);
        if(!System.IO.Directory.Exists(target.Directory)||ManagedDesktopFiles.NativeIdentity(target.Directory)!=target.Identity)
            throw new LayoutEditException("目标文件夹的路径或磁盘身份已变化，未继续操作。");
        if(target.Scope.Original.SourceShortcut is {} shortcut){
            VerifyShortcut(shortcut,target.Directory);
            if(ManagedDesktopFiles.NativeIdentity(shortcut.Target)!=target.ShortcutIdentity)
                throw new LayoutEditException("关联快捷方式身份已变化，未继续操作。");
        }
    }
    internal static HashSet<string> Existing(Target target)
    {
        ValidateIo(target);
        var paths=System.IO.Directory.EnumerateFileSystemEntries(target.Directory).Take(10001).Select(Path.GetFullPath).ToArray();
        if(paths.Length>10000)throw new LayoutEditException("该目录项目较多，请在资源管理器中操作。");
        return paths.ToHashSet(StringComparer.OrdinalIgnoreCase);
    }
    internal static Box CompletionBox(LayoutState state,Target target)
    {
        var scope=target.Scope;
        // Completion may race the existing directory watcher. Preserve later
        // order/name changes, but never retarget to a deleted/replaced Box.
        var board=state.Boards.SingleOrDefault(b=>b.Id==scope.Board);
        var box=board?.Boxes.SingleOrDefault(b=>b.Id==scope.Folder);
        if(box is null||!WindowsFolderExpansion.Same(box.SourceDirectory,scope.Original.SourceDirectory)||
            !WindowsFolderExpansion.Same(box.SourceShortcut?.Target,scope.Original.SourceShortcut?.Target))
            throw new LayoutEditException("文件已经创建，但原大文件夹已变化；已保留文件，未转移到其它集合。");
        return box;
    }
    internal static DesktopItem[] Results(Target target,IEnumerable<string> created,IReadOnlySet<string> before,bool paste=false,IReadOnlyList<ShellNewItemSite.CreatedItem>? receipts=null)
    {
        ValidateIo(target);
        var paths=created.Select(Path.GetFullPath).Distinct(StringComparer.OrdinalIgnoreCase).Take(101).ToArray();
        if(paths.Length>100)throw new LayoutEditException("新建结果超出本次范围，已保留文件。");
        Dictionary<string,FileIdentity>? identities=null;
        if(receipts is not null){
            if(receipts.Count>100)throw new LayoutEditException("新建回执超出本次范围。");
            identities=new(StringComparer.OrdinalIgnoreCase);
            foreach(var receipt in receipts)
                if(receipt.Identity is null||!identities.TryAdd(Path.GetFullPath(receipt.Path),receipt.Identity))throw new LayoutEditException("新建回执重复或无效。");
            if(!paths.ToHashSet(StringComparer.OrdinalIgnoreCase).SetEquals(identities.Keys))throw new LayoutEditException("新建路径与回执不一致。");
        }
        var items=new List<DesktopItem>();
        foreach(string path in paths){
            if(!WindowsFolderExpansion.Direct(target.Directory,path)||(!paste&&before.Contains(path))||(!File.Exists(path)&&!System.IO.Directory.Exists(path))||
                (File.GetAttributes(path)&FileAttributes.ReparsePoint)!=0)
                throw new LayoutEditException("无法确认新建结果属于当前文件夹，未修改集合归属。");
            if(identities is not null&&ManagedDesktopFiles.NativeIdentity(path)!=identities[path])
                throw new LayoutEditException("新建项目身份已变化，未改变集合归属。");
            items.Add(new(){Target=path,Name=Path.GetFileName(path),IsFolder=System.IO.Directory.Exists(path),FromDesktop=target.Virtual});
        }
        return items.ToArray();
    }
    internal static string[] AttachCreated(LayoutState state,Target target,IEnumerable<string> created,IReadOnlySet<string> before,bool paste=false,IReadOnlyList<ShellNewItemSite.CreatedItem>? receipts=null)
    {
        var box=CompletionBox(state,target);
        var items=Results(target,created,before,paste,receipts);
        if(box.Items.Count+items.Count(item=>!box.Items.Any(old=>WindowsFolderExpansion.Same(old.Target,item.Target)))>2000)
            throw new LayoutEditException("结果超出大文件夹容量，已保留文件，未更改归属。");
        foreach(var item in items){
            if(state.Boards.SelectMany(b=>b.Boxes).Any(other=>other.Id!=box.Id&&other.Items.Any(old=>WindowsFolderExpansion.Same(old.Target,item.Target))))
                throw new LayoutEditException("新建结果已由其它集合接管，未改变其归属。");
        }
        foreach(var item in items){
            foreach(var root in state.Boards){root.RootItems.RemoveAll(old=>WindowsFolderExpansion.Same(old.Target,item.Target));DesktopPages.Forget(root,DesktopGridActions.ItemKey(item));}
            if(!box.Items.Any(old=>WindowsFolderExpansion.Same(old.Target,item.Target)))box.Items.Add(item);
        }
        return items.Select(DesktopGridActions.ItemKey).ToArray();
    }
    private sealed class Pins:IDisposable
    {
        private readonly List<SafeFileHandle> handles=[];
        // READ_ATTRIBUTES alone does not participate in the delete-sharing
        // check on this filesystem. LIST_DIRECTORY / READ_DATA also pins the
        // pathname while Shell resolves it in the separate command worker.
        internal void Add(string path,uint share){var handle=CreateFile(path,0x81,share,IntPtr.Zero,3,0x02000000|0x00200000,IntPtr.Zero);if(handle.IsInvalid){handle.Dispose();throw new Win32Exception(Marshal.GetLastWin32Error());}handles.Add(handle);}
        public void Dispose(){foreach(var handle in handles)handle.Dispose();handles.Clear();}
    }
    [DllImport("kernel32.dll",EntryPoint="CreateFileW",CharSet=CharSet.Unicode,SetLastError=true)]private static extern SafeFileHandle CreateFile(string name,uint access,uint share,IntPtr security,uint creation,uint flags,IntPtr template);
}
