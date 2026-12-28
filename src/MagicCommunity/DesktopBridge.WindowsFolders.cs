using System.IO;
using System.Text.Json;
using System.Windows;

namespace MagicCommunity;

public sealed partial class DesktopBridge
{
    private static Task<T> FolderSta<T>(Func<T> action)
    {
        var result=new TaskCompletionSource<T>(TaskCreationOptions.RunContinuationsAsynchronously);
        var thread=new Thread(()=>{try{result.SetResult(action());}catch(Exception error){result.SetException(error);}}){IsBackground=true,Name="Magic Windows folder action"};thread.SetApartmentState(ApartmentState.STA);thread.Start();return result.Task;
    }
    private async Task<object> WindowsFolderAction(JsonElement body,CancellationToken cancellation)
    {
        await fileOperations.WaitAsync(cancellation).ConfigureAwait(false);
        bool clipboardHeld=false;
        try
        {
            await clipboardCommands.WaitAsync(cancellation).ConfigureAwait(false);clipboardHeld=true;
            var ui=Application.Current.Dispatcher;
            long revision=body.GetProperty("revision").GetInt64();string kind=String(body,"kind");
            long directoryLease=0;
            var context=await ui.InvokeAsync(()=>{
                if(nativeLease is null||HasLostTakeover||controller.Store.ReadOnly||controller.FilesBusy||controller.State.Revision!=revision||!monitorBoards.TryGetValue(String(body,"monitorId"),out var id))throw new LayoutEditException("桌面或布局已变化，请重试。");
                directoryLease=leaseGeneration;
                if(kind=="restore-windows-folder")
                {
                    controller.RestoreWindowsSmallFolder(revision,id,String(body,"folderId"));
                    return (Board:id,State:(LayoutState?)null);
                }
                return (Board:id,State:StateStore.Copy(controller.State));
            });
            if(context.State is not {} layout)return new{ok=true,revision=controller.State.Revision};
            if(kind is "folder-address-edit" or "folder-address-clear")
                return await VirtualFolderDirectoryCommand.Execute(controller,ui,context.Board,String(body,"folderId"),revision,kind=="folder-address-clear",()=>nativeLease is not null&&!HasLostTakeover&&leaseGeneration==directoryLease,cancellation).ConfigureAwait(false);
            if(kind=="expand-windows-folder")
            {
                string? sourceFolder=body.TryGetProperty("sourceFolder",out var supplied)?supplied.GetString():null;if(sourceFolder=="")sourceFolder=null;
                var board=layout.Boards.Single(board=>board.Id==context.Board);
                var source=sourceFolder is null?board.RootItems:board.Boxes.Single(box=>box.Id==sourceFolder).Items;
                var item=source.SingleOrDefault(item=>Id(item)==String(body,"itemId"))??throw new LayoutEditException("来源文件夹已变化。");
                bool shortcut = sourceFolder is null && DesktopShortcutPolicy.Eligible(item);
                if (item.IsVirtual || (!item.IsFolder && !shortcut))
                    throw new LayoutEditException("请选择普通 Windows 文件夹或桌面快捷方式。");
                var contents = shortcut
                    ? await FolderSta(() => WindowsFolderExpansion.ReadShortcut(item)).ConfigureAwait(false)
                    : await Task.Run(() => new WindowsFolderExpansion.Contents(
                        WindowsFolderExpansion.DirectoryPath(item.Target), WindowsFolderExpansion.Read(item.Target)), cancellation).ConfigureAwait(false);
                cancellation.ThrowIfCancellationRequested();
                await ui.InvokeAsync(() =>
                {
                    if (controller.State.Revision != revision || nativeLease is null || HasLostTakeover)
                        throw new LayoutEditException("读取期间桌面已变化，请重试。");
                    controller.Commit(state => WindowsFolderExpansion.Expand(
                        state, state.Boards.Single(b => b.Id == context.Board), item, sourceFolder, contents),
                        shortcut ? "快捷方式已展开为大文件夹。" : "已展开为大文件夹，Windows 文件夹及内部路径保持不变。");
                });
                return new{ok=true,revision=controller.State.Revision};
            }
            var folder=layout.Boards.Single(board=>board.Id==context.Board).Boxes.Single(box=>box.Id==String(body,"folderId"));
            if(folder.DirectoryLink is not null)throw new LayoutEditException("请使用返回桌面收纳解除关联，不会移动实际目录内容。");
            if(folder.SourceDirectory is null)
            {
                await ui.InvokeAsync(()=>{if(controller.State.Revision!=revision)throw new LayoutEditException("布局已变化，请重试。");controller.Commit(state=>DesktopGridActions.Dissolve(state.Boards.Single(b=>b.Id==context.Board),folder.Id),"虚拟大文件夹已解散，文件路径保持不变。");});
                return NativeFolderDissolveMotionData.Virtual(folder,controller.State.Revision);
            }
            if(controller.Collections.IsManaged(folder.SourceDirectory))throw new LayoutEditException("此目录属于旧版实体收纳，请先恢复原位置再解散。");
            var plan=await Task.Run(()=>WindowsFolderDissolve.Prepare(context.Board,folder),cancellation).ConfigureAwait(false);
            bool yes=await ui.InvokeAsync(()=>MessageBox.Show(WindowsFolderDissolve.Confirmation(plan),"确认解散 Windows 文件夹",MessageBoxButton.YesNo,MessageBoxImage.Warning,MessageBoxResult.No)==MessageBoxResult.Yes);
            if(!yes)return new{ok=true,cancelled=true};
            await ui.InvokeAsync(()=>controller.BeginWindowsFolderChange(revision,context.Board,folder.Id));
            string? warning=null;
            try
            {
                await FolderSta(()=>{WindowsFolderDissolve.Execute(controller.Root,plan,()=>ui.Invoke(()=>controller.CompleteWindowsFolderChange(plan)),text=>warning=text);return true;}).ConfigureAwait(false);
                // Recycle only the still-identical empty original directory.
                // Failure here leaves an empty folder and never undoes saved moves.
                await FolderSta(()=>{try{if(WindowsFolderDissolve.CanRecycle(plan))ShellFileMove.Recycle(plan.Source);else warning="原目录已变化，已保留，未移入回收站。";}catch(Exception error)when(error is not OutOfMemoryException){warning="解散已完成；原来的空文件夹仍保留在原处。";controller.Log("windows_folder_recycle_deferred",new{error=error.Message});}return true;}).ConfigureAwait(false);
                return NativeFolderDissolveMotionData.Physical(plan,warning);
            }
            finally{await ui.InvokeAsync(()=>{controller.EndWindowsFolderChange();if(warning is not null)controller.SetStatus(warning);});}
        }
        finally{if(clipboardHeld)clipboardCommands.Release();fileOperations.Release();}
    }
}
