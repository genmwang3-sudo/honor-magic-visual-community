using System.IO;
using System.Text.Json;
using System.Windows;

namespace MagicCommunity;

internal static class ShellDropGate
{
    internal static DesktopItem Item(Board board,string key,string? folder)
    {
        var item=DesktopGroupBridgeActions.Resolve(board,[key],folder).Single();
        if(item.IsVirtual||!Path.IsPathFullyQualified(item.Target))throw new LayoutEditException("目标已不再是普通 Windows 项目。");
        return item;
    }
    internal static string Match(string actual,string expected)
    {
        string path=Path.TrimEndingDirectorySeparator(Path.GetFullPath(actual));
        if(!Path.IsPathFullyQualified(expected)||!StringComparer.OrdinalIgnoreCase.Equals(path,Path.TrimEndingDirectorySeparator(Path.GetFullPath(expected))))
            throw new LayoutEditException("拖放目标已变化，请重新拖动。");
        return path;
    }
    internal static uint Effect(uint effect,int allowed)
    {
        effect=ShellClipboardCommands.RequireDropEffect(effect);
        if(allowed<1||(allowed&~7)!=0||(allowed&effect)!=effect)throw new LayoutEditException("来源不允许本次拖放效果。");
        return effect;
    }
    internal static string Expanded(Board board,string folder)=>WindowsFolderExpansion.RequireOrdinaryDirectory(
        board.Boxes.Single(b=>b.Id==folder).SourceDirectory??throw new LayoutEditException("虚拟收纳不能作为物理目录。"));
    internal static string ExpandedSource(Board board,string folder,string[] paths){
        string directory=Expanded(board,folder);
        if(paths.Any(path=>!WindowsFolderExpansion.Direct(directory,path)))throw new LayoutEditException("大文件夹中的源项目已变化，请重新拖动。");
        return directory;
    }
}

