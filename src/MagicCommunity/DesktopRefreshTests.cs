using System.IO;
using System.Text.Json;
using System.Windows.Threading;

namespace MagicCommunity;

public static class DesktopRefreshTests
{
    public static object Run(string root)
    {
        string fixture=Path.GetFullPath(Path.Combine(root,"evidence/desktop-refresh/2026-10-19","fixture-"+Guid.NewGuid().ToString("N"))),desktop=Path.Combine(fixture,"desktop"),outside=Path.Combine(fixture,"outside");Directory.CreateDirectory(desktop);Directory.CreateDirectory(outside);
        string a=Path.Combine(desktop,"A.txt"),b=Path.Combine(desktop,"B.txt"),hidden=Path.Combine(desktop,"hidden.txt"),virtualTarget="::{645FF040-5081-101B-9F08-00AA002F954E}",extra="::{20D04FE0-3AEA-1069-A2D8-08002B30309D}";
        File.WriteAllText(a,"Owned A");File.WriteAllText(b,"Owned B");File.WriteAllText(hidden,"Owned hidden");File.SetAttributes(hidden,File.GetAttributes(hidden)|FileAttributes.Hidden);
        var first=new DesktopItem{Name="A",Target=a,FromDesktop=true};var second=new DesktopItem{Name="B",Target=b,FromDesktop=true};var virtualItem=new DesktopItem{Name="回收站",Target=virtualTarget,IsVirtual=true,FromDesktop=true};var box=new Box{Id="box",Name="保留"};
        var state=new LayoutState{Boards=[new(){Id="main",Name="主屏",RootItems=[first,second,virtualItem],Boxes=[box],Grid=new(){Columns=12,Rows=9,NativeInitialized=true}}]};var board=state.Boards[0];
        board.Grid!.Placements=new(){[DesktopGridActions.ItemKey(first)]=new(6,4,1,1),[DesktopGridActions.ItemKey(second)]=new(2,6,1,1),[DesktopGridActions.ItemKey(virtualItem)]=new(8,2,1,1),[DesktopGridActions.FolderKey(box)]=new(0,0,2,2)};
        var store=new StateStore(Path.Combine(fixture,"state"));store.Save(state);var checks=new List<object>();void Check(string name,bool pass){checks.Add(new{name,pass});if(!pass)throw new InvalidDataException(name);}
        HashSet<string> Physical()=>DesktopEnumerationGuard.ReadPhysicalDesktop([desktop]).Visible;
        string before=JsonSerializer.Serialize(state,StateStore.Json);byte[] disk=File.ReadAllBytes(store.FilePath);
        void Reject(string name,string[] raw,string[] shown){bool refused=false;try{DesktopEnumerationGuard.Validate(raw,shown,Physical());}catch(DesktopEnumerationUnavailableException){refused=true;}Check(name,refused&&before==JsonSerializer.Serialize(state,StateStore.Json)&&disk.SequenceEqual(File.ReadAllBytes(store.FilePath)));}
        var initialDirectory=DesktopEnumerationGuard.ReadPhysicalDesktop([desktop]);
        Check("physical visibility marks hidden files separately from missing files",
            initialDirectory.Visible.SetEquals([a,b])&&initialDirectory.Hidden.SetEquals([hidden])&&initialDirectory.All.Contains(hidden));
        Reject("full Shell plus transient empty Explorer cannot clear layout",[a,b,virtualTarget,extra],[]);
        Reject("both providers temporarily empty cannot clear existing filesystem items",[],[]);
        Reject("partial Explorer cannot clear one existing anchor",[a,b,virtualTarget],[a,virtualTarget]);
        Reject("matching partial providers cannot hide a remaining filesystem item",[a],[a]);
        Reject("partial Shell cannot accept a complete Explorer view",[a],[a,b,virtualTarget]);
        DesktopEnumerationGuard.Validate([a,b,virtualTarget,extra],[a,b,virtualTarget],Physical());
        var next=StateStore.Copy(state);DesktopGridActions.Reconcile(next,[first,second,virtualItem],[]);
        Check("returning full snapshot after empty or partial snapshots preserves every anchor",JsonSerializer.Serialize(next,StateStore.Json)==before);
        for(int i=0;i<12;i++){Reject("transient episode keeps layout cycle "+i,[a,b,virtualTarget],[]);DesktopEnumerationGuard.Validate([a,b,virtualTarget],[a,b,virtualTarget],Physical());}
        var legacy=StateStore.Copy(state);
        var legacyBoard=legacy.Boards[0];
        legacyBoard.RootItems[0].FromDesktop=false;
        var unreadable=Path.Combine(fixture,"not-mounted");
        legacyBoard.RootItems.AddRange([
            new(){Name="external",Target=Path.Combine(outside,"missing.txt")},
            new(){Name="hidden",Target=hidden},
            new(){Name="unavailable",Target=Path.Combine(unreadable,"missing.txt")}
        ]);
        var normalized=StateStore.Copy(legacy);
        DesktopGridActions.Reconcile(normalized,[first,second,virtualItem],[],DesktopEnumerationGuard.ReadPhysicalDesktop([desktop]));
        Check("a live desktop item saved as a reference regains desktop ownership",
            normalized.Boards[0].RootItems.Single(item=>item.Target==a).FromDesktop);

