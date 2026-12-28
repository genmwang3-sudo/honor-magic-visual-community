using System.IO;
using System.Text.Json;

namespace MagicCommunity;

// A same-volume, no-overwrite operation. The journal is durable before the first
// move. Recovery repairs references from identities; it never repeats file work.
internal static class WindowsFolderDissolve
{
    internal sealed record Entry(string Source,string Destination,bool IsFolder,FileIdentity Identity);
    internal sealed class Plan
    {
        public string Id {get;set;}=Guid.NewGuid().ToString("N");
        public string Board {get;set;}="";
        public string Folder {get;set;}="";
        public string Source {get;set;}="";
        public FileIdentity Identity {get;set;}=new("",0,0);
        public Entry[] Entries {get;set;}=[];
        public string Status {get;set;}="prepared";
    }
    private static bool Exists(string path)=>File.Exists(path)||Directory.Exists(path);
    private static string Journal(string root,Plan plan)=>Path.Combine(root,"data","windows-folder-operations",plan.Id+".json");
    private static void Save(string root,Plan plan)=>StateStore.AtomicWrite(Journal(root,plan),JsonSerializer.Serialize(plan,StateStore.Json),null);
    private static void Ordinary(string path)
    {
        for(string? p=path;p is not null;p=Path.GetDirectoryName(p))if((File.GetAttributes(p)&FileAttributes.ReparsePoint)!=0)throw new LayoutEditException("路径包含链接或云占位目录，请在资源管理器中解散。");
    }
    internal static Plan Prepare(string board,Box box)
    {
        if(box.DirectoryLink is not null)throw new LayoutEditException("请使用返回桌面收纳解除关联；此操作不会移动目录内容。");
        if (box.SourceShortcut is not null)
            throw new LayoutEditException("请使用“恢复为快捷方式”收起此大文件夹。");
        string source=WindowsFolderExpansion.DirectoryPath(box.SourceDirectory??throw new LayoutEditException("不是 Windows 文件夹。"));Ordinary(source);
        var identity=ManagedDesktopFiles.NativeIdentity(source);
        var entries=WindowsFolderExpansion.Read(source,true).Select(item=>{
            Ordinary(item.Target);string destination=Path.Combine(Path.GetDirectoryName(source)!,Path.GetFileName(item.Target));
            if(Exists(destination))throw new LayoutEditException("上级目录已有同名项目“"+item.Name+"”，未移动或覆盖任何文件。");
            return new Entry(item.Target,destination,item.IsFolder,ManagedDesktopFiles.NativeIdentity(item.Target));
        }).ToArray();
        if(entries.Any(entry=>entry.Identity.Volume!=identity.Volume))throw new LayoutEditException("只支持同一磁盘的普通目录，未移动文件。");
        return new(){Board=board,Folder=box.Id,Source=source,Identity=identity,Entries=entries};
    }
    internal static string Confirmation(Plan plan)=>"该文件夹属于 Windows 文件夹。\n\n解散会把其中 "+plan.Entries.Length+" 个直接项目移到上一级目录，并影响内部文件的实际地址；子文件夹中的文件地址也会随之改变。引用这些地址的快捷方式或应用可能需要重新定位。\n\n原文件夹："+plan.Source+"\n移至："+Path.GetDirectoryName(plan.Source)+"\n\n完成后仅将原来的空文件夹移入 Windows 回收站。是否继续解散？";
    private static void Validate(Plan plan)
    {
        string source=WindowsFolderExpansion.DirectoryPath(plan.Source);
        if(source!=plan.Source||!Guid.TryParseExact(plan.Id,"N",out _)||string.IsNullOrWhiteSpace(plan.Board)||string.IsNullOrWhiteSpace(plan.Folder)||plan.Entries is null||plan.Entries.Length>WindowsFolderExpansion.Limit||plan.Identity is null||string.IsNullOrWhiteSpace(plan.Identity.Volume)||plan.Status is not ("prepared" or "committed" or "rolled_back" or "recovered" or "needs_review"))throw new InvalidDataException("Windows 文件夹操作记录无效。");
        var seen=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach(var entry in plan.Entries)if(entry is null||!WindowsFolderExpansion.Direct(source,entry.Source)||!seen.Add(entry.Source)||entry.Destination!=Path.Combine(Path.GetDirectoryName(source)!,Path.GetFileName(entry.Source))||entry.Identity is null||entry.Identity.Volume!=plan.Identity.Volume)throw new InvalidDataException("Windows 文件夹移动范围无效。");
    }
    private static void Root(Plan plan)
    {
        Ordinary(plan.Source);
        if(ManagedDesktopFiles.NativeIdentity(plan.Source)!=plan.Identity)throw new LayoutEditException("原文件夹身份已变化，未继续移动。");
    }
    private static void Move(Entry entry,bool reverse=false)
    {
        string source=reverse?entry.Destination:entry.Source,destination=reverse?entry.Source:entry.Destination;Ordinary(source);Ordinary(Path.GetDirectoryName(destination)!);
        if(Exists(destination)||ManagedDesktopFiles.NativeIdentity(source)!=entry.Identity)throw new LayoutEditException("文件或目标在确认后发生变化，已停止，未覆盖同名项目。");
        if(entry.IsFolder)Directory.Move(source,destination);else File.Move(source,destination,false);
        ShellChangeNotifications.Moved(source,destination,entry.IsFolder);
    }
    internal static void Execute(string root,Plan plan,Action commit,Action<string>? notice=null,Action<int>? checkpoint=null)
    {
        Validate(plan);Root(plan);
        var current=WindowsFolderExpansion.Read(plan.Source,true);
        if(current.Length!=plan.Entries.Length||current.Any(item=>!plan.Entries.Any(entry=>WindowsFolderExpansion.Same(item.Target,entry.Source))))throw new LayoutEditException("确认期间文件夹内容发生变化，请重新确认，未移动文件。");
        foreach(var entry in plan.Entries)if(Exists(entry.Destination)||ManagedDesktopFiles.NativeIdentity(entry.Source)!=entry.Identity)throw new LayoutEditException("确认期间文件或同名目标发生变化，未移动文件。");
        Save(root,plan);var moved=new List<Entry>();
        try
        {
            foreach(var entry in plan.Entries){Root(plan);Move(entry);moved.Add(entry);checkpoint?.Invoke(moved.Count);}
            Root(plan);if(Directory.EnumerateFileSystemEntries(plan.Source).Any())throw new LayoutEditException("原文件夹出现新项目，已停止解散。");
            if(plan.Entries.Any(entry=>Exists(entry.Source)||!Exists(entry.Destination)||ManagedDesktopFiles.NativeIdentity(entry.Destination)!=entry.Identity))throw new LayoutEditException("文件在移动期间再次变化，已停止解散并尝试还原。");
            commit();
        }
        catch
        {
            bool restored=true;
            foreach(var entry in moved.AsEnumerable().Reverse())try{Root(plan);Move(entry,true);}catch{restored=false;}
            plan.Status=restored?"rolled_back":"needs_review";try{Save(root,plan);}catch{notice?.Invoke("文件移动记录仍待恢复，请保留数据目录。");}
            if(!restored)throw new LayoutEditException("部分文件无法退回原处，已保留实际文件及移动记录；请核对原目录与上一级目录。");
            throw;
        }
        // The saved layout is the commit point. A later journal/recycle failure
        // must never roll back committed files or erase a nonempty directory.
        plan.Status="committed";try{Save(root,plan);}catch{notice?.Invoke("解散已保存，操作记录稍后核对。");}
    }
    internal static bool CanRecycle(Plan plan)=>Directory.Exists(plan.Source)&&ManagedDesktopFiles.NativeIdentity(plan.Source)==plan.Identity&&!Directory.EnumerateFileSystemEntries(plan.Source).Any();
    internal static void Apply(LayoutState state,Plan plan,bool completed)
    {
        foreach(var entry in plan.Entries)
        {
            if(!Exists(entry.Destination)||ManagedDesktopFiles.NativeIdentity(entry.Destination)!=entry.Identity||Exists(entry.Source))continue;
            string Rebase(string path)=>WindowsFolderExpansion.Same(path,entry.Source)?entry.Destination:path.StartsWith(entry.Source+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)?entry.Destination+path[entry.Source.Length..]:path;
            foreach(var board in state.Boards)
            {
                foreach(var item in board.RootItems.Concat(board.Boxes.SelectMany(box=>box.Items)))item.Target=Rebase(item.Target);
                foreach(var box in board.Boxes.Where(box=>box.SourceDirectory is not null))
                {
                    box.SourceDirectory=Rebase(box.SourceDirectory!);
                    if (box.SourceShortcut is { } shortcut) shortcut.Target = Rebase(shortcut.Target);
                }
                var moved=board.Boxes.SingleOrDefault(box=>box.Id==plan.Folder);
                moved?.Items.RemoveAll(item=>WindowsFolderExpansion.Same(item.Target,entry.Destination));
            }
            var target=state.Boards.Single(board=>board.Id==plan.Board);
            if(!state.Boards.SelectMany(board=>board.Boxes).SelectMany(box=>box.Items).Any(item=>WindowsFolderExpansion.Same(item.Target,entry.Destination))&&!state.Boards.SelectMany(board=>board.RootItems).Any(item=>WindowsFolderExpansion.Same(item.Target,entry.Destination)))
                target.RootItems.Add(new(){Name=Path.GetFileName(entry.Destination),Target=entry.Destination,IsFolder=entry.IsFolder});
        }
        var desktopRoots=ManagedDesktopFiles.DesktopRoots().Where(path=>!string.IsNullOrWhiteSpace(path)).ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach(var item in state.Boards.SelectMany(board=>board.RootItems).Where(item=>plan.Entries.Any(entry=>WindowsFolderExpansion.Same(entry.Destination,item.Target))))item.FromDesktop=desktopRoots.Contains(Path.GetDirectoryName(item.Target)??"");
        if(completed){var board=state.Boards.Single(board=>board.Id==plan.Board);board.Boxes.RemoveAll(box=>box.Id==plan.Folder);DesktopPages.Forget(board,"folder:"+plan.Folder);}
        if(!completed)WindowsFolderExpansion.Refresh(state);
        // Rebase also changes item keys. Drop only invalid old keys; reconcile
        // preserves all other valid anchors and puts moved files in free slots.
        foreach(var board in state.Boards)DesktopGridActions.ReconcileBoard(board);
    }
    internal static bool HasLayoutSensitiveChanges(string root)
    {
        string directory=Path.Combine(root,"data","windows-folder-operations");if(!Directory.Exists(directory))return false;
        foreach(var file in Directory.EnumerateFiles(directory,"*.json"))
        {
            if((File.GetAttributes(file)&FileAttributes.ReparsePoint)!=0||new FileInfo(file).Length>2*1024*1024)return true;
            var plan=JsonSerializer.Deserialize<Plan>(File.ReadAllBytes(file),StateStore.Json);if(plan is null)return true;Validate(plan);
            if(plan.Status!="rolled_back")return true;
        }
        return false;
    }
    internal static LayoutState? RecoverCopy(string root,LayoutState original,Action<string> notice)
    {
        string directory=Path.Combine(root,"data","windows-folder-operations");if(!Directory.Exists(directory))return null;
        LayoutState? state=null;
        foreach(var file in Directory.EnumerateFiles(directory,"*.json").Take(1001))
        {
            if((File.GetAttributes(file)&FileAttributes.ReparsePoint)!=0||new FileInfo(file).Length>2*1024*1024)throw new InvalidDataException("Windows 文件夹操作记录超限。");
            var plan=JsonSerializer.Deserialize<Plan>(File.ReadAllBytes(file),StateStore.Json)??throw new InvalidDataException();Validate(plan);
            if(Path.GetFileNameWithoutExtension(file)!=plan.Id)throw new InvalidDataException("Windows 文件夹操作记录标识无效。");
            if(plan.Status is "prepared" or "needs_review")
            {
                // Validate every journal as before. Only pending work needs an isolated layout.
                state??=StateStore.Copy(original);
                // Do not infer a successful dissolve from an absent source box:
                // an interrupted move can still have a partially saved layout.
                Apply(state,plan,!state.Boards.SelectMany(board=>board.Boxes).Any(box=>box.Id==plan.Folder));
                notice("已按文件实际位置恢复 Windows 文件夹引用；未自动移动或删除任何文件。");
            }
        }
        return state;
    }
}
