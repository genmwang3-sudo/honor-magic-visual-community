using System.Diagnostics;
using System.Text.Json;
using System.Windows.Threading;

namespace MagicCommunity;

public sealed partial class AppController
{
    private long synchronousDesktopRefresh;
    private HashSet<string>? explorerDesktopTargets;
    private DesktopDirectorySnapshot? desktopDirectories;
    private (string Source,Func<long?> Lease,Func<bool,DesktopEnumerationSnapshot> Read)? requestedDesktopRefresh;
    private Task? desktopRefreshTask;

    internal bool MatchesExplorerDesktop(IEnumerable<string> targets)=>explorerDesktopTargets?.SetEquals(targets)==true;

    private bool CanReadDesktop()=>!FilesBusy&&Screens.Count!=0&&DesktopSessionState.CanRefresh();

    private string[] RootReferenceTargets()=>Store.ReadOnly?[]:State.Boards
        .SelectMany(board=>board.RootItems).Where(item=>!item.IsVirtual).Select(item=>item.Target).ToArray();

    public void RefreshDesktop()
    {
        if(!CanReadDesktop())return;
        ++synchronousDesktopRefresh;
        var timing=Stopwatch.StartNew();
        try
        {
            var snapshot=DesktopEnumerationGuard.VerifyRootReferences(ShellDesktop.Enumerate(DesktopActive),RootReferenceTargets());
            Boot?.Mark("desktopEnumerated");
            ApplyDesktopSnapshot(snapshot,"synchronous",timing);
        }
        catch(DesktopEnumerationUnavailableException error) { DesktopSnapshotDeferred("synchronous",error,timing); }
        catch(Exception error) { Error("读取桌面失败",error); }
    }

    // Only the read crosses apartments. Apply against the current UI-owned
    // layout, and never publish a read overtaken by a change or file transaction.
    internal Task RequestDesktopRefresh(string source,Func<long?> currentLease,Func<bool,DesktopEnumerationSnapshot>? read=null)
    {
        requestedDesktopRefresh=(source,currentLease,read??ShellDesktop.Enumerate);
        return desktopRefreshTask??=DrainDesktopRefresh();
    }

    private async Task DrainDesktopRefresh()
    {
        await Dispatcher.Yield(DispatcherPriority.Background);
        try
        {
            while(requestedDesktopRefresh is {} request)
            {
                requestedDesktopRefresh=null;
                if(request.Lease() is not {} lease||!CanReadDesktop())continue;
                var screens=Screens;
                long revision=State.Revision,synchronous=synchronousDesktopRefresh;
                bool managed=DesktopActive;
                var references=RootReferenceTargets();
                var timing=Stopwatch.StartNew();
                try
                {
                    var snapshot=await ReadDesktopOnSta(()=>DesktopEnumerationGuard.VerifyRootReferences(request.Read(managed),references));
                    if(requestedDesktopRefresh is not null||synchronous!=synchronousDesktopRefresh||request.Lease()!=lease||!CanReadDesktop())continue;
                    if(revision!=State.Revision||!ReferenceEquals(screens,Screens)||managed!=DesktopActive)
                    {
                        requestedDesktopRefresh=request;
                        continue;
                    }
                    ApplyDesktopSnapshot(snapshot,request.Source,timing);
                }
                catch(Exception error) when(error is not OutOfMemoryException)
                {
                    DesktopSnapshotDeferred(request.Source,error,timing);
                }
            }
        }
        finally { desktopRefreshTask=null; }
    }

    private static Task<DesktopEnumerationSnapshot> ReadDesktopOnSta(Func<DesktopEnumerationSnapshot> read)
    {
        var completion=new TaskCompletionSource<DesktopEnumerationSnapshot>(TaskCreationOptions.RunContinuationsAsynchronously);
        var thread=new Thread(()=>{
            try { completion.SetResult(read()); }
            catch(Exception error) { completion.SetException(error); }
        }){IsBackground=true,Name="Magic desktop enumeration"};
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        return completion.Task;
    }

    private void ApplyDesktopSnapshot(DesktopEnumerationSnapshot snapshot,string source,Stopwatch timing)
    {
        double applyStart=timing.Elapsed.TotalMilliseconds;
        var desktop=DesktopShortcutPolicy.Filter(snapshot.Items,ShortcutInfo,State);
        if(!Store.ReadOnly)
        {
            UndoPositions.Capture(State);
            using var originalLayout=StateStore.Capture(State,out var next);
            UnifiedDesktopGrid.PruneUnshownRoots(next,snapshot.HiddenTargets);
            if(snapshot.MissingRootTargets is {Count:>0} missing)UnifiedDesktopGrid.PruneUnshownRoots(next,missing);
            DesktopShortcutPolicy.Prune(next,ShortcutInfo);
            UndoPositions.Restore(next,desktop,Screens);
            DesktopGridActions.Reconcile(next,desktop,Screens,snapshot.PhysicalDesktop);
            DesktopMonitorLayout.ReconcileMembership(State,next);
            DesktopMonitorLayout.Reconcile(next,Screens);
            if(Store.NeedsMigration||originalLayout.Changed(next))
            {
                next.Revision=State.Revision+1;
                Store.Save(next);
                State=next;
            }
        }
        double publishStart=timing.Elapsed.TotalMilliseconds;
        Desktop=desktop;
        desktopDirectories=snapshot.PhysicalDesktop;
        explorerDesktopTargets=snapshot.ExplorerTargets;
        desktopLoaded=true;
        RequestWindowsFolderRefresh();
        SetStatus($"已读取 {Desktop.Count} 个桌面项目，包含文件夹、公共桌面和 Shell 虚拟项。");
        double elapsedMs=timing.Elapsed.TotalMilliseconds;
        Log("desktop_enumerated",new{
            source,count=Desktop.Count,folders=Desktop.Count(item=>item.IsFolder),virtualItems=Desktop.Count(item=>item.IsVirtual),
            elapsedMs,readAndDispatchMs=applyStart,namespaceMs=snapshot.NamespaceMs,
            explorerViewMs=snapshot.ExplorerViewMs,verifyAndMergeMs=snapshot.VerifyAndMergeMs,
            reconcileMs=publishStart-applyStart,publishMs=elapsedMs-publishStart
        });
    }

    private void DesktopSnapshotDeferred(string source,Exception error,Stopwatch timing)
        =>Log("desktop_snapshot_deferred",new{source,reason=error.Message,errorType=error.GetType().Name,retainedItems=Desktop.Count,revision=State.Revision,elapsedMs=timing.Elapsed.TotalMilliseconds});
}
