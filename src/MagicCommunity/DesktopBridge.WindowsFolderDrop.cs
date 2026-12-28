using System.IO;
using System.Windows;

namespace MagicCommunity;

internal sealed record WindowsFolderDropTarget(string Monitor,string? Folder,bool Control,bool Shift,
    (int X,int Y)? Point=null,int AllowedEffects=3);

internal static class WindowsFolderTransfer
{
    internal sealed record Receipt(uint Effect,string[] CreatedPaths);
    internal static uint Effect(string[] paths,string destination,bool control,bool shift,int allowed)
        =>DesktopDropEffects.Select(control,shift,allowed,
            ShellClipboardCommands.SelectionEffect(paths,destination,false,false));
    internal static Receipt Execute(string[] paths,string destination,string? expandedSource,
        bool expandedDestination,bool control,bool shift,int allowed)
        =>ExecuteWithDefault(paths,destination,expandedSource,expandedDestination,control,shift,allowed,false);

    internal static Receipt ExecuteWithDefault(string[] paths,string destination,string? expandedSource,
        bool expandedDestination,bool control,bool shift,int allowed,bool copyByDefault)
    {
        if(expandedSource is not null)
        {
            var source=WindowsFolderExpansion.RequireOrdinaryDirectory(expandedSource);
            if(paths.Any(path=>!WindowsFolderExpansion.Direct(source,path)))
                throw new LayoutEditException("大文件夹中的源项目已变化，请重新拖动。");
        }
        destination=expandedDestination?WindowsFolderExpansion.RequireOrdinaryDirectory(destination):
            Path.TrimEndingDirectorySeparator(Path.GetFullPath(destination));
        var verified=ShellClipboardCommands.ValidateSelectionTransfer(paths,destination);
        uint effect=expandedDestination?DesktopDropEffects.Select(control,shift,allowed,copyByDefault?DesktopDropEffects.Copy:DesktopDropEffects.Move):Effect(verified,destination,control,shift,allowed);
        if(effect==2)verified=verified.Where(path=>!WindowsFolderExpansion.Direct(destination,path)).ToArray();
        if(verified.Length==0)return new(0,[]);
        if(expandedDestination&&Directory.EnumerateFileSystemEntries(destination).Take(WindowsFolderExpansion.Limit+1).Count()
            +verified.Length>WindowsFolderExpansion.Limit)
            throw new LayoutEditException("拖放后将超过 Windows 大文件夹的 2000 项上限。");

        var created=ShellClipboardCommands.TransferPaths(verified,destination,move:effect==2)
            .Where(path=>WindowsFolderExpansion.Direct(destination,path)).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
        if(effect==2&&verified.Any(path=>File.Exists(path)||Directory.Exists(path)))
            throw new LayoutEditException("Windows 未移动全部项目，未完成的项目仍在原处。");
        return new(effect,created);
    }
}

