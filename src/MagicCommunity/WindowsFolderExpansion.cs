using System.IO;
using System.Runtime.InteropServices;

namespace MagicCommunity;

// A Windows directory is projected directly. Conversion changes only layout;
// it does not turn its children into independent virtual collection entries.
internal static class WindowsFolderExpansion
{
    internal const int Limit=2000;
    internal const int ShortcutLayoutVersion = 11;
    internal sealed record Contents(string? Directory, DesktopItem[] Items);

    // A linked directory is projected at the .lnk's position. Keep the
    // real directory's icon, if present, independent of that shortcut.
    internal static string? Origin(Box box) => box.DirectoryLink is not null ? null : box.SourceShortcut?.Target ?? box.SourceDirectory;
    internal static bool Same(string? a,string? b)=>StringComparer.OrdinalIgnoreCase.Equals(a,b);
    internal static bool Direct(string parent,string child)=>Same(Path.GetDirectoryName(child),parent);
    internal static string DirectoryPath(string value)
    {
        if(!Path.IsPathFullyQualified(value)||value.Length>32768)throw new LayoutEditException("需要 Windows 文件夹的完整路径。");
        string path=Path.TrimEndingDirectorySeparator(Path.GetFullPath(value));
        if(Path.GetDirectoryName(path) is null)throw new LayoutEditException("磁盘根目录不能展开为大文件夹。");
        return path;
    }
    internal static string RequireOrdinaryDirectory(string directory)
    {
        directory=DirectoryPath(directory);
        if((File.GetAttributes(directory)&(FileAttributes.Directory|FileAttributes.ReparsePoint))!=FileAttributes.Directory)
            throw new LayoutEditException("仅支持普通 Windows 文件夹；链接目录请在资源管理器中操作。");
        return directory;
    }
    internal static DesktopItem[] Read(string directory,bool hidden=false)
    {
        directory=RequireOrdinaryDirectory(directory);
        var entries=Directory.EnumerateFileSystemEntries(directory).Take(Limit+1).ToArray();
        if(entries.Length>Limit)throw new LayoutEditException("该文件夹超过 2000 个直接项目，请在资源管理器中整理后重试。");
        return entries.Select(path=>(Path:path,Attributes:File.GetAttributes(path)))
            .Where(row=>hidden||(row.Attributes&(FileAttributes.Hidden|FileAttributes.System))==0)
            .Select(row=>new DesktopItem{Name=Path.GetFileName(row.Path),Target=row.Path,IsFolder=(row.Attributes&FileAttributes.Directory)!=0})
            .OrderBy(item=>item.Name,StringComparer.CurrentCultureIgnoreCase).ToArray();
    }
    internal static Contents ReadShortcut(DesktopItem item)
    {
        if (!DesktopShortcutPolicy.Eligible(item))
            throw new LayoutEditException("请选择桌面上的 Windows 快捷方式。");
        try
        {
            if (new FileInfo(item.Target).Length > 1048576)
                throw new LayoutEditException("无法读取此快捷方式。");
            string target = Environment.ExpandEnvironmentVariables(ApplicationIconIdentity.ReadShortcut(item.Target).Path);
            if (!DesktopShortcutPolicy.LocalReady(target))
                throw new LayoutEditException("该快捷方式没有可展开的本地文件或文件夹。");
            target = Path.TrimEndingDirectorySeparator(Path.GetFullPath(target));
            if ((File.GetAttributes(target) & FileAttributes.Directory) == 0)
            {
                // Launch the original shortcut, including its arguments and
                // working directory. Present the linked file's name inside.
                return new(null, [new DesktopItem
                {
                    Name = Path.GetFileName(target), Target = item.Target, FromDesktop = item.FromDesktop
                }]);
            }
            if (ManagedDesktopFiles.DesktopRoots().Any(path => Same(path, target)))
                throw new LayoutEditException("快捷方式指向桌面本身，无法展开。");
            return new(DirectoryPath(target), Read(target));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or COMException or ArgumentException)
        {
            throw new LayoutEditException("无法读取该快捷方式指向的文件或文件夹，请检查目标后重试。");
        }
    }

