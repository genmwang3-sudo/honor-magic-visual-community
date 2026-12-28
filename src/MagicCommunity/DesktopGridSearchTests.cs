using System.IO;
using System.Text.Json;
namespace MagicCommunity;

internal static class DesktopGridSearchTests
{
    internal static void Run(string root,Action<string,Action> check)
    {
        void Expect(bool value,string why){if(!value)throw new InvalidDataException(why);}
        check("sparse-search-matches-brute-force-1200-irregular-groups",()=>{
            var random=new Random(141204);
            for(int iteration=0;iteration<1200;iteration++){
                int columns=random.Next(1,10),rows=random.Next(1,9),x=random.Next(-4,columns+4),y=random.Next(-4,rows+4);
                var selected=Enumerable.Range(0,9).Where(_=>random.Next(3)==0).Select(i=>new GridRect(i%3,i/3,1,1)).ToArray();
                if(selected.Length==0)selected=[new(0,0,1,1)];var anchor=selected[random.Next(selected.Length)];
                var members=selected.Select(m=>m with{X=m.X-anchor.X,Y=m.Y-anchor.Y}).ToArray();
                var occupied=Enumerable.Range(0,random.Next(12)).Select(_=>new GridRect(random.Next(columns),random.Next(rows),random.Next(1,4),random.Next(1,4))).ToArray();
                bool Fits(int ax,int ay)=>members.All(m=>{var p=m with{X=ax+m.X,Y=ay+m.Y};return p.X>=0&&p.Y>=0&&p.X+p.W<=columns&&p.Y+p.H<=rows&&occupied.All(o=>!UnifiedDesktopGrid.Overlap(p,o));});
                var points=(from py in Enumerable.Range(0,rows) from px in Enumerable.Range(0,columns) where Fits(px,py) select(X:px,Y:py)).ToArray();
                (int X,int Y)? first=points.Length==0?null:points[0];
                (int X,int Y)? nearest=points.Length==0?null:points.OrderBy(p=>(long)(p.X-x)*(p.X-x)+(long)(p.Y-y)*(p.Y-y)).ThenBy(p=>p.Y).ThenBy(p=>p.X).First();
                Expect(DesktopGridSearch.First(columns,rows,members,occupied)==first,"row-major mismatch at "+iteration);
                Expect(DesktopGridSearch.Nearest(columns,rows,members,occupied,x,y)==nearest,"nearest mismatch at "+iteration);
                Expect(DesktopGridSearch.First(columns,rows,members,occupied,pairBudget:0)==first,"streamed first mismatch at "+iteration);
                Expect(DesktopGridSearch.Nearest(columns,rows,members,occupied,x,y,pairBudget:0)==nearest,"streamed nearest mismatch at "+iteration);
            }
        });
        check("sparse-cells-and-wrapped-recovery-match-brute-force",()=>{
            var random=new Random(141205);
            for(int n=0;n<160;n++){
                var grid=new DesktopGrid{Columns=random.Next(1,10),Rows=random.Next(1,9)};
                for(int i=0;i<12;i++)grid.Placements["b"+i]=new(random.Next(grid.Columns),random.Next(grid.Rows),random.Next(1,4),random.Next(1,4));
                var all=(from y in Enumerable.Range(0,grid.Rows) from x in Enumerable.Range(0,grid.Columns) select new GridRect(x,y,1,1)).ToArray();
                var free=all.Where(cell=>DesktopGridActions.CanFit(grid,cell)).ToArray();
                Expect(DesktopGridSearch.Cells(grid,7).SequenceEqual(free.Take(7)),"free-cell enumeration mismatch");
                int start=random.Next(all.Length);var wanted=all.Skip(start).Concat(all.Take(start)).FirstOrDefault(cell=>DesktopGridActions.CanFit(grid,cell));
                Expect(DesktopGridSearch.After(grid,1,1,all[start].X,all[start].Y)==wanted,"wrapped recovery mismatch");
            }
        });
        check("int32-maximum-grid-is-sparse-and-edges-do-not-overflow",()=>{
            var grid=new DesktopGrid{Columns=int.MaxValue,Rows=int.MaxValue};
            grid.Placements["strip"]=new(0,0,int.MaxValue-1,int.MaxValue);
            Expect(DesktopGridActions.FindFree(grid,1,1)==new GridRect(int.MaxValue-1,0,1,1),"long occupied strip caused area scan or wrong edge");
            Expect(DesktopGridSearch.Cells(grid,4).SequenceEqual(Enumerable.Range(0,4).Select(y=>new GridRect(int.MaxValue-1,y,1,1))),"large sparse enumeration");
            Expect(DesktopGridSearch.Nearest(grid,1,1,int.MinValue,int.MinValue)==new GridRect(int.MaxValue-1,0,1,1),"exact huge-distance nearest ordering");
            Expect(DesktopGridSearch.Nearest(grid.Columns,grid.Rows,[new(0,0,1,1)],grid.Placements.Values,int.MinValue,int.MinValue,pairBudget:0)==(int.MaxValue-1,0),"streamed exact huge-distance ordering");
            Expect(!UnifiedDesktopGrid.Overlap(new(int.MaxValue-1,0,1,1),new(0,0,int.MaxValue-1,1)),"edge overlap overflow");
        });
        check("sparse-search-pair-budget-and-streamed-resource-counterexamples",()=>{
            var receipts=new List<object>();
            void Measure(string name,int columns,int rows,GridRect[] members,GridRect[] occupied,int x,int y,(int X,int Y)? expected,int budget=DesktopGridSearch.MaximumExpandedPairs){
                var stats=new DesktopGridSearch.SearchStats();long before=GC.GetAllocatedBytesForCurrentThread();var begin=System.Diagnostics.Stopwatch.GetTimestamp();
                var result=DesktopGridSearch.Nearest(columns,rows,members,occupied,x,y,stats,budget);double milliseconds=System.Diagnostics.Stopwatch.GetElapsedTime(begin).TotalMilliseconds;
                long allocated=GC.GetAllocatedBytesForCurrentThread()-before;
                Expect(result==expected,name+" nearest result");Expect(stats.ExpandedPairs<=DesktopGridSearch.MaximumExpandedPairs,name+" expanded unbounded pairs");
                Expect(stats.PeakPendingRegions<=65&&stats.PeakRayIntervals<=members.Length,name+" pending memory depth");
                Expect(stats.VisitedRegions<=10000&&milliseconds<1500,name+" excessive synchronous work");
                Expect(allocated<16*1024*1024,name+" allocated pair-sized memory");
                receipts.Add(new{name,milliseconds,allocatedBytes=allocated,stats});
            }
            var moving=Enumerable.Range(0,256).Select(i=>new GridRect(i*4096,0,1,1)).ToArray();
            var obstacles=Enumerable.Range(0,3840).Select(j=>new GridRect(1044481+j,0,1,1)).ToArray();
            Measure("review-contiguous-256x3840",int.MaxValue,1,moving,obstacles,1044600,0,(1044480,0));
            int Discrete(int count,int obstacleCount,bool vertical){
                int start=(count-1)*8192;moving=Enumerable.Range(0,count).Select(i=>vertical?new GridRect(0,i*8192,1,1):new GridRect(i*8192,0,1,1)).ToArray();
                obstacles=Enumerable.Range(0,obstacleCount).Select(i=>{int v=i<3?start+9+i:start+100+(i-3)*2;return vertical?new GridRect(0,v,1,1):new GridRect(v,0,1,1);}).ToArray();return start;
            }
            int origin=Discrete(256,3840,false);Measure("review-discrete-256x3840",int.MaxValue,1,moving,obstacles,origin+10,0,(origin+8,0));
            origin=Discrete(2000,2000,false);Measure("discrete-2000x2000-one-row",int.MaxValue,1,moving,obstacles,origin+10,0,(origin+8,0));
            origin=Discrete(2000,2000,true);Measure("discrete-2000x2000-one-column",1,int.MaxValue,moving,obstacles,0,origin+10,(0,origin+8));
            origin=Discrete(256,3840,false);obstacles=obstacles.Skip(3).Select(o=>o with{Y=100}).Prepend(new(origin+9,100,3,3)).ToArray();
            Measure("discrete-2d-nearest-tie",int.MaxValue,int.MaxValue,moving,obstacles,origin+10,101,(origin+10,99));
            moving=Enumerable.Range(0,2000).Select(i=>new GridRect(0,i*8192,1,1)).ToArray();
            obstacles=Enumerable.Range(0,2000).Select(i=>new GridRect(i*8192,i*2,1,1)).Prepend(new(0,0,int.MaxValue,int.MaxValue)).ToArray();
            Measure("full-2d-no-vacancy",int.MaxValue,int.MaxValue,moving,obstacles,0,0,null);obstacles[0]=obstacles[0] with{W=int.MaxValue-1};
            Measure("only-far-right-one-cell-slit",int.MaxValue,int.MaxValue,moving,obstacles,0,0,(int.MaxValue-1,0));
            moving=Enumerable.Range(0,256).Select(i=>new GridRect((i%16)*2,(i/16)*2,1,1)).ToArray();obstacles=Enumerable.Range(0,3840).Select(i=>new GridRect((i%64)*3,(i/64)*3,1,1)).ToArray();
            Measure("fragmented-2d-full-no-vacancy",190,178,moving,obstacles,80,70,null);
            moving=[new(-2,-3,1,1),new(0,0,1,1),new(3,3,1,1)];
            obstacles=(from py in Enumerable.Range(0,70) from px in Enumerable.Range(0,69) where !((px==32&&py==32)||(px==34&&py==35)||(px==37&&py==38)) select new GridRect(px,py,1,1)).ToArray();
            Measure("64-bit-mask-preserves-irregular-holes",69,70,moving,obstacles,34,31,(34,35),0);
            File.WriteAllText(Path.Combine(root,"sparse-search-resources.json"),JsonSerializer.Serialize(new{allPass=true,maximumExpandedPairs=DesktopGridSearch.MaximumExpandedPairs,resourceCases=receipts},StateStore.Json));
        });
        check("sparse-cells-use-bounded-fallback-above-event-budget",()=>{
            var grid=new DesktopGrid{Columns=int.MaxValue,Rows=1};for(int i=0;i<10000;i++)grid.Placements["b"+i]=new(i*2,0,1,1);
            Expect(DesktopGridSearch.Cells(grid,4).SequenceEqual(Enumerable.Range(0,4).Select(i=>new GridRect(i*2+1,0,1,1))),"streamed free-cell enumeration skipped holes");
        });
        check("one-cell-primary-grid-roundtrips-without-schema-upgrade",()=>{
            var item=new DesktopItem{Name="one",Target=Path.Combine(root,"one-cell.txt")};
            var board=new Board{Id="one-cell",Paged=true,Pages=[new(){Grid=new(){Columns=1,Rows=1,Bounded=true,NativeInitialized=true}}],RootItems=[item],IconGrid=new(){Columns=1,Rows=1,RefWidth=1920,RefHeight=1080}};
            board.ActivePageId=board.Pages[0].Id;board.Grid!.Placements[DesktopGridActions.ItemKey(item)]=new(0,0,1,1);
            var state=new LayoutState{SchemaVersion=7,Boards=[board]};var store=new StateStore(Path.Combine(root,"one-cell"));store.Save(state);
            var reloaded=new StateStore(store.DirectoryPath);var loaded=reloaded.Load();
            Expect(!reloaded.ReadOnly&&loaded.SchemaVersion==7&&loaded.Boards[0].Grid!.Columns==1&&loaded.Boards[0].Grid!.Rows==1,"one-cell persistence or unnecessary schema change");
        });
        check("wide-grid-persistence-keeps-loans-and-immutable-original",()=>{
            Display Screen(string id,bool primary)=>new(id,id,id,0,0,1000,800,primary){Dpi=96,PixelWidth=1000,PixelHeight=800,HardwareIdentity="hw-"+id};
            var p=Screen("p",true);var s=Screen("s",false);
            var primary=new Board{Id="p",Name="Primary",Paged=true,Pages=[new(){Id="p0",Grid=new(){Columns=8,Rows=6,Bounded=true,NativeInitialized=true}}],ActivePageId="p0"};
            var item=new DesktopItem{Name="borrowed",Target=Path.Combine(root,"borrowed.txt"),FromDesktop=true};
            var secondary=new Board{Id="s",Name="Secondary",Paged=true,Pages=[new(){Id="s0",Grid=new(){Columns=8,Rows=6,Bounded=true,NativeInitialized=true}}],ActivePageId="s0",RootItems=[item]};
            secondary.Grid!.Placements[DesktopGridActions.ItemKey(item)]=new(7,5,1,1);
            var state=new LayoutState{SchemaVersion=12,Boards=[primary,secondary]};DesktopDisplayRecovery.Reconcile(state,[p,s]);DesktopMonitorLayout.SetMode(state,[p,s],"windows");
            DesktopDisplayRecovery.Reconcile(state,[p]);Expect(DesktopMonitorLayout.Reconcile(state,[p]).Borrowed==1,"borrow fixture");
            var store=new StateStore(Path.Combine(root,"sparse-persistence"));store.Save(state);store.Load();
            var original=File.ReadAllBytes(store.FilePath);string loans=JsonSerializer.Serialize(state.MonitorLayout,StateStore.Json),displays=JsonSerializer.Serialize(state.Displays,StateStore.Json);
            primary.Grid!.Columns=500000;primary.Grid.Rows=700000;primary.IconGrid=new(){Columns=500000,Rows=700000,RefWidth=1000,RefHeight=800};
            store.Save(state);Expect(state.SchemaVersion==14,"wide schema not raised");
            var saved=File.ReadAllBytes(store.FilePath);var reloaded=new StateStore(store.DirectoryPath);var loaded=reloaded.Load();
            Expect(!reloaded.ReadOnly&&loaded.Boards[0].Grid is {Columns:500000,Rows:700000}&&loaded.Boards[0].IconGrid is {Columns:500000,Rows:700000},"wide grid was clamped or rejected");
            Expect(loans==JsonSerializer.Serialize(loaded.MonitorLayout,StateStore.Json)&&displays==JsonSerializer.Serialize(loaded.Displays,StateStore.Json),"monitor metadata changed");
            var backup=Directory.GetFiles(store.DirectoryPath,"layout.json.before-sparse-grid-v14-*").Single();Expect(File.ReadAllBytes(backup).SequenceEqual(original),"upgrade original not preserved");
            store.Save(state);Expect(Directory.GetFiles(store.DirectoryPath,"layout.json.before-sparse-grid-v14-*").Length==1&&File.ReadAllBytes(backup).SequenceEqual(original),"immutable backup overwritten");
            Expect(saved.SequenceEqual(File.ReadAllBytes(store.FilePath)),"unchanged save altered data");
            DesktopDisplayRecovery.Reconcile(loaded,[p,s]);Expect(DesktopMonitorLayout.Reconcile(loaded,[p,s]).Returned==1,"wide-grid loan cannot return");
            Expect(loaded.Boards[1].Grid!.Placements[DesktopGridActions.ItemKey(item)]==new GridRect(7,5,1,1),"original loan anchor lost");
        });
        check("failed-upgrade-backup-keeps-original-file",()=>{
            var state=new LayoutState{SchemaVersion=4,Boards=[new(){Id="backup",Grid=new(){Columns=2,Rows=2}}]};
            var store=new StateStore(Path.Combine(root,"sparse-backup-failure"));store.Save(state);store.Load();var before=File.ReadAllBytes(store.FilePath);
            var wide=StateStore.Copy(state);wide.Boards[0].Grid!.Columns=100000;
            bool refused=false;using(var locked=new FileStream(store.FilePath,FileMode.Open,FileAccess.Read,FileShare.None))try{store.Save(wide);}catch(IOException){refused=true;}
            Expect(refused&&File.ReadAllBytes(store.FilePath).SequenceEqual(before)&&state.SchemaVersion==4&&state.Boards[0].Grid!.Columns==2,"failed backup changed original state");
        });
        check("malformed-pages-still-fail-validation-without-writing",()=>{
            foreach(var state in new[]{new LayoutState{Boards=null!},new LayoutState{Boards=[null!]},new LayoutState{SchemaVersion=6,Boards=[new(){Id="bad-page",Pages=[null!]}]}}){
                var store=new StateStore(Path.Combine(root,"invalid-sparse-"+Guid.NewGuid().ToString("N")));bool rejected=false;
                try{store.Save(state);}catch(InvalidDataException){rejected=true;}
                Expect(rejected&&!File.Exists(store.FilePath),"schema preflight bypassed malformed structure validation");
            }
        });
        check("wide-count-projection-and-int32-limit-stay-finite-and-in-workspace",()=>{
            var display=new Display("projection","Projection","fixture",0,0,1920,1080,true){PixelWidth=1920,PixelHeight=1080};
            foreach(int count in new[]{1,129,500000,int.MaxValue}){
                var board=new Board{Id="projection",IconGrid=new(){Columns=count,Rows=count,RefWidth=1920,RefHeight=1080}};
                var p=DesktopGridLayout.Project(board,display,1,protectAnchors:false);
                Expect(p.Columns==count&&p.Rows==count&&p.StepX>0&&double.IsFinite(p.StepX),"projection clamped count or invalid step");
                Expect(p.OriginX>=0&&p.OriginY>=0&&p.OriginX+p.Columns*p.StepX<=1920+.001&&p.OriginY+p.Rows*p.StepY<=1080+.001,"projection escaped viewport");
            }
        });
    }
}