        File.Move(a,Path.Combine(outside,"A.txt"));DesktopEnumerationGuard.Validate([b,virtualTarget],[b,virtualTarget],Physical());
        DesktopGridActions.Reconcile(legacy,[second,virtualItem],[],DesktopEnumerationGuard.ReadPhysicalDesktop([desktop,unreadable]));
        Check("a deleted physical desktop item saved as a reference loses its tile and placement",
            !legacyBoard.RootItems.Any(item=>item.Target==a)&&!legacyBoard.Grid!.Placements.ContainsKey(DesktopGridActions.ItemKey(first)));
        Check("hidden, external and unreadable-directory references are not mistaken for deleted desktop files",
            legacyBoard.RootItems.Count==5&&legacyBoard.Grid!.Placements[DesktopGridActions.ItemKey(second)]==new GridRect(2,6,1,1));
        var ghostFolder=Path.Combine(outside,"Moved folder");
        var newLocation=Path.Combine(outside,"Moved folder new location");
        Directory.CreateDirectory(ghostFolder);Directory.Move(ghostFolder,newLocation);
        var externalReference=new DesktopItem{Name="old folder",Target=ghostFolder,IsFolder=true};
        var unavailableReference=new DesktopItem{Name="unavailable",Target=Path.Combine(unreadable,"Folder"),FromDesktop=true,IsFolder=true};
        legacyBoard.RootItems.AddRange([externalReference,unavailableReference,new(){Name="existing",Target=newLocation,IsFolder=true}]);
        DesktopGridActions.ReconcileBoard(legacyBoard);
        var directories=DesktopEnumerationGuard.ReadPhysicalDesktop([desktop,unreadable]);
        var snapshot=DesktopEnumerationGuard.VerifyRootReferences(
            new([second,virtualItem],new(StringComparer.OrdinalIgnoreCase),new(StringComparer.OrdinalIgnoreCase),PhysicalDesktop:directories),
            [ghostFolder,newLocation,unavailableReference.Target,@"\\unreachable\share\folder"]);
        Check("snapshot confirms moved local folder but keeps existing, offline and remote paths",
            snapshot.MissingRootTargets!.SetEquals([ghostFolder]));
        UnifiedDesktopGrid.PruneUnshownRoots(legacy,snapshot.MissingRootTargets!);
        DesktopGridActions.Reconcile(legacy,snapshot.Items,[],directories);
        Check("root cleanup drops only the stale folder and its placement",
            !legacyBoard.RootItems.Contains(externalReference)&&!legacyBoard.Grid!.Placements.ContainsKey(DesktopGridActions.ItemKey(externalReference))&&
            legacyBoard.RootItems.Contains(unavailableReference)&&Directory.Exists(newLocation));
        next=StateStore.Copy(state);DesktopGridActions.Reconcile(next,[second,virtualItem],[]);store.Save(next);
        Check("real source removal still removes only its membership",!next.Boards[0].RootItems.Any(item=>item.Target==a)&&next.Boards[0].RootItems.Count==2);
        Check("real deletion does not relocate surviving root and folder anchors",next.Boards[0].Grid!.Placements[DesktopGridActions.ItemKey(second)]==new GridRect(2,6,1,1)&&next.Boards[0].Grid!.Placements[DesktopGridActions.ItemKey(virtualItem)]==new GridRect(8,2,1,1)&&next.Boards[0].Grid!.Placements[DesktopGridActions.FolderKey(box)]==new GridRect(0,0,2,2));
        DesktopEnumerationGuard.Validate([b,virtualTarget],[b],Physical());
        UnifiedDesktopGrid.PruneUnshownRoots(next,new HashSet<string>([virtualTarget],StringComparer.OrdinalIgnoreCase));DesktopGridActions.Reconcile(next,[second],[]);
        Check("intentional hiding of a virtual icon is still accepted",next.Boards[0].RootItems.Count==1&&!next.Boards[0].Grid!.Placements.ContainsKey(DesktopGridActions.ItemKey(virtualItem)));
        File.Move(b,Path.Combine(outside,"B.txt"));DesktopEnumerationGuard.Validate([extra],[],Physical());DesktopGridActions.Reconcile(next,[],[]);
        Check("a genuinely empty desktop is accepted while its large folder remains",next.Boards[0].RootItems.Count==0&&next.Boards[0].Grid!.Placements[DesktopGridActions.FolderKey(box)]==new GridRect(0,0,2,2));
        bool backgroundChecked=DesktopSessionState.CanRefresh();
        if(backgroundChecked)CheckBackgroundRefresh(Path.Combine(fixture,"background"),first,second,Check);
        return new{allPass=true,checks,fixture,backgroundChecked,scope="Owned filesystem, grid reconciliation and controlled background reads; no live Explorer refresh or user layout writes"};
    }

