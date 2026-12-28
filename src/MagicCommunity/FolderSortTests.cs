using System.IO;
using System.Text.Json;
namespace MagicCommunity;
internal static class FolderSortTests
{
    internal static void Run(string root,string fixture,Action<string,Action> check,Action<bool,string> expect)
    {
        var directory=Path.Combine(fixture,"folder-sort");Directory.CreateDirectory(directory);
        DesktopItem Item(string name,bool folder=false)=>new(){Name=name,Target=Path.Combine(directory,name),IsFolder=folder};
        Box Box()=>new(){Id="sort-owned",Name="排序测试",Items=[Item("file10.txt"),Item("file2.txt"),Item("missing.txt"),Item("folder20",true),Item("folder3",true)]};
        var empty=new Dictionary<string,DesktopSort.Properties>(StringComparer.OrdinalIgnoreCase);
        check("folder-sort-natural-name-keeps-desktop-source-and-folders-first",()=>{
            var box=Box();string before=FolderSort.Stamp(box);var sorted=FolderSort.Arrange(box,"name",false,"none",empty);
            expect(sorted.Items.Select(i=>i.Name).SequenceEqual(new[]{"folder3","folder20","file2.txt","file10.txt","missing.txt"}),"Natural name or folder precedence changed");
            expect(before==FolderSort.Stamp(box)&&sorted.Id==box.Id&&sorted.Columns==box.Columns,"Source box or desktop geometry was mutated");
            var desc=FolderSort.Arrange(box,"name",true,"none",empty);expect(desc.Items[0].Name=="folder20"&&desc.Items[2].Name=="missing.txt","Descending moved folders behind files");
        });
        check("folder-sort-metadata-unknown-last-and-name-ties",()=>{
            foreach(string mode in new[]{"size","modified","type"})foreach(bool desc in new[]{false,true}){
                var box=Box();var properties=box.Items.Take(2).Select(i=>new DesktopSort.Properties(i.Target,7,7,"文本")).ToDictionary(p=>p.Target);
                var sorted=FolderSort.Arrange(box,mode,desc,"none",properties);expect(sorted.Items.Take(2).All(i=>i.IsFolder)&&sorted.Items.Skip(2).Select(i=>i.Name).SequenceEqual(new[]{"file2.txt","file10.txt","missing.txt"}),"Unknown values/ties changed in "+mode);
            }
        });
        check("folder-grouping-real-metadata-contiguous-ranges-and-custom-freeze",()=>{
            var box=Box();var properties=box.Items.ToDictionary(i=>i.Target,i=>new DesktopSort.Properties(i.Target,1,null,i.IsFolder?"文件夹":i.Name=="missing.txt"?"未知类型":"文本文档"));
            var grouped=FolderSort.Arrange(box,"name",false,"type",properties);var view=FolderSort.Project(grouped);int start=0;
            foreach(var g in view.Groups){expect(g.Start==start&&g.Count>0,"Group range is not contiguous");start+=g.Count;}
            expect(start==box.Items.Count&&view.Items.Select(DesktopGridActions.ItemKey).Distinct().Count()==box.Items.Count,"Grouping dropped or duplicated files");
            var manual=FolderSort.Arrange(grouped,"custom",false,"none",empty);expect(manual.Items.Select(i=>i.Target).SequenceEqual(view.Items.Select(i=>i.Target))&&manual.SortSettings!.Groups.Count==0,"Manual restored an obsolete order instead of freezing visible order");
            var removed=grouped.Items[0];grouped.Items.RemoveAt(0);var added=Item("added.txt");grouped.Items.Add(added);var updated=FolderSort.Project(grouped);
            expect(updated.Items.Length==box.Items.Count&&!updated.Items.Any(i=>i.Target==removed.Target)&&updated.Items[^1].Target==added.Target&&updated.Groups[^1].Key=="other","Membership edits produced stale or missing group rows");
        });
        check("folder-date-groups-use-local-calendar-and-put-unknown-last",()=>{
            var box=new Box{Items=Enumerable.Range(0,5).Select(i=>Item("date"+i)).ToList()};var local=new DateTime(2026,11,30,12,0,0,DateTimeKind.Local);
            var times=new long?[]{local.ToUniversalTime().Ticks,local.AddDays(-1).ToUniversalTime().Ticks,local.AddDays(-10).ToUniversalTime().Ticks,local.AddDays(1).ToUniversalTime().Ticks,null};
            var metadata=box.Items.Select((item,i)=>new DesktopSort.Properties(item.Target,null,times[i],null)).ToDictionary(p=>p.Target);
            var sorted=FolderSort.Arrange(box,"modified",true,"modified",metadata,local);expect(FolderSort.Project(sorted).Groups.Select(g=>g.Key).SequenceEqual(new[]{"date:future","date:today","date:yesterday","date:earlier","date:unknown"}),"Local date grouping is inconsistent");
            var asc=FolderSort.Arrange(box,"modified",false,"modified",metadata,local);expect(FolderSort.Project(asc).Groups[0].Key=="date:earlier"&&FolderSort.Project(asc).Groups[^1].Key=="date:unknown","Date ascending did not reverse dated groups");
        });
        check("folder-manual-drag-reuses-visible-order-without-moving-parent",()=>{
            var box=FolderSort.Arrange(Box(),"name",false,"type",empty);var board=new Board{Id="owned",Boxes=[box]};string anchor=DesktopGridActions.ItemKey(box.Items[^1]),target=DesktopGridActions.ItemKey(box.Items[0]);
            DesktopFolderOrder.Reorder(board,box.Id,[anchor],anchor,target,0);
            expect(box.SortSettings!.Mode=="custom"&&box.SortSettings.GroupBy=="none"&&box.SortSettings.Groups.Count==0&&DesktopGridActions.ItemKey(box.Items[0])==anchor,"Drag did not switch to true manual order");
        });
        check("folder-apply-rejects-stale-metadata-and-preserves-unrelated-state",()=>{
            var box=Box();var other=new Box{Id="other"};var state=new LayoutState{Boards=[new(){Id="board",Boxes=[box,other]}]};var sorted=FolderSort.Arrange(box,"name",false,"none",empty);string before=JsonSerializer.Serialize(state,StateStore.Json);
            box.Name="renamed";try{FolderSort.Apply(state,"board",Box(),sorted);throw new Exception("stale accepted");}catch(LayoutEditException){}expect(box.Name=="renamed"&&state.SchemaVersion==4,"Stale result wrote layout/version");box.Name="排序测试";
            FolderSort.Apply(state,"board",box,sorted);expect(ReferenceEquals(other,state.Boards[0].Boxes[1])&&state.SchemaVersion==FolderSort.LayoutVersion&&state.Boards[0].Boxes[0].Items[0].Name=="folder3","Apply replaced unrelated content");
            sorted.Items.Clear();expect(state.Boards[0].Boxes[0].Items.Count==5,"Applied box aliases asynchronous result");
        });
        check("folder-sort-persistence-schema-and-invalid-settings",()=>{
            var state=new LayoutState{SchemaVersion=FolderSort.LayoutVersion,Boards=[new(){Id="sort-board",Boxes=[FolderSort.Arrange(Box(),"type",true,"type",empty)]}]};var store=new StateStore(Path.Combine(directory,"state"));store.Save(state);var read=store.Load();expect(!store.ReadOnly&&FolderSort.Stamp(read.Boards[0].Boxes[0])==FolderSort.Stamp(state.Boards[0].Boxes[0]),"Sort/group state did not persist");
            state.SchemaVersion=11;try{StateStore.Validate(state);throw new Exception("legacy schema accepted new settings");}catch(InvalidDataException){}state.SchemaVersion=12;
            var settings=state.Boards[0].Boxes[0].SortSettings!;settings.Groups.Add(new(){Key="bad",Label="bad",Items=["item:duplicate","item:duplicate"]});try{StateStore.Validate(state);throw new Exception("duplicate group accepted");}catch(InvalidDataException){}
        });
        check("folder-sort-owned-shell-worker-all-fields-no-folder-recursion",()=>{
            var box=new Box{Items=[Item("worker.txt"),Item("worker-folder",true)]};File.WriteAllBytes(box.Items[0].Target,[1,2,3,4,5]);Directory.CreateDirectory(box.Items[1].Target);File.WriteAllBytes(Path.Combine(box.Items[1].Target,"unscanned.bin"),new byte[8192]);
            var metadata=FolderSort.Metadata(root,box,"size","type",CancellationToken.None).GetAwaiter().GetResult();expect(metadata.Count==2&&metadata[box.Items[0].Target] is {Size:5,Modified:null,Type:not null}&&metadata[box.Items[1].Target] is {Size:null,Modified:null,Type:not null},"Owned worker read wrong/unrequested metadata");
            var dates=FolderSort.Metadata(root,box,"modified","none",CancellationToken.None).GetAwaiter().GetResult();expect(dates.Values.All(p=>p.Modified>0&&p.Size is null&&p.Type is null),"Date-only sort loaded unrelated fields");
            expect(FolderSort.Metadata("invalid-unused-root",box,"name","none",CancellationToken.None).GetAwaiter().GetResult().Count==0,"Name sort unexpectedly starts a Shell worker");
            using var cancelled=new CancellationTokenSource();cancelled.Cancel();try{FolderSort.Metadata(root,box,"type","none",cancelled.Token).GetAwaiter().GetResult();throw new Exception("cancel ignored");}catch(OperationCanceledException){}
        });
        check("folder-sort-maximum-members-are-bounded-and-exact",()=>{
            var box=new Box{Items=Enumerable.Range(0,2000).Select(i=>Item("file"+i+".txt")).Reverse().ToList()};var sorted=FolderSort.Arrange(box,"name",false,"type",empty);sorted.SortSettings!.Validate();var view=FolderSort.Project(sorted);expect(view.Items.Length==2000&&view.Groups.Sum(g=>g.Count)==2000&&view.Items[0].Name=="file0.txt","Maximum folder lost/duplicated/misordered members");
        });
    }
}
