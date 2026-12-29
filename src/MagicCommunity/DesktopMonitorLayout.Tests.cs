using System.IO;
using System.Text.Json;

namespace MagicCommunity;

internal static class DesktopMonitorLayoutTests
{
    internal static object Run(string root)
    {
        string output=Path.Combine(root,"artifacts","monitor-core-fixture-"+Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(output);
        var checks=new List<object>();var timings=new List<object>();int assertions=0;bool allPass=true;
        void Expect(bool value,string message){assertions++;if(!value)throw new InvalidDataException(message);}
        void Check(string name,Action action){try{action();checks.Add(new{name,allPass=true});}catch(Exception error){allPass=false;checks.Add(new{name,allPass=false,error=error.ToString()});}}
        string Stamp(object? value)=>JsonSerializer.Serialize(value,StateStore.Json);
        Display Screen(string id,bool primary=false,string? hardware=null)=>new(id,id,id,0,0,1000,800,primary){Dpi=96,PixelWidth=1000,PixelHeight=800,HardwareIdentity=hardware??"hw-"+id};
        var p=Screen("p",true);var s=Screen("s");var c=Screen("c",true);
        DesktopItem Item(string name,bool directory=false,bool shell=false)=>new(){Name=name,Target=shell?"::{645FF040-5081-101B-9F08-00AA002F954E}":Path.Combine(output,name),IsFolder=directory,IsVirtual=shell,FromDesktop=true};
        DesktopGrid Grid()=>new(){Columns=8,Rows=6,NativeInitialized=true,Bounded=true};
        LayoutState Fixture(bool extras=true)
        {
            var primary=new Board{Id="p",Name="primary",Paged=true,Pages=[new(){Id="p0",Grid=Grid()},new(){Id="p-user-empty",Grid=Grid()}],ActivePageId="p0",SortSettings=new(){Mode="name"}};
            var secondary=new Board{Id="s",Name="secondary",Paged=true,Pages=[new(){Id="s0",Grid=Grid()},new(){Id="s1",Grid=Grid()}],ActivePageId="s1",IconGrid=new(){Columns=8,Rows=6,RefWidth=1000,RefHeight=800},SortSettings=new(){Mode="type"}};
            var original=Item("primary.txt");primary.RootItems.Add(original);primary.Grid!.Placements.Add(DesktopGridActions.ItemKey(original),new(0,0,1,1));
            var first=Item("first.txt");var second=Item("second.txt");secondary.RootItems.AddRange([first,second]);
            secondary.Pages[0].Grid.Placements.Add(DesktopGridActions.ItemKey(first),new(7,5,1,1));
            secondary.Pages[1].Grid.Placements.Add(DesktopGridActions.ItemKey(second),new(6,4,1,1));
            if(extras)
            {
                var box=new Box{Id="box",Name="kept folder",Items=[Item("member.txt")]};secondary.Boxes.Add(box);secondary.Pages[0].Grid.Placements.Add(DesktopGridActions.FolderKey(box),new(0,0,2,2));
                var card=new DesktopCard{Id=new string('a',32),Type="system.clock",Columns=2,Rows=2,Settings=JsonSerializer.SerializeToElement(new{})};
                secondary.Cards=[card];secondary.Pages[0].Grid.Placements.Add(DesktopCards.Key(card),new(3,0,2,2));
            }
            var state=new LayoutState{SchemaVersion=12,Boards=[primary,secondary]};
            DesktopDisplayRecovery.Reconcile(state,[p,s]);StateStore.Validate(state);return state;
        }
        LayoutState Borrow(bool extras=false)
        {
            var state=Fixture(extras);DesktopMonitorLayout.SetMode(state,[p,s],"windows");
            DesktopDisplayRecovery.Reconcile(state,[p]);var result=DesktopMonitorLayout.Reconcile(state,[p]);
            Expect(result.Borrowed==(extras?4:2)&&state.MonitorLayout!.Loans.Count==(extras?4:2),"borrow fixture failed");StateStore.Validate(state);return state;
        }
        LayoutState BorrowOnTemporaryPage()
        {
            var state=Fixture(false);var primary=state.Boards[0];
            foreach(var page in primary.Pages!)for(int y=0;y<page.Grid.Rows;y++)for(int x=0;x<page.Grid.Columns;x++)
                if(DesktopGridActions.CanFit(page.Grid,new(x,y,1,1))){var item=Item("filler-"+page.Id+"-"+x+"-"+y);primary.RootItems.Add(item);page.Grid.Placements.Add(DesktopGridActions.ItemKey(item),new(x,y,1,1));}
            DesktopMonitorLayout.SetMode(state,[p],"windows");return state;
        }
        string[] Paths(LayoutState state)=>state.Boards.SelectMany(board=>board.RootItems.Concat(board.Boxes.SelectMany(box=>box.Items))).Select(item=>item.Target).Order(StringComparer.OrdinalIgnoreCase).ToArray();
        Board AddThird(LayoutState state)
        {
            var board=new Board{Id="c",Name="third",Paged=true,Pages=[new(){Id="c0",Grid=Grid()}],ActivePageId="c0"};state.Boards.Add(board);
            (state.Displays??=[]).Add(new(){Id="c",Hardware="hw-c",Label="third"});return board;
        }
        Check("default-is-no-op-and-keeps-board-instances",()=>{var state=Fixture();string before=Stamp(state);var board=state.Boards[0];var result=DesktopMonitorLayout.Reconcile(state,[p]);Expect(!result.Changed&&Stamp(state)==before&&ReferenceEquals(board,state.Boards[0]),"default layout changed");Expect(!DesktopMonitorLayout.HasOpenLoans(state)&&DesktopMonitorLayout.HasAuthority(state),"authority");});
        Check("connected-mode-upgrade-does-not-reassign",()=>{var state=Fixture();var paths=Paths(state);string boards=Stamp(state.Boards);var result=DesktopMonitorLayout.SetMode(state,[p,s],"windows");Expect(result.Changed&&state.SchemaVersion==13&&state.MonitorLayout!.Loans.Count==0,"mode upgrade");Expect(Stamp(state.Boards)==boards&&Paths(state).SequenceEqual(paths),"connected references moved");});
        Check("disconnect-keeps-paths-extras-sort-active-and-board-references",()=>{var state=Fixture();var primary=state.Boards[0];var secondary=state.Boards[1];var paths=Paths(state);string boxes=Stamp(secondary.Boxes),cards=Stamp(secondary.Cards),sort=Stamp(primary.SortSettings),icon=Stamp(secondary.IconGrid);DesktopMonitorLayout.SetMode(state,[p,s],"windows");DesktopDisplayRecovery.Reconcile(state,[p]);var result=DesktopMonitorLayout.Reconcile(state,[p]);Expect(result.Borrowed==4&&result.Returned==0,"count");Expect(ReferenceEquals(primary,state.Boards[0])&&ReferenceEquals(secondary,state.Boards[1]),"board object replaced");Expect(Paths(state).SequenceEqual(paths)&&secondary.RootItems.Count==0&&primary.RootItems.Count==3,"ownership");Expect(boxes==Stamp(primary.Boxes)&&cards==Stamp(primary.Cards)&&secondary.Boxes.Count==0&&!DesktopCards.Items(secondary).Any()&&icon==Stamp(secondary.IconGrid)&&sort==Stamp(primary.SortSettings)&&primary.ActivePageId=="p0"&&secondary.ActivePageId=="s1","unrelated data changed");Expect(primary.Pages!.Count==2&&primary.Pages[1].Id=="p-user-empty","existing page changed");Expect(state.MonitorLayout!.Loans.All(loan=>loan.Borrower.PageId=="p0"),"current page empty cells not preferred");StateStore.Validate(state);});
        Check("reconnect-restores-exact-page-rect-and-removes-only-temporary-page",()=>{var state=Borrow();DesktopDisplayRecovery.Reconcile(state,[p,s]);var result=DesktopMonitorLayout.Reconcile(state,[p,s]);var source=state.Boards[1];Expect(result.Returned==2&&state.MonitorLayout!.Loans.Count==0,"return count");Expect(source.Pages![0].Grid.Placements[DesktopGridActions.ItemKey(source.RootItems.Single(item=>item.Name=="first.txt"))]==new GridRect(7,5,1,1),"first anchor");Expect(source.Pages[1].Grid.Placements[DesktopGridActions.ItemKey(source.RootItems.Single(item=>item.Name=="second.txt"))]==new GridRect(6,4,1,1),"second anchor");Expect(state.Boards[0].Pages!.Select(page=>page.Id).SequenceEqual(new[]{"p0","p-user-empty"}),"user page removed");StateStore.Validate(state);});
        foreach(string kind in new[]{"directory","shortcut","namespace"})Check("root-icon-kind-"+kind,()=>{var state=Fixture(false);var board=state.Boards[1];var old=board.RootItems[0];var replacement=Item(kind=="shortcut"?"shortcut.lnk":kind,kind=="directory",kind=="namespace");var rect=board.Pages![0].Grid.Placements[DesktopGridActions.ItemKey(old)];board.Pages[0].Grid.Placements.Remove(DesktopGridActions.ItemKey(old));board.RootItems[0]=replacement;board.Pages[0].Grid.Placements.Add(DesktopGridActions.ItemKey(replacement),rect);string target=replacement.Target;DesktopMonitorLayout.SetMode(state,[p],"windows");Expect(state.Boards[0].RootItems.Any(item=>item.Target==target&&item.MonitorLoanToken is not null),"root kind not borrowed");DesktopDisplayRecovery.Reconcile(state,[p,s]);DesktopMonitorLayout.Reconcile(state,[p,s]);Expect(state.Boards[1].RootItems.Any(item=>item.Target==target&&item.MonitorLoanToken is null),"root kind not returned");});
        Check("serialization-restart-and-immutable-schema13-backup",()=>{var store=new StateStore(Path.Combine(output,"state"));var state=Fixture(false);store.Save(state);string original=File.ReadAllText(store.FilePath);DesktopMonitorLayout.SetMode(state,[p],"windows");store.Save(state);var copies=Directory.GetFiles(store.DirectoryPath,"*.before-monitor-v13-*.json");Expect(copies.Length==1&&File.ReadAllText(copies[0])==original,"immutable migration backup");var loaded=new StateStore(store.DirectoryPath).Load();Expect(!new StateStore(store.DirectoryPath).ReadOnly&&Stamp(loaded)==Stamp(state),"serialization");DesktopDisplayRecovery.Reconcile(loaded,[p,s]);Expect(DesktopMonitorLayout.Reconcile(loaded,[p,s]).Returned==2,"restart return");store.Save(loaded);Expect(Directory.GetFiles(store.DirectoryPath,"*.before-monitor-v13-*.json").Length==1,"backup repeated");});
        Check("both-mode-directions-offline-without-file-path-change",()=>{var state=Borrow(false);var paths=Paths(state);var result=DesktopMonitorLayout.SetMode(state,[p],"recovery");Expect(result.Returned==2&&DesktopMonitorLayout.Mode(state)=="recovery"&&state.Boards[1].RootItems.Count==2,"offline rollback");Expect(DesktopMonitorLayout.SetMode(state,[p],"windows").Borrowed==2&&Paths(state).SequenceEqual(paths),"reborrow");StateStore.Validate(state);});
        Check("return-conflict-stays-visible-and-mode-rollback-is-atomic",()=>{var state=Borrow(false);var loan=state.MonitorLayout!.Loans[0];var origin=state.Boards[1];var occupied=Item("occupied.txt");origin.RootItems.Add(occupied);origin.Pages!.Single(page=>page.Id==loan.Origin.PageId).Grid.Placements.Add(DesktopGridActions.ItemKey(occupied),loan.Origin.Rect);DesktopDisplayRecovery.Reconcile(state,[p,s]);var result=DesktopMonitorLayout.Reconcile(state,[p,s]);Expect(result.Returned==1&&result.Pending==1&&state.Boards[0].RootItems.Any(item=>item.MonitorLoanToken==loan.Token),"conflict overwrote or hid file");string before=Stamp(state);bool failed=false;try{DesktopMonitorLayout.SetMode(state,[p],"recovery");}catch(LayoutEditException){failed=true;}Expect(failed&&Stamp(state)==before,"failed rollback changed state");StateStore.Validate(state);});
        Check("unknown-or-conflicting-hardware-does-not-guess",()=>{var state=Borrow();string anchors=Stamp(state.Boards[1]);DesktopDisplayRecovery.Reconcile(state,[p,s with{HardwareIdentity="replacement"}]);var result=DesktopMonitorLayout.Reconcile(state,[p,s with{HardwareIdentity="replacement"}]);Expect(result.Returned==0&&result.Pending==2&&Stamp(state.Boards[1])==anchors,"replacement packed or returned");result=DesktopMonitorLayout.Reconcile(state,[p,s with{HardwareIdentity=""}]);Expect(result.Returned==0&&result.Pending==2,"unknown known-hardware return");DesktopDisplayRecovery.Reconcile(state,[p,s]);Expect(DesktopMonitorLayout.Reconcile(state,[p,s]).Returned==2,"actual original did not return");});
        Check("duplicate-hardware-remains-pending",()=>{var state=Borrow(false);var duplicate=Screen("x",hardware:"hw-s");DesktopDisplayRecovery.Reconcile(state,[p,s,duplicate]);var result=DesktopMonitorLayout.Reconcile(state,[p,s,duplicate]);Expect(result.Returned==0&&result.Pending==2,"duplicate hardware guessed");Expect(DesktopMonitorLayout.Reconcile(state,[p,s]).Returned==2,"unique retry failed");});
        Check("unique-edid-rebind-updates-loan-origin-before-return",()=>{var state=Borrow(false);var reconnected=s with{Id="new-interface"};DesktopDisplayRecovery.Reconcile(state,[p,reconnected]);Expect(state.MonitorLayout!.Loans.All(loan=>loan.OriginBoardId=="new-interface"),"loan kept stale origin");Expect(DesktopMonitorLayout.Reconcile(state,[p,reconnected]).Returned==2,"rebound return failed");});
        Check("one-unknown-replacement-does-not-adopt-open-loan-origin",()=>{var state=Borrow();var pageIds=state.Boards[1].Pages!.Select(page=>page.Id).ToArray();var other=Screen("x",hardware:"different");DesktopDisplayRecovery.Reconcile(state,[p,other]);Expect(state.Boards.Any(board=>board.Id=="s")&&state.Boards.Any(board=>board.Id=="x")&&state.Boards.Single(board=>board.Id=="s").Pages!.Select(page=>page.Id).SequenceEqual(pageIds),"origin adopted by guess");Expect(DesktopMonitorLayout.Reconcile(state,[p,other]).Returned==0,"replacement return");});
        Check("primary-role-exchange-is-not-display-identity",()=>{var state=Borrow(false);var swappedP=p with{Primary=false};var swappedS=s with{Primary=true};DesktopDisplayRecovery.Reconcile(state,[swappedP,swappedS]);Expect(DesktopMonitorLayout.Reconcile(state,[swappedP,swappedS]).Returned==2&&state.Boards[1].RootItems.Count==2,"primary role prevented return");});
        Check("borrower-disconnect-reloans-with-original-token-and-origin",()=>{var state=Borrow(false);var tokens=state.MonitorLayout!.Loans.Select(loan=>loan.Token).ToArray();AddThird(state);DesktopDisplayRecovery.Reconcile(state,[c]);var result=DesktopMonitorLayout.Reconcile(state,[c]);Expect(result.Borrowed==3&&state.MonitorLayout.Loans.Count==3,"reloan count");Expect(state.MonitorLayout.Loans.Where(loan=>tokens.Contains(loan.Token)).All(loan=>loan.OriginBoardId=="s"&&loan.BorrowerBoardId=="c"),"reloan chained or replaced token");DesktopDisplayRecovery.Reconcile(state,[c,s]);Expect(DesktopMonitorLayout.Reconcile(state,[c,s]).Returned==2,"reloan did not return original");StateStore.Validate(state);});
        Check("main-screen-rearrange-keeps-return-eligibility",()=>{var state=Borrow(false);var before=StateStore.Copy(state);var loan=state.MonitorLayout!.Loans[0];var borrower=state.Boards[0];borrower.Pages!.Single(page=>page.Id==loan.Borrower.PageId).Grid.Placements[DesktopGridActions.ItemKey(new(){Target=loan.Target})]=new(4,3,1,1);DesktopMonitorLayout.ReconcileMembership(before,state);Expect(state.MonitorLayout.Loans.Count==2&&state.MonitorLayout.Loans[0].Borrower.Rect==new GridRect(4,3,1,1),"local arrange ended loan");Expect(DesktopMonitorLayout.Reconcile(state,[p,s]).Returned==2,"local arrange blocked return");});
        Check("explicit-cross-screen-and-root-group-candidate-maintain-metadata",()=>{var state=Borrow(false);var third=AddThird(state);var loan=state.MonitorLayout!.Loans[0];string key=DesktopGridActions.ItemKey(new(){Target=loan.Target});string before=Stamp(state);DesktopRootGroupOperations.PlanAuto(state,"p",loan.Borrower.PageId,"c","c0",[key],key);Expect(Stamp(state)==before,"PlanAuto mutated metadata");DesktopRootGroupOperations.Move(state,"p",loan.Borrower.PageId,"c","c0",[key],key,2,2);Expect(state.MonitorLayout!.Loans.Count==1&&third.RootItems.Single().MonitorLoanToken is null,"explicit move did not end exact loan");Expect(DesktopMonitorLayout.Reconcile(state,[p,s,c with{Primary=false}]).Returned==1&&third.RootItems.Count==1,"explicit new owner was reclaimed");StateStore.Validate(state);});
        Check("move-into-box-ends-only-that-loan-and-clears-token",()=>{var state=Borrow(false);var before=StateStore.Copy(state);var target=state.Boards[0];var item=target.RootItems.First(item=>item.MonitorLoanToken is not null);target.RootItems.Remove(item);DesktopPages.Forget(target,DesktopGridActions.ItemKey(item));var box=new Box{Id="newbox",Name="new",Items=[item]};target.Boxes.Add(box);target.Grid!.Placements.Add(DesktopGridActions.FolderKey(box),new(5,0,2,2));DesktopMonitorLayout.ReconcileMembership(before,state);Expect(state.MonitorLayout!.Loans.Count==1&&box.Items[0].MonitorLoanToken is null,"box did not settle loan");StateStore.Validate(state);});
        Check("deleted-instance-cannot-revive-from-same-target",()=>{var state=Borrow(false);var before=StateStore.Copy(state);var borrower=state.Boards[0];var item=borrower.RootItems.First(item=>item.MonitorLoanToken is not null);string target=item.Target;borrower.RootItems.Remove(item);DesktopPages.Forget(borrower,DesktopGridActions.ItemKey(item));borrower.RootItems.Add(new(){Name="replacement",Target=target});borrower.Grid!.Placements.Add(DesktopGridActions.ItemKey(new(){Target=target}),new(2,0,1,1));DesktopMonitorLayout.ReconcileMembership(before,state);Expect(state.MonitorLayout!.Loans.Count==1,"same path revived token");Expect(DesktopMonitorLayout.Reconcile(state,[p,s]).Returned==1&&borrower.RootItems.Any(item=>item.Target==target),"replacement returned as old instance");});
        Check("known-rename-updates-durable-loan-and-original-position",()=>{var state=Borrow(false);var loan=state.MonitorLayout!.Loans[0];string old=loan.Target,destination=Path.Combine(output,"renamed.txt");File.WriteAllText(destination,"owned rename evidence");var original=loan.Origin.Rect;DesktopFileChanges.Apply(state,new(Guid.NewGuid().ToString("N"),"rename",old,destination));Expect(loan.Target==destination,"known rename dropped loan");StateStore.Validate(state);Expect(DesktopMonitorLayout.Reconcile(state,[p,s]).Returned==2,"renamed return");var returned=state.Boards[1].RootItems.Single(item=>item.Target==destination);Expect(DesktopPages.Position(state.Boards[1],DesktopGridActions.ItemKey(returned))==original,"rename changed origin");});
        Check("removed-origin-page-keeps-borrowed-file-visible",()=>{var state=Borrow(false);state.Boards[1].Pages!.RemoveAll(page=>page.Id=="s1");state.Boards[1].ActivePageId="s0";var result=DesktopMonitorLayout.Reconcile(state,[p,s]);Expect(result.Returned==1&&result.Pending==1&&state.Boards[0].RootItems.Any(item=>item.Name=="second.txt"),"missing page hid file");StateStore.Validate(state);});
        Check("save-failure-does-not-publish-planned-state-or-paths",()=>{var state=Fixture(false);string before=Stamp(state);var next=StateStore.Copy(state);DesktopMonitorLayout.SetMode(next,[p],"windows");string blocker=Path.Combine(output,"blocked-parent");File.WriteAllText(blocker,"owned blocker");bool failed=false;try{new StateStore(Path.Combine(blocker,"child")).Save(next);}catch(IOException){failed=true;}Expect(failed&&Stamp(state)==before&&state.MonitorLayout is null,"save failure published plan");Expect(Paths(state).SequenceEqual(Paths(next)),"save failure changed target set");});
        Check("capacity-failure-rolls-back-complete-batch-and-mode",()=>{var state=Fixture(false);var primary=state.Boards[0];primary.RootItems.Clear();primary.Pages=Enumerable.Range(0,DesktopPages.MaximumPages).Select(index=>new DesktopPage{Id="full-"+index,Grid=new(){Columns=1,Rows=1,NativeInitialized=true,Bounded=true}}).ToList();primary.ActivePageId="full-0";foreach(var page in primary.Pages){var item=Item("full-"+page.Id);primary.RootItems.Add(item);page.Grid.Placements.Add(DesktopGridActions.ItemKey(item),new(0,0,1,1));}string before=Stamp(state);bool failed=false;try{DesktopMonitorLayout.SetMode(state,[p],"windows");}catch(LayoutEditException){failed=true;}Expect(failed&&Stamp(state)==before,"capacity partially changed source/mode");state.SchemaVersion=13;state.MonitorLayout=new(){Mode="windows"};before=Stamp(state);var result=DesktopMonitorLayout.Reconcile(state,[p]);Expect(result.Deferred&&!result.Changed&&Stamp(state)==before,"capacity reconcile did not defer atomically");});
        Check("unready-main-grid-defers-until-registration-retry",()=>{var state=Fixture(false);var target=state.Boards[0];var old=target.Grid!;target.Pages=null;target.ActivePageId=null;target.Paged=false;target.LegacyGrid=new(){Columns=8,Rows=6,NativeInitialized=false,Bounded=true,Placements=old.Placements};var result=DesktopMonitorLayout.SetMode(state,[p],"windows");Expect(result.Deferred&&result.Borrowed==0&&state.Boards[1].RootItems.Count==2,"unready grid fabricated positions");DesktopPages.Initialize(state,target,new(0,0,96,96,1,8,6),true);Expect(DesktopMonitorLayout.Reconcile(state,[p]).Borrowed==2,"ready retry failed");});
        Check("empty-topology-does-not-loan-every-display",()=>{var state=Borrow(false);string before=Stamp(state);var result=DesktopMonitorLayout.Reconcile(state,[]);Expect(result.Deferred&&!result.Changed&&Stamp(state)==before,"empty topology changed state");});
        Check("unrelated-global-revision-does-not-cancel-loans",()=>{var state=Borrow(false);var before=StateStore.Copy(state);state.Revision+=999;DesktopMonitorLayout.ReconcileMembership(before,state);Expect(state.MonitorLayout!.Loans.Count==2,"global revision cancelled loans");});
        Check("legacy-export-refuses-open-loans-and-keeps-old-rules-without-them",()=>{var state=Borrow(false);bool rejected=false;try{LayoutCompatibility.ExportV1(state);}catch(InvalidDataException){rejected=true;}Expect(rejected,"legacy export silently lost return anchors");DesktopMonitorLayout.SetMode(state,[p],"recovery");Expect(LayoutCompatibility.ExportV1(state).Contains("first.txt",StringComparison.Ordinal),"no-loan export regressed");});
        Check("active-temporary-page-is-kept-until-user-leaves-it",()=>{var state=BorrowOnTemporaryPage();var primary=state.Boards[0];string temporary=state.MonitorLayout!.TemporaryPages.Single().PageId;primary.ActivePageId=temporary;DesktopMonitorLayout.Reconcile(state,[p,s]);Expect(primary.Pages!.Any(page=>page.Id==temporary)&&primary.ActivePageId==temporary,"active page removed");primary.ActivePageId="p0";DesktopMonitorLayout.Reconcile(state,[p,s]);Expect(primary.Pages!.All(page=>page.Id!=temporary),"inactive empty temporary page leaked");});
        Check("user-content-promotes-temporary-page-without-repacking",()=>{var state=BorrowOnTemporaryPage();var primary=state.Boards[0];string temporary=state.MonitorLayout!.TemporaryPages.Single().PageId;var item=Item("new-user.txt");primary.RootItems.Add(item);primary.Pages!.Single(page=>page.Id==temporary).Grid.Placements.Add(DesktopGridActions.ItemKey(item),new(3,3,1,1));DesktopMonitorLayout.ReconcileMembership(state,state);Expect(state.MonitorLayout.TemporaryPages.Count==0,"user page not promoted");DesktopMonitorLayout.Reconcile(state,[p,s]);Expect(primary.Pages!.Any(page=>page.Id==temporary)&&DesktopPages.Position(primary,DesktopGridActions.ItemKey(item))==new GridRect(3,3,1,1),"promoted page removed");});
        Check("duplicate-token-rejected-before-membership-mutation",()=>{var state=Borrow(false);var token=state.MonitorLayout!.Loans[0].Token;state.Boards[0].RootItems.Single(item=>item.Name=="primary.txt").MonitorLoanToken=token;string before=Stamp(state);bool rejected=false;try{DesktopMonitorLayout.ReconcileMembership(state,state);}catch(LayoutEditException){rejected=true;}Expect(rejected&&Stamp(state)==before,"duplicate token partly modified state");});
        Check("nonpaged-primary-overflow-is-accessible-and-restores-original-flag",()=>{
            var state=Fixture(false);var primary=state.Boards[0];primary.Pages=[primary.Pages![0]];primary.Pages[0].Grid.Columns=primary.Pages[0].Grid.Rows=1;primary.Paged=false;
            var result=DesktopMonitorLayout.SetMode(state,[p],"windows");
            Expect(result.Borrowed==2&&primary.Paged&&primary.Pages.Count==3&&state.MonitorLayout!.UnpagedBoards.SequenceEqual(new[]{"p"}),"nonpaged overflow inaccessible");
            DesktopMonitorLayout.Reconcile(state,[p,s]);
            Expect(!primary.Paged&&primary.Pages.Count==1&&state.MonitorLayout!.UnpagedBoards.Count==0,"temporary paging flag not restored");
        });
        Check("4096-icons-use-bounded-page-scans-and-preserve-all-targets",()=>{
            var state=Fixture(false);var primary=state.Boards[0];var secondary=state.Boards[1];
            primary.RootItems.Clear();primary.Pages=[primary.Pages![0]];primary.Pages[0].Grid.Placements.Clear();
            secondary.RootItems.Clear();secondary.Pages=[new(){Id="s-large",Grid=new(){Columns=64,Rows=64,NativeInitialized=true,Bounded=true}}];secondary.ActivePageId="s-large";
            for(int index=0;index<4096;index++){var item=Item("large-"+index);secondary.RootItems.Add(item);secondary.Grid!.Placements.Add(DesktopGridActions.ItemKey(item),new(index%64,index/64,1,1));}
            string[] before=Paths(state);
            using var process=System.Diagnostics.Process.GetCurrentProcess();var cpu=process.TotalProcessorTime;var clock=System.Diagnostics.Stopwatch.StartNew();
            var borrow=DesktopMonitorLayout.SetMode(state,[p],"windows");double borrowMs=clock.Elapsed.TotalMilliseconds,borrowCpu=(process.TotalProcessorTime-cpu).TotalMilliseconds;
            Expect(borrow.Borrowed==4096&&primary.RootItems.Count==4096&&secondary.RootItems.Count==0&&state.MonitorLayout!.Loans.Count==4096,"large borrow count");
            Expect(Paths(state).SequenceEqual(before)&&primary.Pages!.Count<=DesktopPages.MaximumPages&&primary.ActivePageId=="p0","large borrow changed namespace/page");
            cpu=process.TotalProcessorTime;clock.Restart();var returned=DesktopMonitorLayout.Reconcile(state,[p,s]);double returnMs=clock.Elapsed.TotalMilliseconds,returnCpu=(process.TotalProcessorTime-cpu).TotalMilliseconds;
            Expect(returned.Returned==4096&&primary.RootItems.Count==0&&secondary.RootItems.Count==4096&&Paths(state).SequenceEqual(before),"large return lost instances");
            Expect(primary.Pages.Count==1&&state.MonitorLayout!.TemporaryPages.Count==0,"large temporary pages leaked");
            timings.Add(new{count=4096,borrowMs,borrowCpuMs=borrowCpu,returnMs,returnCpuMs=returnCpu,scope="Owned process CPU/elapsed sample; not live display, driver or desktop acceptance."});
        });
        Check("windows-defer-new-secondary-cannot-adopt-source-before-original-reconnect",()=>{
            var state=Fixture(false);DesktopMonitorLayout.SetMode(state,[p,s],"windows");var primary=state.Boards[0];var old=primary.Grid!;
            primary.Pages=null;primary.ActivePageId=null;primary.Paged=false;primary.LegacyGrid=new(){Columns=8,Rows=6,NativeInitialized=false,Bounded=true,Placements=old.Placements};
            string original=Stamp(state.Boards[1]);DesktopDisplayRecovery.Reconcile(state,[p]);
            var deferred=DesktopMonitorLayout.Reconcile(state,[p]);Expect(deferred.Deferred&&state.MonitorLayout!.Loans.Count==0,"defer control already borrowed");
            var different=c with{Primary=false};DesktopDisplayRecovery.Reconcile(state,[p,different]);
            Expect(state.Boards.Any(board=>board.Id=="s")&&state.Boards.Any(board=>board.Id=="c"),"deferred source was guessed into different secondary");
            Expect(Stamp(state.Boards.Single(board=>board.Id=="s"))==original,"deferred source anchors were packed");
            Expect(DesktopMonitorLayout.Reconcile(state,[p,different]).Deferred&&state.MonitorLayout!.Loans.Count==0,"unregistered primary acquired files");
            DesktopDisplayRecovery.Reconcile(state,[p,s,different]);DesktopMonitorLayout.Reconcile(state,[p,s,different]);
            Expect(Stamp(state.Boards.Single(board=>board.Id=="s"))==original&&state.Boards.Single(board=>board.Id=="c").RootItems.Count==0,"original reconnect did not retain exact distribution");
            StateStore.Validate(state);
        });
        Check("windows-existing-source-known-hardware-change-does-not-pack-before-loan",()=>{
            var state=Fixture(false);DesktopMonitorLayout.SetMode(state,[p,s],"windows");string original=Stamp(state.Boards[1]);
            DesktopDisplayRecovery.Reconcile(state,[p,s with{HardwareIdentity="replacement-before-loan"}]);
            Expect(state.MonitorLayout!.Loans.Count==0&&Stamp(state.Boards[1])==original,"existing unloaned source was packed on known hardware replacement");
            StateStore.Validate(state);
        });
        Check("windows-deferred-source-still-allows-unique-verified-hardware-rebind",()=>{
            var state=Fixture(false);DesktopMonitorLayout.SetMode(state,[p,s],"windows");var source=state.Boards[1];string anchors=Stamp(source.Pages);
            DesktopDisplayRecovery.Reconcile(state,[p]);var exact=s with{Id="verified-interface"};
            DesktopDisplayRecovery.Reconcile(state,[p,exact]);
            Expect(source.Id==exact.Id&&Stamp(source.Pages)==anchors&&source.RootItems.Count==2,"protected source blocked verified exact hardware rebind");
            Expect(DesktopMonitorLayout.Reconcile(state,[p,exact]).Returned==0&&state.MonitorLayout!.Loans.Count==0,"exact attached source was borrowed");
            StateStore.Validate(state);
        });
        Check("recovery-mode-keeps-legacy-one-to-one-replacement-and-pack",()=>{
            var state=Fixture(false);string oldPages=Stamp(state.Boards[1].Pages);DesktopDisplayRecovery.Reconcile(state,[p]);
            DesktopDisplayRecovery.Reconcile(state,[p,c with{Primary=false}]);
            Expect(state.Boards.All(board=>board.Id!="s")&&state.Boards.Any(board=>board.Id=="c"),"legacy replacement was changed");
            Expect(Stamp(state.Boards.Single(board=>board.Id=="c").Pages)!=oldPages,"legacy Pack was suppressed");
            StateStore.Validate(state);
        });
        Check("automatic-borrow-synchronizes-order-and-prunes-only-affected-browse-scopes",()=>{
            var state=Fixture();DesktopMonitorLayout.SetMode(state,[p,s],"windows");
            var memory=state.Displays!.Single(row=>row.Id=="s");memory.BrowseOrders=new(){[""]=memory.Order.AsEnumerable().Reverse().ToList(),["box"]=[DesktopGridActions.ItemKey(state.Boards[1].Boxes[0].Items[0])]};
            DesktopDisplayRecovery.Reconcile(state,[p]);var identities=Stamp(state.Displays.Select(row=>new{row.Id,row.Hardware,row.Label,row.Primary,row.Width,row.Height,row.Dpi,row.DisconnectedAt,row.Reordered}));
            var result=DesktopMonitorLayout.Reconcile(state,[p]);
            Expect(result.Borrowed==4&&state.Displays.All(row=>row.Order.SequenceEqual(DesktopDisplayRecovery.Order(state.Boards.Single(board=>board.Id==row.Id),row))),"borrow saved stale display member order");
            Expect(memory.BrowseOrders is null&&state.MonitorLayout!.Loans.Single(loan=>loan.ContentKey=="folder:box").FolderBrowseOrder?.Count==1,"borrow kept stale visible entries or lost the folder browse return receipt");
            Expect(identities==Stamp(state.Displays.Select(row=>new{row.Id,row.Hardware,row.Label,row.Primary,row.Width,row.Height,row.Dpi,row.DisconnectedAt,row.Reordered})),"order sync changed display identity or disconnection metadata");
            string once=Stamp(state);DesktopDisplayRecovery.Reconcile(state,[p]);var repeated=DesktopMonitorLayout.Reconcile(state,[p]);
            Expect(!repeated.Changed&&Stamp(state)==once,"repeated borrowed topology changed metadata");
        });
        Check("automatic-return-is-order-idempotent-on-the-next-identical-topology",()=>{
            var state=Borrow();DesktopDisplayRecovery.Reconcile(state,[p,s]);var result=DesktopMonitorLayout.Reconcile(state,[p,s]);
            Expect(result.Returned==2,"return did not run");string once=Stamp(state);
            DesktopDisplayRecovery.Reconcile(state,[p,s]);var repeated=DesktopMonitorLayout.Reconcile(state,[p,s]);
            Expect(!repeated.Changed&&Stamp(state)==once,"return requires a second topology save to repair display order");
            Expect(state.Displays!.All(row=>row.Order.SequenceEqual(DesktopDisplayRecovery.Order(state.Boards.Single(board=>board.Id==row.Id),row))),"returned member order incomplete");
        });
        Check("mode-rollback-synchronizes-offline-origin-order-in-the-same-transaction",()=>{
            var state=Borrow(false);var result=DesktopMonitorLayout.SetMode(state,[p],"recovery");
            Expect(result.Returned==2&&state.Displays!.All(row=>row.Order.SequenceEqual(DesktopDisplayRecovery.Order(state.Boards.Single(board=>board.Id==row.Id),row))),"mode rollback saved stale display member order");
            string once=Stamp(state);DesktopDisplayRecovery.Reconcile(state,[p]);DesktopMonitorLayout.Reconcile(state,[p]);
            Expect(Stamp(state)==once,"recovery topology requires a second order save");
        });
        (string Root,StateStore Store,LayoutState State) JournalFixture(string name)
        {
            string fixture=Path.Combine(output,name);Directory.CreateDirectory(fixture);var state=Fixture(false);
            foreach(var board in state.Boards)foreach(var item in board.RootItems)
            {
                string oldKey=DesktopGridActions.ItemKey(item);item.Target=Path.Combine(fixture,"desktop",item.Name);string newKey=DesktopGridActions.ItemKey(item);
                foreach(var placements in DesktopPages.Grids(board).Select(grid=>grid.Placements).Append(board.Unplaced))
                    if(placements.Remove(oldKey,out var rect))placements.Add(newKey,rect);
                Directory.CreateDirectory(Path.GetDirectoryName(item.Target)!);File.WriteAllText(item.Target,"Owned journal source "+item.Name);
            }
            DesktopDisplayRecovery.Reconcile(state,[p]);DesktopMonitorLayout.SetMode(state,[p],"windows");
            var store=new StateStore(Path.Combine(fixture,"state"));store.Save(state);return(fixture,store,state);
        }
        Check("finish-many-removes-completed-external-loan-before-durable-save-and-replay",()=>{
            var fixture=JournalFixture("finish-many");var state=fixture.State;var loans=state.MonitorLayout!.Loans.ToArray();
            var moved=DesktopFileChanges.PrepareExternalDrag(fixture.Root,loans[0].Target);var cancelled=DesktopFileChanges.PrepareExternalDrag(fixture.Root,loans[1].Target);
            string archive=Path.Combine(fixture.Root,"moved-original.txt");File.Move(moved.Source,archive);
            int cleanup=DesktopFileChanges.FinishMany(fixture.Root,fixture.Store,state,[moved.Id,cancelled.Id,moved.Id]);
            var loadedStore=new StateStore(fixture.Store.DirectoryPath);var loaded=loadedStore.Load();
            Expect(cleanup==0&&!loadedStore.ReadOnly&&loaded.MonitorLayout!.Loans.Count==1&&loaded.MonitorLayout.Loans[0].Token==loans[1].Token,"external journal did not durably clear only departed owner");
            Expect(File.Exists(archive)&&File.Exists(cancelled.Source)&&!File.Exists(Path.Combine(fixture.Root,"data","shell-changes",moved.Id+".json")),"external cleanup lost originals or kept completed journal");
            string once=Stamp(loaded);DesktopFileChanges.FinishMany(fixture.Root,loadedStore,loaded,[moved.Id,cancelled.Id]);
            Expect(Stamp(loaded)==once,"completed external journal replay changed revision");
            DesktopDisplayRecovery.Reconcile(loaded,[p,s]);Expect(DesktopMonitorLayout.Reconcile(loaded,[p,s]).Returned==1&&loaded.Boards.All(board=>board.RootItems.All(item=>item.Target!=moved.Source)),"removed external source revived on reconnect");
        });
        Check("recover-recycle-journal-clears-owner-before-save-and-does-not-revive",()=>{
            var fixture=JournalFixture("recover-recycle");var loan=fixture.State.MonitorLayout!.Loans[0];
            var intent=DesktopFileChanges.Prepare(fixture.Root,"recycle",loan.Target,null,null);
            string archive=Path.Combine(fixture.Root,"preserved-recycled-original.txt");File.Move(intent.Source,archive);
            var store=new StateStore(fixture.Store.DirectoryPath);var loaded=store.Load();DesktopFileChanges.Recover(fixture.Root,store,loaded);
            var reopenedStore=new StateStore(store.DirectoryPath);var reopened=reopenedStore.Load();
            Expect(!reopenedStore.ReadOnly&&reopened.MonitorLayout!.Loans.Count==1&&!reopened.MonitorLayout.Loans.Any(row=>row.Token==loan.Token),"recycle recovery did not save cleared loan");
            Expect(File.Exists(archive)&&!File.Exists(Path.Combine(fixture.Root,"data","shell-changes",intent.Id+".json")),"recycle recovery lost owned original or journal cleanup");
            string once=Stamp(reopened);DesktopFileChanges.Recover(fixture.Root,reopenedStore,reopened);Expect(Stamp(reopened)==once,"empty recovery replay changed revision");
            DesktopDisplayRecovery.Reconcile(reopened,[p,s]);Expect(DesktopMonitorLayout.Reconcile(reopened,[p,s]).Returned==1&&reopened.Boards.All(board=>board.RootItems.All(item=>item.Target!=intent.Source)),"recycle journal resurrected source");
        });
        Check("recover-known-rename-preserves-token-and-return-anchor-across-save",()=>{
            var fixture=JournalFixture("recover-rename");var loan=fixture.State.MonitorLayout!.Loans[0];string token=loan.Token;var anchor=loan.Origin.Rect;string? page=loan.Origin.PageId;
            var intent=DesktopFileChanges.Prepare(fixture.Root,"rename",loan.Target,null,"known-renamed.txt");File.Move(intent.Source,intent.Destination!);
            var store=new StateStore(fixture.Store.DirectoryPath);var state=store.Load();DesktopFileChanges.Recover(fixture.Root,store,state);
            var reopenedStore=new StateStore(store.DirectoryPath);var reopened=reopenedStore.Load();
            Expect(!reopenedStore.ReadOnly&&reopened.MonitorLayout!.Loans.Single(row=>row.Token==token).Target==intent.Destination,"rename journal lost durable token");
            DesktopDisplayRecovery.Reconcile(reopened,[p,s]);Expect(DesktopMonitorLayout.Reconcile(reopened,[p,s]).Returned==2,"renamed loan did not return");
            var returned=reopened.Boards.Single(board=>board.Id=="s");string key=DesktopGridActions.ItemKey(new(){Target=intent.Destination!});
            Expect(returned.Pages!.Single(value=>value.Id==page).Grid.Placements[key]==anchor&&File.Exists(intent.Destination),"renamed original path or origin anchor lost");
        });
        Check("cancelled-external-journal-keeps-file-loans-layout-and-disk-unchanged",()=>{
            var fixture=JournalFixture("cancelled-external");var state=fixture.State;
            var intent=DesktopFileChanges.PrepareExternalDrag(fixture.Root,state.MonitorLayout!.Loans[0].Target);
            string before=Stamp(state),disk=File.ReadAllText(fixture.Store.FilePath);DesktopFileChanges.FinishMany(fixture.Root,fixture.Store,state,[intent.Id]);
            Expect(Stamp(state)==before&&File.ReadAllText(fixture.Store.FilePath)==disk&&File.Exists(intent.Source)&&state.MonitorLayout.Loans.Count==2,"cancelled external drop changed file or ownership");
            Expect(!File.Exists(Path.Combine(fixture.Root,"data","shell-changes",intent.Id+".json")),"cancelled external journal not closed");
        });
        Check("failed-journal-save-retains-intent-and-original-disk-for-safe-recovery",()=>{
            var fixture=JournalFixture("failed-journal-save");var state=fixture.State;var intent=DesktopFileChanges.PrepareExternalDrag(fixture.Root,state.MonitorLayout!.Loans[0].Target);
            string archive=Path.Combine(fixture.Root,"preserved-moved-original.txt");File.Move(intent.Source,archive);string before=File.ReadAllText(fixture.Store.FilePath);
            string blocker=Path.Combine(fixture.Root,"blocked-store");File.WriteAllText(blocker,"Owned blocker");bool failed=false;
            try{DesktopFileChanges.FinishMany(fixture.Root,new StateStore(Path.Combine(blocker,"child")),state,[intent.Id]);}catch(IOException){failed=true;}
            Expect(failed&&File.ReadAllText(fixture.Store.FilePath)==before&&File.Exists(Path.Combine(fixture.Root,"data","shell-changes",intent.Id+".json"))&&File.Exists(archive),"failed save removed journal or changed committed disk");
            var store=new StateStore(fixture.Store.DirectoryPath);var loaded=store.Load();DesktopFileChanges.Recover(fixture.Root,store,loaded);
            Expect(loaded.MonitorLayout!.Loans.Count==1&&!new StateStore(store.DirectoryPath).Load().Boards.SelectMany(board=>board.RootItems).Any(item=>item.Target==intent.Source),"retry failed to settle completed operation");
        });
        LayoutState SingleOverflow(bool originallyPaged=false)
        {
            var state=Fixture(false);var primary=state.Boards[0];var secondary=state.Boards[1];
            var removed=secondary.RootItems[1];secondary.RootItems.Remove(removed);DesktopPages.Forget(secondary,DesktopGridActions.ItemKey(removed));
            primary.Pages=[primary.Pages![0]];primary.Pages[0].Grid.Columns=primary.Pages[0].Grid.Rows=1;primary.Paged=originallyPaged;
            Expect(DesktopMonitorLayout.SetMode(state,[p],"windows").Borrowed==1&&primary.Paged&&primary.Pages.Count==2,"single overflow setup");
            return state;
        }
        foreach(bool automatic in new[]{false,true})Check("root-group-"+(automatic?"auto":"explicit")+"-installs-cleaned-nonpaged-overflow-flags-and-reconnects",()=>{
            var state=SingleOverflow();var primary=state.Boards[0];AddThird(state);var loan=state.MonitorLayout!.Loans.Single();string sourcePage=loan.Borrower.PageId!,key=DesktopGridActions.ItemKey(new(){Target=loan.Target});
            string originalPage=loan.Origin.PageId!;var originalRect=loan.Origin.Rect;var main=primary.RootItems.Single(item=>item.MonitorLoanToken is null);string mainKey=DesktopGridActions.ItemKey(main);
            DesktopRootGroupOperations.MoveAuto(state,"p","p0","c","c0",[mainKey],mainKey);
            if(automatic)DesktopRootGroupOperations.MoveAuto(state,"p",sourcePage,"p","p0",[key],key);
            else DesktopRootGroupOperations.Move(state,"p",sourcePage,"p","p0",[key],key,0,0);
            Expect(primary.Pages!.Count==1&&state.MonitorLayout!.TemporaryPages.Count==0&&state.MonitorLayout.UnpagedBoards.Count==0,"root-group cleanup did not finish");
            Expect(!primary.Paged&&primary.ActivePageId=="p0"&&state.MonitorLayout.Loans.Single().Borrower.PageId=="p0","root-group install lost candidate paging flags");
            var store=new StateStore(Path.Combine(output,"root-group-flags-"+automatic));store.Save(state);var reopened=store.Load();DesktopDisplayRecovery.Reconcile(reopened,[p,s,c with{Primary=false}]);
            Expect(DesktopMonitorLayout.Reconcile(reopened,[p,s,c with{Primary=false}]).Returned==1&&!reopened.Boards.Single(board=>board.Id=="p").Paged,"reconnect persisted temporary paging");
            Expect(reopened.Boards.Single(board=>board.Id=="s").Pages!.Single(page=>page.Id==originalPage).Grid.Placements[key]==originalRect,"root-group local move changed origin anchor");
        });
        Check("root-group-cross-board-installs-source-paging-restoration-with-settled-loan",()=>{
            var state=SingleOverflow();var primary=state.Boards[0];var third=AddThird(state);var loan=state.MonitorLayout!.Loans.Single();string key=DesktopGridActions.ItemKey(new(){Target=loan.Target}),target=loan.Target;
            DesktopRootGroupOperations.MoveAuto(state,"p",loan.Borrower.PageId,"c","c0",[key],key);
            Expect(primary.Pages!.Count==1&&!primary.Paged&&primary.ActivePageId=="p0"&&state.MonitorLayout!.UnpagedBoards.Count==0&&state.MonitorLayout.Loans.Count==0,"cross-board install did not restore source paging");
            DesktopDisplayRecovery.Reconcile(state,[p,s,c with{Primary=false}]);Expect(DesktopMonitorLayout.Reconcile(state,[p,s,c with{Primary=false}]).Returned==0&&third.RootItems.Single().Target==target&&third.RootItems[0].MonitorLoanToken is null,"explicit new owner was reclaimed after reconnect");
        });
        Check("root-group-preserves-original-paged-preference-after-overflow-cleanup",()=>{
            var state=SingleOverflow(true);var primary=state.Boards[0];AddThird(state);var loan=state.MonitorLayout!.Loans.Single();string key=DesktopGridActions.ItemKey(new(){Target=loan.Target});
            DesktopRootGroupOperations.MoveAuto(state,"p",loan.Borrower.PageId,"c","c0",[key],key);
            Expect(primary.Paged&&primary.Pages!.Count==1&&primary.ActivePageId=="p0"&&state.MonitorLayout!.UnpagedBoards.Count==0,"user paging preference was cleared");
            StateStore.Validate(state);
        });
        Check("r3-all-content-temporarily-moves-and-offline-container-vanishes",()=>{
            var state=Fixture();var original=StateStore.Copy(state);string boxes=Stamp(state.Boards[1].Boxes),cards=Stamp(state.Boards[1].Cards);
            string anchors=Stamp(state.Boards[1].Pages);var paths=Paths(state);DesktopMonitorLayout.SetMode(state,[p,s],"windows");
            DesktopDisplayRecovery.Reconcile(state,[p]);var result=DesktopMonitorLayout.Reconcile(state,[p]);
            Expect(result.Borrowed==4&&result.Pending==4&&state.SchemaVersion==15,"files/folder/card were not borrowed together");
            Expect(!DesktopDisplayRecovery.Offline(state,[p]).Any()&&state.Boards[1].Boxes.Count==0&&!DesktopCards.Items(state.Boards[1]).Any(),"empty source still exposes a secondary folder");
            Expect(boxes==Stamp(state.Boards[0].Boxes)&&cards==Stamp(state.Boards[0].Cards)&&Paths(state).SequenceEqual(paths),"folder content/card settings/file identity changed");
            Expect(state.MonitorLayout!.Loans.Count(loan=>loan.ContentKey is not null)==2&&state.MonitorLayout.Loans.Where(loan=>loan.ContentKey is not null).All(loan=>loan.Origin.Rect.W==2&&loan.Origin.Rect.H==2),"variable rectangle return receipt missing");
            DesktopDisplayRecovery.Reconcile(state,[p,s]);Expect(DesktopMonitorLayout.Reconcile(state,[p,s]).Returned==4,"not all content returned");
            Expect(boxes==Stamp(state.Boards[1].Boxes)&&cards==Stamp(state.Boards[1].Cards)&&anchors==Stamp(state.Boards[1].Pages)&&!DesktopMonitorLayout.HasOpenLoans(state),"original pages/rectangles/settings not restored");StateStore.Validate(state);
        });
        Check("r3-overflow-uses-pages-preserves-active-and-notifies-once",()=>{
            var state=Fixture();var target=state.Boards[0];target.Pages=[target.Pages![0]];target.Paged=false;target.Grid!.Columns=target.Grid.Rows=2;
            var result=DesktopMonitorLayout.SetMode(state,[p],"windows");
            Expect(result.Borrowed==4&&result.Overflow==2&&target.Paged&&target.Pages.Count==3&&target.ActivePageId=="p0","mixed-size overflow not placed on accessible next pages");
            Expect(result.Status.Contains("2 项已放到后续页面",StringComparison.Ordinal)&&state.MonitorLayout!.TemporaryPages.Count==2,"overflow notice lacks page explanation");
            var repeat=DesktopMonitorLayout.Reconcile(state,[p]);Expect(!repeat.Changed&&repeat.Borrowed==0&&repeat.Overflow==0,"repeat snapshot can repeat overflow notice");
            DesktopMonitorLayout.Reconcile(state,[p,s]);Expect(target.Pages.Count==1&&!target.Paged&&target.ActivePageId=="p0","temporary pages/paging preference leaked");StateStore.Validate(state);
        });
        Check("r3-existing-recovery-and-windows-mode-keep-their-persisted-intent",()=>{
            foreach(string mode in new[]{"recovery","windows"}){
                var state=Fixture();state.SchemaVersion=13;state.MonitorLayout=new(){Mode=mode};string persisted=Stamp(state);state=JsonSerializer.Deserialize<LayoutState>(persisted,StateStore.Json)!;
                DesktopDisplayRecovery.Reconcile(state,[p]);var result=DesktopMonitorLayout.Reconcile(state,[p]);
                Expect(DesktopMonitorLayout.Mode(state)==mode&&result.Borrowed==(mode=="windows"?4:0),"old mode meaning inverted");
            }
        });
        Check("r3-schema15-backup-and-restart-keep-all-return-records",()=>{
            var store=new StateStore(Path.Combine(output,"content-migration"));var state=Fixture();store.Save(state);string old=File.ReadAllText(store.FilePath);
            DesktopMonitorLayout.SetMode(state,[p],"windows");store.Save(state);var copies=Directory.GetFiles(store.DirectoryPath,"*.before-monitor-content-v15-*.json");
            Expect(copies.Length==1&&File.ReadAllText(copies[0])==old,"schema15 migration did not preserve prior exact layout");
            var fresh=new StateStore(store.DirectoryPath);var loaded=fresh.Load();Expect(!fresh.ReadOnly&&Stamp(state)==Stamp(loaded)&&loaded.SchemaVersion==15,"schema15 restart lost content loans");
            DesktopDisplayRecovery.Reconcile(loaded,[p,s]);Expect(DesktopMonitorLayout.Reconcile(loaded,[p,s]).Returned==4,"persisted mixed content not returned");store.Save(loaded);
            Expect(Directory.GetFiles(store.DirectoryPath,"*.before-monitor-content-v15-*.json").Length==1,"schema15 backup repeated");
        });
        Check("r3-folder-offline-browse-order-restores-with-its-contents",()=>{
            var state=Fixture();var source=state.Boards[1];var box=source.Boxes.Single();var extra=Item("another-member.txt");box.Items.Add(extra);
            string[] order=[DesktopGridActions.ItemKey(extra),DesktopGridActions.ItemKey(box.Items[0])];state.Displays!.Single(row=>row.Id=="s").BrowseOrders=new(){[box.Id]=order.ToList()};
            DesktopMonitorLayout.SetMode(state,[p],"windows");Expect(state.Boards[0].Boxes.Single().Items.Count==2,"folder members changed");
            DesktopMonitorLayout.Reconcile(state,[p,s]);var memory=state.Displays.Single(row=>row.Id=="s");Expect(DesktopDisplayRecovery.BrowseOrder(source,memory,box.Id).SequenceEqual(order),"folder browse order lost during temporary move");
        });
        foreach(string kind in new[]{"folder","card"})Check("r3-explicit-"+kind+"-cross-screen-move-settles-only-its-loan",()=>{
            var state=Borrow(true);var third=AddThird(state);var loan=state.MonitorLayout!.Loans.Single(row=>row.ContentKey?.StartsWith(kind+":",StringComparison.Ordinal)==true);string key=loan.ContentKey!;
            DesktopRootGroupOperations.MoveAuto(state,"p",loan.Borrower.PageId,"c","c0",[key],key);
            Expect(state.MonitorLayout.Loans.Count==3&&!state.MonitorLayout.Loans.Any(row=>row.Token==loan.Token),"explicit content transfer retained stale return authority");
            Expect(DesktopMonitorLayout.Reconcile(state,[p,s,c with{Primary=false}]).Returned==3&&DesktopGridActions.Expected(third).ContainsKey(key),"reconnect reclaimed deliberate new owner");StateStore.Validate(state);
        });
        foreach(string kind in new[]{"folder","card"})Check("r3-deleted-"+kind+"-never-resurrects-on-reconnect",()=>{
            var state=Borrow(true);var before=StateStore.Copy(state);var target=state.Boards[0];var loan=state.MonitorLayout!.Loans.Single(row=>row.ContentKey?.StartsWith(kind+":",StringComparison.Ordinal)==true);string key=loan.ContentKey!;
            if(kind=="folder")target.Boxes.Clear();else target.Cards!.Clear();DesktopPages.Forget(target,key);DesktopMonitorLayout.ReconcileMembership(before,state);
            Expect(state.MonitorLayout.Loans.Count==3,"deleted content retained return authority");Expect(DesktopMonitorLayout.Reconcile(state,[p,s]).Returned==3&&!state.Boards.Any(board=>DesktopGridActions.Expected(board).ContainsKey(key)),"deleted object resurrected");StateStore.Validate(state);
        });
        Check("r3-resized-content-keeps-new-size-and-waits-for-compatible-origin",()=>{
            var state=Borrow(true);var target=state.Boards[0];var loan=state.MonitorLayout!.Loans.Single(row=>row.ContentKey?.StartsWith("card:",StringComparison.Ordinal)==true);var before=StateStore.Copy(state);
            var card=target.Cards!.Single();card.Columns=4;target.Pages!.Single(page=>page.Id==loan.Borrower.PageId).Grid.Placements[loan.ContentKey!]=new(3,3,4,2);DesktopMonitorLayout.ReconcileMembership(before,state);
            var result=DesktopMonitorLayout.Reconcile(state,[p,s]);Expect(result.Returned==3&&result.Pending==1&&state.Boards[0].Cards!.Single().Columns==4,"changed size was silently reset or returned into wrong rectangle");StateStore.Validate(state);
        });
        Check("r3-oversize-and-type-count-limits-fail-as-one-transaction",()=>{
            var state=Fixture();state.Boards[0].Grid!.Columns=1;string before=Stamp(state);bool refused=false;
            try{DesktopMonitorLayout.SetMode(state,[p],"windows");}catch(LayoutEditException){refused=true;}
            Expect(refused&&before==Stamp(state),"oversize partial transfer or resize");
            state=Fixture();var primary=state.Boards[0];primary.Grid!.Columns=128;primary.Grid.Rows=128;
            primary.Cards=[];for(int n=0;n<64;n++){var card=new DesktopCard{Id=Guid.NewGuid().ToString("N"),Type="system.clock",Columns=2,Rows=2};primary.Cards.Add(card);primary.Grid.Placements.Add(DesktopCards.Key(card),new(n*2,3,2,2));}
            before=Stamp(state);refused=false;try{DesktopMonitorLayout.SetMode(state,[p],"windows");}catch(LayoutEditException){refused=true;}
            Expect(refused&&before==Stamp(state),"per-board cardinality partially moved layout");
        });
        foreach(bool shortcut in new[]{false,true})Check("r3-windows-"+(shortcut?"shortcut":"physical")+"-folder-keeps-source-and-direct-members",()=>{
            var state=Fixture();var box=state.Boards[1].Boxes.Single();string directory=Path.Combine(output,"owned-expanded-"+shortcut);Directory.CreateDirectory(directory);
            string child=Path.Combine(directory,"owned.txt");File.WriteAllText(child,"owned direct member");box.SourceDirectory=directory;box.Items=[new(){Name="owned.txt",Target=child}];
            if(shortcut)box.SourceShortcut=new(){Name="owned.lnk",Target=Path.Combine(output,"owned-link.lnk")};
            string old=Stamp(box);DesktopMonitorLayout.SetMode(state,[p],"windows");Expect(Stamp(state.Boards[0].Boxes.Single())==old&&File.ReadAllText(child)=="owned direct member","expanded origin or members changed");
            StateStore.Validate(state);DesktopMonitorLayout.Reconcile(state,[p,s]);Expect(Stamp(state.Boards[1].Boxes.Single())==old&&File.ReadAllText(child)=="owned direct member","expanded folder failed to return intact");StateStore.Validate(state);
        });
        Check("r3-mixed-content-rebind-and-dpi-change-preserve-original-anchors",()=>{
            var state=Fixture();string original=Stamp(state.Boards[1].Pages);DesktopMonitorLayout.SetMode(state,[p],"windows");
            var changed=s with{Id="new-mixed-interface",Dpi=192,Width=500,Height=400};DesktopDisplayRecovery.Reconcile(state,[p,changed]);
            Expect(state.MonitorLayout!.Loans.All(loan=>loan.OriginBoardId==changed.Id),"typed loan did not follow verified hardware rebind");
            Expect(DesktopMonitorLayout.Reconcile(state,[p,changed]).Returned==4&&Stamp(state.Boards.Single(board=>board.Id==changed.Id).Pages)==original,"DPI/connector change replaced mixed content anchors");StateStore.Validate(state);
        });
        Check("r3-unplaced-card-returns-as-unplaced-without-resizing",()=>{
            var state=Fixture();var source=state.Boards[1];string key=DesktopCards.Key(source.Cards!.Single());DesktopPages.Forget(source,key);source.Unplaced.Add(key,new(8,6,2,2));StateStore.Validate(state);
            DesktopMonitorLayout.SetMode(state,[p],"windows");Expect(state.MonitorLayout!.Loans.Single(loan=>loan.ContentKey==key).Origin.Unplaced,"unplaced origin flag lost");
            Expect(DesktopMonitorLayout.Reconcile(state,[p,s]).Returned==4&&source.Unplaced[key]==new GridRect(8,6,2,2),"unplaced card was silently resized/repacked");StateStore.Validate(state);
        });
        Check("r3-switching-to-secondary-folder-returns-all-types-while-offline",()=>{
            var state=Fixture();string original=Stamp(state.Boards[1]);DesktopMonitorLayout.SetMode(state,[p],"windows");
            var result=DesktopMonitorLayout.SetMode(state,[p],"recovery");Expect(result.Returned==4&&DesktopMonitorLayout.Mode(state)=="recovery"&&
                Stamp(state.Boards[1])==original&&DesktopDisplayRecovery.Offline(state,[p]).Single().Id=="s","enabling the secondary folder failed to return every type");StateStore.Validate(state);
        });
        foreach(bool hasFollowingPage in new[]{false,true})Check("r3-overflow-after-third-page-"+(hasFollowingPage?"uses-existing-next":"appends-next")+"-never-backfills-earlier-pages",()=>{
            var state=Fixture(false);var target=state.Boards[0];var first=target.Pages![0];first.Grid.Columns=first.Grid.Rows=2;
            var second=new DesktopPage{Id="earlier-empty",Grid=new(){Columns=2,Rows=2,NativeInitialized=true,Bounded=true}};
            var third=new DesktopPage{Id="active-third",Grid=new(){Columns=2,Rows=2,NativeInitialized=true,Bounded=true}};
            target.Pages=[first,second,third];target.ActivePageId=third.Id;
            for(int y=0;y<2;y++)for(int x=0;x<2;x++){var item=Item("third-filler-"+x+"-"+y);target.RootItems.Add(item);third.Grid.Placements.Add(DesktopGridActions.ItemKey(item),new(x,y,1,1));}
            if(hasFollowingPage)target.Pages.Add(new(){Id="existing-next",Grid=new(){Columns=2,Rows=2,NativeInitialized=true,Bounded=true}});
            string earlier=Stamp(target.Pages.Take(2));var result=DesktopMonitorLayout.SetMode(state,[p],"windows");
            Expect(result.Borrowed==2&&result.Overflow==2&&target.Pages.Count==4&&target.ActivePageId==third.Id,"overflow did not follow active page");
            Expect(Stamp(target.Pages.Take(2))==earlier&&state.MonitorLayout!.Loans.All(loan=>loan.Borrower.PageId==target.Pages[3].Id),"earlier empty page was backfilled");
            Expect(state.MonitorLayout.TemporaryPages.Count==(hasFollowingPage?0:1)&&result.Status.Contains("后续页面",StringComparison.Ordinal),"next page ownership or notice mismatch");
            DesktopMonitorLayout.Reconcile(state,[p,s]);Expect(target.Pages.Count==(hasFollowingPage?4:3)&&Stamp(target.Pages.Take(2))==earlier,"return removed a user page or changed earlier pages");StateStore.Validate(state);
        });
        return new{allPass,assertions,cases=checks.Count,checks,timings,fixture=output,scope="Pure layout transactions and owned serialization files only; no Shell file operations, Explorer, HWND, display changes or desktop acceptance."};
    }
}
