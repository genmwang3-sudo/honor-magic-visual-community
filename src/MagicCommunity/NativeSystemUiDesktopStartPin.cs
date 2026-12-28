using System.Text.Json;
namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private readonly SemaphoreSlim desktopStartPinGate=new(1,1);
    private Func<string,CancellationToken,Task<WindowsStartCatalog>> readDesktopStartCatalog=WindowsStartCatalog.ReadForPin;
    internal async Task<DesktopStartPinOutcome> CompleteDesktopStartPin(DesktopStartPinReceipt receipt)
    {
        await desktopStartPinGate.WaitAsync(stop.Token);
        try
        {
            using var deadline=CancellationTokenSource.CreateLinkedTokenSource(stop.Token);
            deadline.CancelAfter(TimeSpan.FromSeconds(18));
            return await DesktopStartPin.Complete(receipt,DesktopStartPin.Current,async(path,token)=>{
                var catalog=await readDesktopStartCatalog(path,token);
                lock(appScanGate)
                {
                    if(!UsesWindowsStart&&Volatile.Read(ref closing)==0)
                    {
                        startCatalog=catalog;appScan=Task.FromResult(catalog);
                        startLayoutStamp=WindowsStartCatalog.LayoutStamp();appsRead=DateTimeOffset.UtcNow;
                        if(catalog.Pins is {} pins)windowsPinnedApps=pins;
                    }
                }
                return catalog;
            },async app=>{
                await popupGate.WaitAsync(stop.Token);
                try
                {
                    if(Volatile.Read(ref closing)!=0)throw new OperationCanceledException();
                    // Re-read under the existing writer gate; keep all folders,
                    // order, view mode and unrelated local pins.
                    var before=StartMenuFolders.Read(deployment.DataDirectory);
                    app=StartMenuFolders.CanonicalDesktopPin(before,app);
                    var next=StartMenuFolders.SetDesktopPin(before,app);
                    StartMenuFolders.Write(deployment.DataDirectory,next);
                    var saved=StartMenuFolders.Read(deployment.DataDirectory);
                    if(saved.LocalPins?.Contains(app.Id,StringComparer.Ordinal)!=true||
                       saved.DesktopPins?.Any(item=>item.Id==app.Id)!=true)throw new System.IO.IOException("社区版固定未通过回读。");
                    appsLayout=saved;appsFoldersWritable=true;appsRevision++;
                    pinnedApps=MergeStartPins();
                    string? token;lock(currentGate)token=currentKind=="@magic/apps-menu"?currentToken:null;
                    if(!UsesWindowsStart&&token is not null)
                        try{await UpdateAppsPanel(token,preserveScroll:true);}
                        catch(Exception error)when(error is not OutOfMemoryException){log("desktop_start_pin_projection_failed",new{type=error.GetType().Name});}
                }
                finally{popupGate.Release();}
            },deadline.Token);
        }
        catch(OperationCanceledException)when(!stop.IsCancellationRequested)
        {return new("unchanged","unknown","固定状态确认超时；Windows 命令没有重复执行，请重新打开开始菜单核对。");}
        finally{desktopStartPinGate.Release();}
    }
}
