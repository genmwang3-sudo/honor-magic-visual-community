using System.Diagnostics;
using System.IO;
using System.Text.Json;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private sealed record StartOpening(long Epoch,long Stamp,StartMenuLayout ExpectedLayout,StartMenuLayout Layout,
        bool Writable,string? WindowsView,StartApplication[] CachedPins,string Notice);
    private NativeStartPreparation<StartOpening>? startPreparationState;
    private NativeStartPreparation<StartOpening> startPreparation => LazyInitializer.EnsureInitialized(ref startPreparationState);

    private Task<StartOpening> PrepareStartOpening()
    {
        long epoch=Interlocked.Read(ref startModeGeneration);
        var expected=appsLayout;
        CancellationToken cancellation;
        lock(appScanGate) cancellation=StartCatalogCancellation();
        return startPreparation.Request(ct => {
            var timer=Stopwatch.StartNew();
            ct.ThrowIfCancellationRequested();
            long stamp=WindowsStartCatalog.LayoutStamp();
            var layout=expected;bool writable=false;string notice="";
            try { layout=StartMenuFolders.Read(deployment.DataDirectory);writable=true; }
            catch(Exception e) when(e is IOException or UnauthorizedAccessException or JsonException or InvalidDataException)
            { notice="固定文件夹配置暂不可用。"; }
            ct.ThrowIfCancellationRequested();
            string? view=WindowsStartViews.ReadPreference();
            var cached=WindowsStartCatalog.ReadPinCache(StartPinCachePath,stamp);
            log("independent_start_preparation",new{ms=timer.Elapsed.TotalMilliseconds,writable,cachedPins=cached.Length,epoch});
            return new StartOpening(epoch,stamp,expected,layout,writable,view,cached,notice);
        },cancellation);
    }

    private bool ApplyStartOpening(StartOpening prepared)
    {
        if(prepared.Epoch!=Interlocked.Read(ref startModeGeneration)||UsesWindowsStart||
            !ReferenceEquals(appsLayout,prepared.ExpectedLayout)||appsFolderDraft is not null)return false;
        appsLayout=prepared.Layout;appsFoldersWritable=prepared.Writable;windowsAppsView=prepared.WindowsView;
        if(prepared.Notice.Length>0&&appsNotice.Length==0)appsNotice=prepared.Notice;
        if(startCatalog?.Pins is null&&loadedStartCacheStamp!=prepared.Stamp){
            if(prepared.CachedPins.Length>0)windowsPinnedApps=prepared.CachedPins;
            loadedStartCacheStamp=prepared.Stamp;
        }
        return true;
    }

    private async Task PrepareAndWarmStart()
    {
        if(UsesWindowsStart||stop.IsCancellationRequested||Volatile.Read(ref closing)!=0)return;
        try {
            var prepared=await PrepareStartOpening().ConfigureAwait(false);
            lock(appScanGate){
                if(prepared.Epoch!=Interlocked.Read(ref startModeGeneration)||UsesWindowsStart||stop.IsCancellationRequested||Volatile.Read(ref closing)!=0)return;
                if(appScan is null||appScan.IsCompleted&&(prepared.Stamp!=startLayoutStamp||DateTimeOffset.UtcNow-appsRead>TimeSpan.FromMinutes(1)||!appScan.IsCompletedSuccessfully||startCatalog?.PinReadError is not null))BeginAppScan(prepared.Stamp);
            }
        }catch(OperationCanceledException) when(stop.IsCancellationRequested||UsesWindowsStart) { }
        catch(Exception e) when(e is not OutOfMemoryException){LogStart("independent_start_preparation_failed",new{type=e.GetType().Name});}
    }

    private async Task RefreshStartOpening(string token,long generation)
    {
        var pending=startPreparation.Pending;if(pending is null)return;
        try {
            var prepared=await pending.ConfigureAwait(false);
            await popupGate.WaitAsync(stop.Token);
            try {
                lock(currentGate)if(prepared.Epoch!=Interlocked.Read(ref startModeGeneration)||UsesWindowsStart||currentToken!=token||popupGeneration!=generation||currentKind!="@magic/apps-menu")return;
                if(ApplyStartOpening(prepared))await UpdateAppsPanel(token,preserveScroll:true);
            }finally{popupGate.Release();}
            // The background preparation may have started a new catalog read.
            // Existing completed-result guards coalesce this with the opener's waiter.
            _=RefreshApplications(token,generation);
        }catch(OperationCanceledException) when(stop.IsCancellationRequested||UsesWindowsStart) { }
        catch(Exception e) when(e is not OutOfMemoryException){LogStart("independent_start_preparation_publish_failed",new{type=e.GetType().Name});}
    }
}
