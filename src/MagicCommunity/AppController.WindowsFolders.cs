using System.Text.Json;

namespace MagicCommunity;

public sealed partial class AppController
{
    private bool windowsFolderBusy,windowsFolderRefreshing,windowsFolderRefreshRequested;
    internal bool FilesBusy=>Collections.IsBusy||windowsFolderBusy;
    internal async void RequestWindowsFolderRefresh()
    {
        windowsFolderRefreshRequested=true;if(windowsFolderRefreshing||FilesBusy||Store.ReadOnly)return;
        windowsFolderRefreshing=true;
        try
        {
            while(windowsFolderRefreshRequested&&!FilesBusy&&!Store.ReadOnly)
            {
                windowsFolderRefreshRequested=false;
                // No await between this test and copying the UI-owned layout.
                if(!State.Boards.Any(board=>board.Boxes.Any(box=>box.SourceDirectory is not null)))break;
                var snapshot=StateStore.Copy(State);
                var sortSources=snapshot.Boards.SelectMany(b=>b.Boxes).Where(box=>box.SourceDirectory is not null).ToDictionary(box=>box.Id,FolderSort.Stamp,StringComparer.Ordinal);
                var sortedFolders=new HashSet<string>(StringComparer.Ordinal);
                await Task.Run(async()=>{
                    WindowsFolderExpansion.Refresh(snapshot,reason=>Log("windows_folder_refresh_deferred",new{reason}));
                    foreach(var board in snapshot.Boards)for(int at=0;at<board.Boxes.Count;++at){var box=board.Boxes[at];if(box.SourceDirectory is null||box.SortSettings is not {} sort||sort.Mode=="custom"&&sort.GroupBy=="none")continue;
                        try{var metadata=await FolderSort.Metadata(Root,box,sort.Mode,sort.GroupBy,CancellationToken.None);board.Boxes[at]=FolderSort.Arrange(box,sort.Mode,sort.Descending,sort.GroupBy,metadata);sortedFolders.Add(box.Id);}
                        catch(Exception error)when(error is not OutOfMemoryException){Log("windows_folder_sort_deferred",new{folder=box.Id,type=error.GetType().Name});}
                    }
                });
                if(FilesBusy){windowsFolderRefreshRequested=true;break;}
                using var originalLayout=StateStore.Capture(State,out var next);var expanded=next.Boards.SelectMany(b=>b.Boxes).Select(WindowsFolderExpansion.Origin).OfType<string>().ToHashSet(StringComparer.OrdinalIgnoreCase);
                foreach(var box in next.Boards.SelectMany(b=>b.Boxes).Where(box=>box.SourceDirectory is not null))
                {
                    var fresh=snapshot.Boards.SelectMany(b=>b.Boxes).FirstOrDefault(prior=>prior.Id==box.Id&&WindowsFolderExpansion.Same(prior.SourceDirectory,box.SourceDirectory));if(fresh is null){windowsFolderRefreshRequested=true;continue;}
                    // A drag, rename or settings change during Shell metadata work
                    // wins over that older result. Only unchanged folders adopt it.
                    // Do not merge stale membership either: an explicit take-out
                    // or deletion could otherwise be reintroduced by that scan.
                    if(sortSources.GetValueOrDefault(box.Id)!=FolderSort.Stamp(box)){windowsFolderRefreshRequested=true;continue;}
                    if(sortedFolders.Contains(box.Id)){
                        box.Items=fresh.Items.Where(item=>!expanded.Contains(item.Target)).ToList();box.SortSettings=fresh.SortSettings;continue;
                    }
                    var live=fresh.Items.Where(item=>!expanded.Contains(item.Target)).ToDictionary(item=>item.Target,StringComparer.OrdinalIgnoreCase);
                    var ordered=box.Items.Where(item=>live.ContainsKey(item.Target)).Select(item=>live[item.Target]).ToList();var prior=ordered.Select(item=>item.Target).ToHashSet(StringComparer.OrdinalIgnoreCase);ordered.AddRange(live.Values.Where(item=>!prior.Contains(item.Target)));box.Items=ordered;
                }
                if(originalLayout.Changed(next)){next.Revision=State.Revision+1;Store.Save(next);State=next;SetStatus("Windows 大文件夹内容已更新。");}
            }
        }
        catch(Exception error)when(error is not OutOfMemoryException){Log("windows_folder_refresh_deferred",new{error=error.Message});}
        finally{windowsFolderRefreshing=false;}
    }
    private void RecoverWindowsFolderChanges()
    {
        try
        {
            var next=WindowsFolderDissolve.RecoverCopy(Root,State,text=>Log("windows_folder_recovery",new{text}));
            if(next is null)return;
            if(JsonSerializer.Serialize(next,StateStore.Json)!=JsonSerializer.Serialize(State,StateStore.Json)){next.Revision=State.Revision+1;Store.Save(next);State=next;}
        }
        catch(Exception error)when(error is not OutOfMemoryException){Log("windows_folder_recovery_deferred",new{error=error.Message});}
    }
    internal void RestoreWindowsSmallFolder(long revision,string boardId,string folderId)
    {
        if(Store.ReadOnly||FilesBusy||State.Revision!=revision)
            throw new LayoutEditException("大文件夹或布局已变化，请重新打开菜单。");
        bool shortcut = State.Boards.Single(b => b.Id == boardId).Boxes
            .FirstOrDefault(box => box.Id == folderId)?.SourceShortcut is not null;
        CommitCollection(state => WindowsFolderExpansion.RestoreSmall(
            state, state.Boards.Single(b => b.Id == boardId), folderId, Desktop),
            shortcut ? "已恢复为快捷方式。" : "已恢复 Windows 小文件夹，目录和文件仍在原位置。", folderId);
    }
    internal void BeginWindowsFolderChange(long revision,string board,string folder)
    {
        if(Store.ReadOnly||FilesBusy||State.Revision!=revision||State.Boards.Single(b=>b.Id==board).Boxes.Single(box=>box.Id==folder).SourceDirectory is null)throw new LayoutEditException("文件夹或布局在确认期间发生变化，请重试。");
        windowsFolderBusy=true;
    }
    internal void CompleteWindowsFolderChange(WindowsFolderDissolve.Plan plan)
    {
        if(!windowsFolderBusy)throw new InvalidOperationException();
        // Saving the new references is the transaction's only commit point.
        // Notification failures after the save must not trigger file rollback.
        UndoPositions.Capture(State);var next=StateStore.Copy(State);WindowsFolderDissolve.Apply(next,plan,true);
        PrepareDesktopChange?.Invoke(next);Collections.ProtectReferences(State,next);next.Revision=State.Revision+1;Store.Save(next);State=next;
        try{SetStatus("Windows 文件夹已解散，内部项目已移到上一级目录。");}catch(Exception error)when(error is not OutOfMemoryException){Log("windows_folder_notification_deferred",new{error=error.Message});}
    }
    internal void EndWindowsFolderChange()
    {
        windowsFolderBusy=false;RecoverWindowsFolderChanges();RefreshDesktop();
    }
}
