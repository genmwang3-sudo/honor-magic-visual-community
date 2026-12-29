using System.IO;
using System.Text.Json;
using System.Windows;

namespace MagicCommunity;

public sealed partial class CompositionDesktopRuntime
{
    private readonly DesktopDeviceMenu deviceMenu = new();

    // Resolve only the current board's item identities. No probes, process
    // starts, network calls or filesystem access on the context-menu path.
    private string[]? DeviceFiles(string board,string? folder,string[] ids)
    {
        if (disposed || preview || controller.Store.ReadOnly || !interconnectHost.ContextMenuEnabled ||
            ids.Length == 0 || ids.Any(string.IsNullOrWhiteSpace)) return null;
        var b = controller.State.Boards.FirstOrDefault(x=>x.Id==board);
        if (b == null || !controller.Screens.Any(s=>s.Id==board)) return null;
        var members = string.IsNullOrEmpty(folder) ? b.RootItems : b.Boxes.FirstOrDefault(f=>f.Id==folder)?.Items;
        if (members == null) return null;
        var wanted = new Dictionary<string,int>(StringComparer.Ordinal);
        for(int i=0;i<ids.Length;i++) if(!wanted.TryAdd("item:"+ids[i],i)) return null;
        var paths = new string[ids.Length];
        foreach (var item in members)
        {
            if (!wanted.TryGetValue(DesktopGridActions.ItemKey(item),out int i)) continue;
            if (paths[i] != null || item.IsFolder || item.IsVirtual || !DesktopDeviceMenu.Local(item.Target)) return null;
            paths[i] = item.Target;
        }
        return paths.Any(string.IsNullOrEmpty) ? null : paths;
    }

    private object? OfferDeviceMenu(string request,string board,string? folder,string[] ids)
    {
        var paths = DeviceFiles(board,folder,ids);
        if (paths == null) return null;
        var targets = interconnectHost.Nearby?.View;
        return deviceMenu.Open(request,board,folder,controller.State.Revision,ids,paths,
            interconnectHost.TopDrop?.MenuTarget(),targets is { Busy:false } available ? available.Peers : []);
    }

    private async Task SendDeviceFiles(string request,string action,string board,string? folder,string[] ids)
    {
        string title = "发送到设备";
        async Task Note(string text)
        {
            if(!disposed && connected) await Send(new { type="card-notice", title, text });
        }
        try
        {
            var paths = DeviceFiles(board,folder,ids) ?? throw new LayoutEditException("文件选择或互联开关已变化，请重新打开菜单。");
            long revision = controller.State.Revision;
            var target = deviceMenu.Take(request,board,folder,revision,ids,paths,action);
            void Revalidate()
            {
                if(controller.State.Revision != revision || DeviceFiles(board,folder,ids) is not { } current ||
                   !paths.SequenceEqual(current,StringComparer.OrdinalIgnoreCase))
                    throw new LayoutEditException("所选文件已变化，请重新右键选择。");
            }

            if(target.Peer is { } peer)
            {
                title = "华为分享";
                var share = interconnectHost.Nearby;
                if (share == null || paths.Length != 1 || !share.View.Peers.Any(p=>ReferenceEquals(p,peer)))
                    throw new LayoutEditException("华为分享目标已过期，请在互联设置中重新查找。");
                var lan = await Task.Run(share.CurrentLan);
                var link = lan.NetworkFor(peer.Address) ?? throw new LayoutEditException("当前网络已变化，请重新查找。");
                Revalidate();
                if (MessageBox.Show($"将「{Path.GetFileName(paths[0])}」发送到「{peer.Name}」？\n{peer.Endpoint} · {link.Name}（{link.Address}）",
                    title, MessageBoxButton.YesNo, MessageBoxImage.Question,MessageBoxResult.No)!=MessageBoxResult.Yes) return;
                Revalidate();
                if (share.View.Busy) throw new LayoutEditException("华为分享正在处理其他文件，请稍后再试。");
                await share.Send(lan,peer,paths[0]);
                await Note(share.View.Status);
                return;
            }

            if(target.Channel is not { } channel || interconnectHost.TopDrop is not { } drop)
                throw new LayoutEditException("设备已断开，请重新选择。");
            await Task.Run(() => {
                foreach(var path in paths) using(HiShareFiles.OpenPlain(path)) { }
            });
            Revalidate();
            await drop.SendFromMenu(channel,paths);
        }
        catch(Exception e) when(e is LayoutEditException or HiShareProblem or InvalidOperationException)
        {
            await Note(e.Message);
        }
        catch(Exception e) when(e is not OutOfMemoryException)
        {
            await Note("无法发送，请检查文件是否可读、设备是否在线，再重新选择。");
        }
    }
}
