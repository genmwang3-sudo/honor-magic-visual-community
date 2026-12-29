using System.IO;
using System.Text.Json;
using System.Windows;
namespace MagicCommunity;
public sealed partial class DesktopBridge
{
    // Native authenticated Drop calls directly; do not expose arbitrary recycling
    // paths to the older web adapter's HTTP route table.
    internal async Task<object> NativeRecycleDrop(string monitor,long revision,string[] values,CancellationToken cancellation)
    {
        using var lifetime=CancellationTokenSource.CreateLinkedTokenSource(stopping.Token,cancellation);
        var token=lifetime.Token;long epoch=contextMenu.CaptureEpoch();var intents=new List<DesktopFileChanges.Intent>();
        await fileOperations.WaitAsync(token).ConfigureAwait(false);
        try
        {
            var paths=await Application.Current.Dispatcher.InvokeAsync(()=>{
                contextMenu.EnsureEpoch(epoch);
                if(nativeLease is null||HasLostTakeover||controller.Store.ReadOnly||!monitorBoards.ContainsKey(monitor))throw new InvalidDataException("桌面状态已变化，请重新拖入。");
                if(revision!=controller.State.Revision)throw new LayoutEditException("桌面已更新，请重试。");
                var verified=DockRecycleDrop.Paths(values);
                foreach(string path in verified)if(!File.Exists(path)&&!Directory.Exists(path))throw new LayoutEditException("部分项目已失效，未开始回收操作。");
                foreach(string path in verified)intents.Add(DesktopFileChanges.PrepareExternalDrag(controller.Root,path));
                return verified;
            });
            using var command=JsonDocument.Parse(JsonSerializer.Serialize(new{requestId=Guid.NewGuid().ToString("N"),control=false,shift=false}));
            return await contextMenu.Route("/desktop-group-drop",command.RootElement,token,destination:ShellClipboardCommands.RecycleBinTarget,targets:paths,expectedEpoch:epoch).ConfigureAwait(false);
        }
        finally{
            try{await Application.Current.Dispatcher.InvokeAsync(()=>{controller.FinishNativeDrags(intents.Select(i=>i.Id));nativeDesktop.Refresh();});}
            finally{fileOperations.Release();}
        }
    }
}