    private static void CheckBackgroundRefresh(string root,DesktopItem first,DesktopItem second,Action<string,bool> check)
    {
        var controller=new AppController(root){DesktopActive=true};
        var ui=Dispatcher.CurrentDispatcher;
        var frame=new DispatcherFrame();
        Exception? failure=null;
        ui.BeginInvoke(new Action(async ()=>{
            try
            {
                var timeout=TimeSpan.FromSeconds(6);
                long? lease=1;
                int reads=0,publishes=0,activeReads=0,parallelReads=0;
                bool onUi=true;
                controller.Changed+=()=>{publishes++;onUi&=ui.CheckAccess();};
                using var release=new ManualResetEventSlim();
                var entered=new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
                DesktopEnumerationSnapshot Snapshot(DesktopItem value)=>new([value],new(StringComparer.OrdinalIgnoreCase),new([value.Target],StringComparer.OrdinalIgnoreCase));
                DesktopEnumerationSnapshot Read(bool managed)
                {
                    if(Interlocked.Increment(ref activeReads)>1)Interlocked.Increment(ref parallelReads);
                    try
                    {
                        if(Interlocked.Increment(ref reads)!=1)return Snapshot(second);
                        entered.SetResult(!ui.CheckAccess()&&Thread.CurrentThread.GetApartmentState()==ApartmentState.STA&&managed);
                        if(!release.Wait(timeout))throw new TimeoutException();
                        return Snapshot(first);
                    }
                    finally { Interlocked.Decrement(ref activeReads); }
                }

                bool referencesMatch=true;
                var work=controller.RequestDesktopRefresh("fixture",()=>lease,Read);
                check("desktop enumeration runs on an STA outside the UI",await entered.Task.WaitAsync(timeout));
                try
                {
                    var heartbeat=ui.InvokeAsync(()=>true,DispatcherPriority.Input);
                    check("UI input is serviced while a desktop read waits",await heartbeat.Task.WaitAsync(timeout)&&!work.IsCompleted);
                    for(int i=0;i<20;i++)referencesMatch&=ReferenceEquals(work,controller.RequestDesktopRefresh("fixture-change",()=>lease,Read));
                    check("coalesced requests share one in-flight task",referencesMatch);
                }
                finally { release.Set(); }
                await work.WaitAsync(timeout);
                check("only the newest coalesced snapshot reaches the UI",reads==2&&parallelReads==0&&publishes==1&&onUi&&controller.Desktop.Single().Target==second.Target);
                check("Explorer matching uses the accepted view and ignores order and case",controller.MatchesExplorerDesktop([second.Target.ToUpperInvariant()])&&!controller.MatchesExplorerDesktop([first.Target,second.Target]));

                await controller.RequestDesktopRefresh("fixture-unavailable",()=>lease,_=>throw new DesktopEnumerationUnavailableException("Controlled partial snapshot")).WaitAsync(timeout);
                check("an incomplete background snapshot keeps the previous layout",publishes==1&&controller.Desktop.Single().Target==second.Target);

                using var closeRelease=new ManualResetEventSlim();
                var closeEntered=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
                var interrupted=controller.RequestDesktopRefresh("fixture-lease",()=>lease,_=>{
                    closeEntered.SetResult();
                    if(!closeRelease.Wait(timeout))throw new TimeoutException();
                    return Snapshot(first);
                });
                try { await closeEntered.Task.WaitAsync(timeout); lease=2; }
                finally { closeRelease.Set(); }
                await interrupted.WaitAsync(timeout);
                check("a completed read cannot publish after desktop takeover changes",publishes==1&&controller.Desktop.Single().Target==second.Target);

                var priorEntered=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
                using var priorRelease=new ManualResetEventSlim();
                var previousOwner=controller.RequestDesktopRefresh("fixture-old-owner",()=>lease,_=>{
                    priorEntered.SetResult();
                    if(!priorRelease.Wait(timeout))throw new TimeoutException();
                    return Snapshot(second);
                });
                try
                {
                    await priorEntered.Task.WaitAsync(timeout);
                    lease=null;
                    _=controller.RequestDesktopRefresh("fixture-new-owner",()=>1,_=>Snapshot(first));
                }
                finally { priorRelease.Set(); }
                await previousOwner.WaitAsync(timeout);
                check("a replacement bridge can publish its own queued snapshot",publishes==2&&controller.Desktop.Single().Target==first.Target);

            }
            catch(Exception error){failure=error;}
            finally { frame.Continue=false; }
        }));
        Dispatcher.PushFrame(frame);
        if(failure is not null)System.Runtime.ExceptionServices.ExceptionDispatchInfo.Capture(failure).Throw();
    }
}
