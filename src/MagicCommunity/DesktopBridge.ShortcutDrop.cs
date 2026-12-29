using System.IO;
using System.Windows;

namespace MagicCommunity;

internal static class ShortcutDropGate
{
    internal static string Resolve(Board board,string key,string? folder)
    {
        var item=DesktopGroupBridgeActions.Resolve(board,[key],folder).Single();
        if(item.IsVirtual||item.IsFolder||!Path.IsPathFullyQualified(item.Target)||
            !Path.GetExtension(item.Target).Equals(".lnk",StringComparison.OrdinalIgnoreCase))
            throw new LayoutEditException("目标不再是可接收文件的 Windows 快捷方式。");
        return item.Target;
    }
    internal static void Paths(string[] paths,string[]? expected)
    {
        if(paths.Length is <1 or >100||paths.Distinct(StringComparer.OrdinalIgnoreCase).Count()!=paths.Length)
            throw new InvalidDataException("拖入文件列表无效。");
        foreach(string path in paths)
            if(string.IsNullOrWhiteSpace(path)||path.Length>32767||path.IndexOf('\0')>=0||!Path.IsPathFullyQualified(path))
                throw new InvalidDataException("拖入文件路径无效。");
        if(expected is not null&&!paths.ToHashSet(StringComparer.OrdinalIgnoreCase).SetEquals(expected))
            throw new LayoutEditException("实际拖入文件与本次选择不一致，已取消。");
    }
}

public sealed partial class DesktopBridge
{
    internal bool NativeCanFileDrop=>nativeLease is not null&&!HasLostTakeover&&!controller.Store.ReadOnly&&!controller.FilesBusy;

    internal async Task<object> NativeAuthorizeShortcutDrop(string monitor,long window,long revision,string key,
        string? folder,string expectedTarget,string[] paths,NativeDesktopTrial.DragPayload? drag,CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        return await Application.Current.Dispatcher.InvokeAsync(()=>
        {
            cancellation.ThrowIfCancellationRequested();
            if(!NativeCanFileDrop||revision!=controller.State.Revision||
                !widgetWindows.TryGetValue(monitor,out long view)||view!=window||
                !monitorBoards.TryGetValue(monitor,out var boardId))
                throw new LayoutEditException("桌面只读、正在处理文件或目标已变化，请稍后重新拖动。");
            string target=ShortcutDropGate.Resolve(controller.State.Boards.Single(b=>b.Id==boardId),key,folder);
            if(!StringComparer.OrdinalIgnoreCase.Equals(target,expectedTarget))
                throw new LayoutEditException("快捷方式目标已变化，已取消。");
            string[]? source=null;
            if(drag is not null)
            {
                if(drag.Revision!=controller.State.Revision||!monitorBoards.TryGetValue(drag.Board,out var sourceBoard))
                    throw new LayoutEditException("拖放来源已变化，已取消。");
                source=DesktopGroupBridgeActions.Resolve(controller.State.Boards.Single(b=>b.Id==sourceBoard),drag.Keys,drag.Folder)
                    .Select(item=>item.IsVirtual?throw new LayoutEditException("系统入口不能作为普通文件拖入。"):item.Target).ToArray();
            }
            ShortcutDropGate.Paths(paths,source);
            // Authorization only. The original OLE IDataObject and Windows
            // IDropTarget stay in the renderer; no command line is rebuilt here.
            return (object)new{target};
        });
    }
}