public sealed partial class DesktopBridge
{
    internal async Task<object> NativeWindowsFolderDrop(WindowsFolderDropTarget target,NativeDesktopTrial.DragPayload? drag,
        string[]? incoming,CancellationToken cancellation)
    {
        using var lifetime=CancellationTokenSource.CreateLinkedTokenSource(stopping.Token,cancellation);
        var token=lifetime.Token;long epoch=contextMenu.CaptureEpoch();
        var intents=new List<DesktopFileChanges.Intent>();
        var ui=Application.Current.Dispatcher;
        WindowsFolderTransfer.Receipt? receipt=null;
        bool requested=false;
        await fileOperations.WaitAsync(token).ConfigureAwait(false);
        try
        {
            var operation=await ui.InvokeAsync(()=>
            {
                contextMenu.EnsureEpoch(epoch);
                if(nativeLease is null||HasLostTakeover||controller.Store.ReadOnly||controller.FilesBusy||
                    !monitorBoards.TryGetValue(target.Monitor,out var destinationBoard))
                    throw new LayoutEditException("桌面状态已变化，请重新拖动。");

                var destination=controller.State.Boards.Single(board=>board.Id==destinationBoard);
                string? sourceDirectory=null;
                string[] paths;
                if(drag is not null)
                {
                    if(drag.Revision!=controller.State.Revision||!monitorBoards.TryGetValue(drag.Board,out var sourceBoard))
                        throw new LayoutEditException("拖放来源或桌面布局已变化。");
                    var source=controller.State.Boards.Single(board=>board.Id==sourceBoard);
                    sourceDirectory=drag.Folder is null?null:source.Boxes.Single(box=>box.Id==drag.Folder).SourceDirectory;
                    var items=DesktopGroupBridgeActions.Resolve(source,drag.Keys,drag.Folder);
                    if(items.Any(item=>item.IsVirtual))throw new LayoutEditException("系统入口不能作为真实文件拖放。");
                    paths=items.Select(item=>item.Target).ToArray();
                }
                else paths=incoming is {Length:>=1 and <=100}?incoming:throw new InvalidDataException("拖入的文件列表无效。");

                var destinationFolder=target.Folder is null?null:destination.Boxes.Single(box=>box.Id==target.Folder);
                string directory=target.Folder is null?Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory):
                    destinationFolder!.SourceDirectory??
                    throw new LayoutEditException("虚拟收纳没有实际目录，请将文件拖到桌面或 Windows 文件夹。");
                if(target.Folder is null&&sourceDirectory is null)throw new InvalidDataException("缺少已展开的 Windows 来源文件夹。");
                var expanded=controller.State.Boards.SelectMany(board=>board.Boxes).Select(box=>box.SourceDirectory).OfType<string>().ToArray();
                return (paths,directory,sourceDirectory,destinationBoard,page:destination.ActivePageId,expanded,copyByDefault:destinationFolder?.SourceShortcut is not null);
            });
            foreach(var source in operation.paths)
                if(operation.expanded.Any(path=>WindowsFolderExpansion.Same(path,source)||
                    path.StartsWith(Path.TrimEndingDirectorySeparator(source)+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)))
                    throw new LayoutEditException("所选文件夹包含仍在桌面展开的目录，请先恢复为小文件夹。");

            await ui.InvokeAsync(()=>
            {
                contextMenu.EnsureEpoch(epoch);
                if(drag is not null&&drag.Revision!=controller.State.Revision)
                    throw new LayoutEditException("桌面布局已变化，请重新拖动。");
                foreach(string path in operation.paths)intents.Add(DesktopFileChanges.PrepareExternalDrag(controller.Root,path));
            });
            token.ThrowIfCancellationRequested();
            requested=true;
            receipt=await FolderSta(()=>WindowsFolderTransfer.ExecuteWithDefault(operation.paths,operation.directory,operation.sourceDirectory,
                target.Folder is not null,target.Control,target.Shift,target.AllowedEffects,operation.copyByDefault)).ConfigureAwait(false);
            if(target.Folder is null&&receipt.CreatedPaths.Length>0)
            {
                var created=receipt.CreatedPaths.ToHashSet(StringComparer.OrdinalIgnoreCase);
                await ui.InvokeAsync(()=>
                {
                    controller.FinishNativeDrags(intents.Select(intent=>intent.Id));
                    intents.Clear();
                    var screen=controller.Screens.FirstOrDefault(s=>s.Id==target.Monitor);
                    if(screen is null||controller.Store.ReadOnly||controller.FilesBusy||
                        !boardScales.TryGetValue(target.Monitor,out var scale))return;
                    var items=controller.Desktop.Where(item=>created.Contains(item.Target)).ToArray();
                    if(items.Length==0)return;
                    controller.Commit(state=>
                    {
                        var board=state.Boards.Single(b=>b.Id==operation.destinationBoard);
                        var page=board.Pages?.Any(p=>p.Id==operation.page)==true?operation.page:null;
                        DesktopPages.OnSourcePage(board,page,()=>DesktopCreation.PlaceItems(state,board,items,
                            Projection(board,screen,scale),target.Point));
                    },"已将 Windows 大文件夹中的项目放到桌面。");
                });
            }
            return new{effect=receipt.Effect};
        }
        finally
        {
            try
            {
                await ui.InvokeAsync(()=>
                {
                    if(intents.Count>0)controller.FinishNativeDrags(intents.Select(intent=>intent.Id));
                    if(requested){controller.RequestWindowsFolderRefresh();nativeDesktop.Refresh();}
                });
            }
            finally{fileOperations.Release();}
        }
    }
}