    internal static void Validate(LayoutState state)
    {
        if(state.Boards.Any(board=>board is null||board.Boxes is null||board.Boxes.Any(box=>box is null)))throw new InvalidDataException("屏幕或收纳盒结构无效。");
        if(state.Boards.SelectMany(board=>board.Boxes).Count(box=>box.SourceDirectory is not null)>64)throw new InvalidDataException("Windows 大文件夹最多 64 个。");
        var directories = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var shortcuts = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var box in state.Boards.SelectMany(board => board.Boxes))
        {
            if (box.SourceShortcut is { } shortcut &&
                (state.SchemaVersion < ShortcutLayoutVersion || box.SourceDirectory is null ||
                 string.IsNullOrWhiteSpace(shortcut.Target) || shortcut.Target.Length > 32768 ||
                 string.IsNullOrWhiteSpace(shortcut.Name) || shortcut.Name.Length > 512 ||
                 !DesktopShortcutPolicy.Eligible(shortcut) || !shortcuts.Add(shortcut.Target)))
                throw new InvalidDataException("大文件夹的快捷方式关联无效。");
            if (box.SourceDirectory is null) continue;
            string path = DirectoryPath(box.SourceDirectory);
            if (state.SchemaVersion < 10 || !Same(path, box.SourceDirectory) || !directories.Add(path) ||
                box.Items is null || box.Items.Any(item => item is null || item.IsVirtual || !Direct(path, item.Target)))
                throw new InvalidDataException("Windows 大文件夹的目录关联无效。");
        }
    }
    internal static void Refresh(LayoutState state,Action<string>? deferred=null)
    {
        var expanded=state.Boards.SelectMany(board=>board.Boxes).Select(Origin).OfType<string>().ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach(var box in state.Boards.SelectMany(board=>board.Boxes).Where(box=>box.SourceDirectory is not null))
        {
            try
            {
                var live=Read(box.SourceDirectory!).Where(item=>!expanded.Contains(item.Target)).ToDictionary(item=>item.Target,StringComparer.OrdinalIgnoreCase);
                var ordered=box.Items.Where(item=>live.ContainsKey(item.Target)).Select(item=>live[item.Target]).ToList();
                var prior=ordered.Select(item=>item.Target).ToHashSet(StringComparer.OrdinalIgnoreCase);
                ordered.AddRange(live.Values.Where(item=>!prior.Contains(item.Target)));box.Items=ordered;
            }
            catch(Exception error)when(error is IOException or UnauthorizedAccessException or LayoutEditException){deferred?.Invoke(error.Message);}
        }
    }
    internal static void Expand(LayoutState state,Board board,DesktopItem item,string? sourceFolder,Contents contents)
    {
        bool shortcut = sourceFolder is null && DesktopShortcutPolicy.Eligible(item);
        if (item.IsVirtual || (!item.IsFolder && !shortcut))
            throw new LayoutEditException("请选择一个普通 Windows 文件夹或桌面快捷方式。");
        string? directory = contents.Directory;
        var existingBoxes = state.Boards.SelectMany(b => b.Boxes).ToArray();
        if (directory is not null)
        {
            if (existingBoxes.Count(box => box.SourceDirectory is not null) >= 64)
                throw new LayoutEditException("Windows 大文件夹已达 64 个，请先整理现有项目。");
            if (existingBoxes.Any(box => Same(box.SourceDirectory, directory)))
                throw new LayoutEditException("目标文件夹已经展开，可以使用已有的大文件夹。");
        }
        string key = DesktopGridActions.ItemKey(item);
        var source = sourceFolder is null ? board.RootItems : board.Boxes.Single(box => box.Id == sourceFolder).Items;
        if (!source.Any(row => Same(row.Target, item.Target)))
            throw new LayoutEditException("来源项目已变化，请重试。");
        var grids=DesktopPages.Grids(board).ToArray();var current=board.Grid??throw new LayoutEditException("桌面网格尚未就绪。");
        string anchor=sourceFolder is null?key:"folder:"+sourceFolder;
        var origin=current.Placements.GetValueOrDefault(anchor)??throw new LayoutEditException("来源项目不在当前页面。");
        // Treat the original root icon's one cell as free; never move neighbours.
        GridRect? slot=null;DesktopGrid? target=null;
        foreach(var grid in new[]{current}.Concat(grids).Distinct())
        {
            var free=DesktopGridSearch.Nearest(grid,2,1,origin.X,origin.Y,sourceFolder is null?key:null);
            if(free is not null){slot=free;target=grid;break;}
        }
        if(slot is null||target is null)throw new LayoutEditException("当前屏幕的已有页面没有 1 行 × 2 列空位，原图标及位置已保留。");
        var expanded = existingBoxes.Select(Origin).OfType<string>().ToHashSet(StringComparer.OrdinalIgnoreCase);
        if (directory is not null) expanded.Add(item.Target);
        var box = new Box
        {
            Name = item.Name.Length <= 80 ? item.Name : item.Name[..80],
            SourceDirectory = directory,
            SourceShortcut = shortcut && directory is not null ? item : null,
            Items = contents.Items.Where(child => !expanded.Contains(child.Target)).ToList(),
            Columns = 2, Rows = 1, CoverLayout = "row-3"
        };
        source.RemoveAll(row=>Same(row.Target,item.Target));DesktopPages.Forget(board,key);board.Boxes.Add(box);
        target.Placements[DesktopGridActions.FolderKey(box)]=slot;
        if(board.Pages is not null)board.ActivePageId=board.Pages.Single(page=>ReferenceEquals(page.Grid,target)).Id;
        if (directory is not null)
            state.SchemaVersion = Math.Max(shortcut ? ShortcutLayoutVersion : 10, state.SchemaVersion);
        DesktopSort.Manual(board);DesktopGridActions.ReconcileBoard(board);
    }
    internal static void RestoreSmall(LayoutState state,Board board,string folderId,IReadOnlyList<DesktopItem> desktop)
    {
        var folder=board.Boxes.SingleOrDefault(box=>box.Id==folderId)
            ??throw new LayoutEditException("大文件夹已变化，请重新打开菜单。");
        if(folder.DirectoryLink is not null)throw new LayoutEditException("请使用返回桌面收纳解除目录关联，不会生成快捷方式或移动文件。");
        string directory=folder.SourceDirectory??throw new LayoutEditException("仅 Windows 大文件夹可恢复为普通文件夹。");
        string key=DesktopGridActions.FolderKey(folder);
        var grid=board.Grid;
        var old=grid?.Placements.GetValueOrDefault(key)
            ??throw new LayoutEditException("大文件夹已离开当前页面，请重新打开菜单。");

        // A physical nested folder returns to its displayed parent. A
        // shortcut replaces the expanded view in its current grid cell.
        var boxes = state.Boards.SelectMany(b => b.Boxes).ToArray();
        var parent = folder.SourceShortcut is not null ? null
            : boxes.FirstOrDefault(box => Same(box.SourceDirectory, Path.GetDirectoryName(directory)))
            ?? boxes.FirstOrDefault(box => box.Items.Any(item => Same(item.Target, directory)));
        if (parent is null && grid!.FoldersOnly)
            throw new LayoutEditException("当前页面不支持普通图标。");
        string origin = Origin(folder)!;
        var original = desktop.FirstOrDefault(item => !item.IsVirtual &&
            item.IsFolder == (folder.SourceShortcut is null) && Same(item.Target, origin)) ?? folder.SourceShortcut;
        var small = new DesktopItem
        {
            Name = original?.Name ?? Path.GetFileName(directory), Target = origin,
            IsFolder = folder.SourceShortcut is null, FromDesktop = original?.FromDesktop ?? false
        };
        board.Boxes.Remove(folder);
        DesktopPages.Forget(board,key);
        if(parent is not null)
        {
            if(!parent.Items.Any(item=>Same(item.Target,origin)))parent.Items.Add(small);
        }
        else
        {
            if (!board.RootItems.Any(item => Same(item.Target, origin))) board.RootItems.Add(small);
            grid!.Placements[DesktopGridActions.ItemKey(small)]=new(old.X,old.Y,1,1);
        }
        DesktopSort.Manual(board);
        DesktopGridActions.ReconcileBoard(board);
    }

    internal static void ProtectMembership(LayoutState before,LayoutState after,string? restoredFolderId)
        =>ProtectMembershipChange(before,after,restoredFolderId,null);
    internal static void ProtectMembershipChange(LayoutState before,LayoutState after,string? restoredFolderId,string? directoryBindingFolder)
    {
        var oldFolders=before.Boards.SelectMany(b=>b.Boxes).Where(box=>box.SourceDirectory is not null).ToArray();
        if(oldFolders.Length==0)return;
        var newBoxes=after.Boards.SelectMany(b=>b.Boxes).ToDictionary(box=>box.Id,StringComparer.Ordinal);
        var expanded=newBoxes.Values.Select(Origin).OfType<string>().ToHashSet(StringComparer.OrdinalIgnoreCase);
        var restoredBox = oldFolders.SingleOrDefault(box => box.Id == restoredFolderId);
        string? restored = restoredBox is null ? null : Origin(restoredBox);
        bool IsRestored(DesktopItem item) => restored is not null && !item.IsVirtual &&
            item.IsFolder == (restoredBox!.SourceShortcut is null) && Same(item.Target, restored);
        bool restoredAsSmall=restored is not null&&!expanded.Contains(restored)&&
            after.Boards.Any(b=>b.RootItems.Any(IsRestored)||b.Boxes.Any(box=>box.Items.Any(IsRestored)));
        foreach(var old in oldFolders)
        {
            // The controller has already verified the reversible A-class transition.
            if(old.DirectoryLink is not null&&old.Id==directoryBindingFolder)continue;
            var next=newBoxes.GetValueOrDefault(old.Id);
            if(next is null&&old.Id==restoredFolderId&&restoredAsSmall)continue;
            if(next is null||!Same(old.SourceDirectory,next.SourceDirectory)||!Same(Origin(old),Origin(next))||
                next.Items.Any(item=>!old.Items.Any(previous=>Same(previous.Target,item.Target))&&
                    !(restoredAsSmall&&IsRestored(item)&&Direct(old.SourceDirectory!,item.Target)))||
                old.Items.Any(item=>!next.Items.Any(current=>Same(current.Target,item.Target))&&!expanded.Contains(item.Target)))
                throw new LayoutEditException("这是 Windows 文件夹。请通过文件的 Windows 菜单移动实际文件；解散需要另行确认。");
        }
    }
}
