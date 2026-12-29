using System.IO;
using System.Windows;

namespace MagicCommunity;

internal static class VirtualFolderTransfer
{
    // Default move changes collection membership only. Explicit copy creates a
    // real desktop copy so the original survives reconciliation and restart.
    internal static DesktopItem[] Prepare(string[] paths,string desktop,uint effect)
    {
        var verified=ShellDesktop.ValidateSelection(paths);
        if(effect is not (DesktopDropEffects.Copy or DesktopDropEffects.Move))throw new InvalidDataException();
        foreach(string path in verified)
            if(!File.Exists(path)&&!Directory.Exists(path))throw new FileNotFoundException("拖入项目已不存在。",path);
        if(effect==DesktopDropEffects.Copy)
        {
            verified=ShellClipboardCommands.ValidateSelectionTransfer(verified,desktop);
            verified=ShellClipboardCommands.TransferPaths(verified,desktop,move:false);
            if(verified.Length==0)throw new OperationCanceledException("Windows 没有完成复制，原文件已保留。");
        }
        return verified.Select(ShellDesktop.FromPath).ToArray();
    }
    internal static void Collect(LayoutState state,string boardId,string folderId,DesktopItem[] selected)
    {
        var board=state.Boards.Single(b=>b.Id==boardId);
        var destination=board.Boxes.Single(b=>b.Id==folderId);
        if(destination.SourceDirectory is not null)throw new LayoutEditException("收纳目标已经变成 Windows 文件夹，请重新拖动。");
        var targets=selected.Select(item=>item.Target).ToHashSet(StringComparer.OrdinalIgnoreCase);
        // Real expanded directories mirror their actual entries. A virtual
        // collection may reference them, but must not edit their membership.
        foreach(var other in state.Boards)
        {
            other.RootItems.RemoveAll(item=>targets.Contains(item.Target));
            foreach(var box in other.Boxes.Where(box=>box.SourceDirectory is null))
                box.Items.RemoveAll(item=>targets.Contains(item.Target));
        }
        LayoutActions.Add(destination,selected);
        foreach(var other in state.Boards)DesktopGridActions.ReconcileBoard(other);
    }
}

public sealed partial class DesktopBridge
{
    internal async Task<object> NativeVirtualFolderDrop(WindowsFolderDropTarget target,
        NativeDesktopTrial.DragPayload? drag,string[]? incoming,CancellationToken cancellation)
    {
        using var lifetime=CancellationTokenSource.CreateLinkedTokenSource(stopping.Token,cancellation);
        var token=lifetime.Token;var ui=Application.Current.Dispatcher;long epoch=contextMenu.CaptureEpoch();
        await fileOperations.WaitAsync(token).ConfigureAwait(false);
        try
        {
            var operation=await ui.InvokeAsync(()=>
            {
                contextMenu.EnsureEpoch(epoch);
                if(nativeLease is null||HasLostTakeover||controller.Store.ReadOnly||controller.FilesBusy||
                    target.Folder is null||!monitorBoards.TryGetValue(target.Monitor,out var boardId))
                    throw new LayoutEditException("桌面或收纳目标已变化，请重新拖动。");
                var board=controller.State.Boards.Single(b=>b.Id==boardId);
                var folder=board.Boxes.Single(b=>b.Id==target.Folder);
                if(folder.SourceDirectory is not null)throw new LayoutEditException("目标不是虚拟大文件夹。");
                string[] paths;
                if(drag is not null)
                {
                    if(drag.Revision!=controller.State.Revision||!monitorBoards.TryGetValue(drag.Board,out var sourceId))
                        throw new LayoutEditException("拖放来源或桌面布局已变化。");
                    var source=controller.State.Boards.Single(b=>b.Id==sourceId);
                    var items=DesktopGroupBridgeActions.Resolve(source,drag.Keys,drag.Folder);
                    if(items.Any(item=>item.IsVirtual))throw new LayoutEditException("系统入口不能复制为普通文件。");
                    paths=items.Select(item=>item.Target).ToArray();
                }
                else paths=incoming is {Length:>=1 and <=100}?incoming:throw new InvalidDataException("拖入文件列表无效。");
                uint effect=DesktopDropEffects.Select(target.Control,target.Shift,target.AllowedEffects,DesktopDropEffects.Move);
                return (boardId,folderId:folder.Id,paths,effect,revision:controller.State.Revision);
            });
            token.ThrowIfCancellationRequested();
            var items=await FolderSta(()=>VirtualFolderTransfer.Prepare(operation.paths,
                Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),operation.effect)).ConfigureAwait(false);
            token.ThrowIfCancellationRequested();
            await ui.InvokeAsync(()=>
            {
                contextMenu.EnsureEpoch(epoch);
                if(nativeLease is null||HasLostTakeover||controller.Store.ReadOnly||controller.FilesBusy||
                    operation.effect==DesktopDropEffects.Move&&controller.State.Revision!=operation.revision)
                    throw new LayoutEditException("收纳状态已变化，原文件与已复制文件均已保留。");
                controller.Commit(state=>VirtualFolderTransfer.Collect(state,operation.boardId,operation.folderId,items),
                    operation.effect==DesktopDropEffects.Copy?"已复制并收纳副本，原文件保留。":"已虚拟收纳，文件原路径未变。");
            });
            return new{effect=operation.effect,logical=operation.effect==DesktopDropEffects.Move};
        }
        finally{fileOperations.Release();}
    }
}