public sealed partial class DesktopBridge
{
    private string[] ShellDropSources(string[] paths,NativeDesktopTrial.DragPayload? drag,long revision)
    {
        string[]? expected=null;var ordinary=new List<string>();
        if(drag is not null){
            if(drag.Revision!=revision||!monitorBoards.TryGetValue(drag.Board,out var source))throw new LayoutEditException("拖放来源已变化。");
            var board=controller.State.Boards.Single(b=>b.Id==source);
            if(!string.IsNullOrEmpty(drag.Folder)&&board.Boxes.Single(b=>b.Id==drag.Folder).SourceDirectory is not null)ordinary.Add(ShellDropGate.ExpandedSource(board,drag.Folder,paths));
            expected=DesktopGroupBridgeActions.Resolve(board,drag.Keys,drag.Folder)
                .Select(item=>item.IsVirtual?throw new LayoutEditException("系统入口不能作为文件拖入。"):item.Target).ToArray();
        }
        ShortcutDropGate.Paths(paths,expected);return ordinary.ToArray();
    }
    private Board ShellDropBoard(string monitor,long window,long revision)
    {
        if(!NativeCanFileDrop||revision!=controller.State.Revision||!widgetWindows.TryGetValue(monitor,out long current)||current!=window||!monitorBoards.TryGetValue(monitor,out var id))
            throw new LayoutEditException("桌面只读、正在处理文件或拖放目标已变化。");
        return controller.State.Boards.Single(b=>b.Id==id);
    }
    internal async Task<object> NativeAuthorizeShellFileDrop(string monitor,long window,long revision,string key,string? folder,
        string expected,string[] paths,NativeDesktopTrial.DragPayload? drag,CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();return await Application.Current.Dispatcher.InvokeAsync(()=>{
            cancellation.ThrowIfCancellationRequested();var board=ShellDropBoard(monitor,window,revision);var item=ShellDropGate.Item(board,key,folder);
            if(item.IsFolder)throw new LayoutEditException("目录拖放须由文件事务执行。");
            string target=ShellDropGate.Match(item.Target,expected);ShellDropSources(paths,drag,revision);
            if(!File.Exists(target))throw new FileNotFoundException("接收文件的目标已不存在。",target);
            // Only authorization. Shell must still supply/accept the actual handler.
            return (object)new{target};
        });
    }
    internal async Task<object> NativeShellFolderDrop(string monitor,long window,long revision,string scope,string? key,string? folder,
        string expected,string[] paths,NativeDesktopTrial.DragPayload? drag,uint effect,int allowed,(int X,int Y)? point,CancellationToken cancellation)
    {
        effect=ShellDropGate.Effect(effect,allowed);using var lifetime=CancellationTokenSource.CreateLinkedTokenSource(stopping.Token,cancellation);
        var token=lifetime.Token;long epoch=contextMenu.CaptureEpoch();var intents=new List<DesktopFileChanges.Intent>();var ui=Application.Current.Dispatcher;
        await fileOperations.WaitAsync(token).ConfigureAwait(false);
        bool requested=false;
        try{
            var operation=await ui.InvokeAsync(()=>{
                contextMenu.EnsureEpoch(epoch);var board=ShellDropBoard(monitor,window,revision);var ordinary=ShellDropSources(paths,drag,revision).ToList();
                string target=scope switch{
                    "item" when key is not null=>ShellDropGate.Item(board,key,folder) is {IsFolder:true} item?item.Target:throw new LayoutEditException("目标不再是目录。"),
                    "folder" when folder is not null=>ShellDropGate.Expanded(board,folder),
                    "desktop"=>Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
                    _=>throw new InvalidDataException("拖放范围无效。")};
                target=ShellDropGate.Match(target,expected);if(scope=="folder")ordinary.Add(target);var verified=ShellClipboardCommands.ValidateSelectionTransfer(paths,target);
                var expanded=controller.State.Boards.SelectMany(b=>b.Boxes).Select(b=>b.SourceDirectory).OfType<string>().ToArray();
                foreach(string source in verified)if(expanded.Any(path=>WindowsFolderExpansion.Same(path,source)||path.StartsWith(Path.TrimEndingDirectorySeparator(source)+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)))
                    throw new LayoutEditException("所选目录仍在桌面展开，请先恢复为小文件夹。");
                if(scope=="folder"&&Directory.EnumerateFileSystemEntries(target).Take(WindowsFolderExpansion.Limit+1).Count()+verified.Length>WindowsFolderExpansion.Limit)
                    throw new LayoutEditException("拖放后将超过 Windows 大文件夹的2000项上限。");
                var before=scope=="desktop"?Directory.EnumerateFileSystemEntries(target).ToHashSet(StringComparer.OrdinalIgnoreCase):null;
                foreach(string source in verified)intents.Add(DesktopFileChanges.PrepareExternalDrag(controller.Root,source));
                return (paths:verified,target,boardId:board.Id,page:board.ActivePageId,before,ordinary:ordinary.Distinct(StringComparer.OrdinalIgnoreCase).ToArray());
            });
            token.ThrowIfCancellationRequested();requested=true;
            using var body=JsonDocument.Parse(JsonSerializer.Serialize(new{requestId=Guid.NewGuid().ToString("N"),control=effect==1,shift=effect==2,preferredEffect=effect,ordinaryDirectories=operation.ordinary}));
            var outcome=await contextMenu.Route("/desktop-group-drop",body.RootElement,token,destination:operation.target,targets:operation.paths,expectedEpoch:epoch).ConfigureAwait(false);
            await ui.InvokeAsync(()=>{
                controller.FinishNativeDrags(intents.Select(i=>i.Id));intents.Clear();
                if(operation.before is not null){controller.RefreshDesktop();var incoming=controller.Desktop.Where(i=>!i.IsVirtual&&WindowsFolderExpansion.Direct(operation.target,i.Target)&&!operation.before.Contains(i.Target)).ToArray();
                    var screen=controller.Screens.FirstOrDefault(s=>s.Id==monitor);
                    if(incoming.Length>0&&screen is not null&&!controller.Store.ReadOnly&&!controller.FilesBusy&&boardScales.TryGetValue(monitor,out var scale))
                        controller.Commit(state=>{var board=state.Boards.Single(b=>b.Id==operation.boardId);DesktopPages.OnSourcePage(board,operation.page,()=>DesktopCreation.PlaceItems(state,board,incoming,Projection(board,screen,scale),point));},"已接收拖入文件。");
                }
            });
            return outcome;
        }finally{
            try{await ui.InvokeAsync(()=>{if(intents.Count>0)controller.FinishNativeDrags(intents.Select(i=>i.Id));if(requested){controller.RequestWindowsFolderRefresh();nativeDesktop.Refresh();}});}finally{fileOperations.Release();}
        }
    }
}
