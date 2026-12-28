using System.IO;
using System.Text.Json;

namespace MagicCommunity;

// Pure model fixtures: all paths are inert identities. No AppController, window,
// clipboard, Shell operation, file read, layout persistence or product startup.
public static class DesktopRootGroupTests
{
    private sealed record Fixture(LayoutState State,Board Source,Board Target,string File,string Folder,string Card)
    { public string[] Keys=>[File,Folder,Card]; }
    private static readonly JsonSerializerOptions Json=StateStore.Json;
    private static string Stamp(object value)=>JsonSerializer.Serialize(value,Json);
    private static DesktopGrid NewGrid(int columns=12,int rows=10)=>new(){Columns=columns,Rows=rows,NativeInitialized=true,Bounded=true};
    private static DesktopItem File(string name)=>new(){Name=name,Target=@"C:\Owned\"+name};
    private static DesktopGrid Page(Board board,string? id)=>board.Pages is null?board.Grid!:board.Pages.Single(page=>page.Id==(id??board.ActivePageId)).Grid;
    private static Fixture Create(bool pages=true)
    {
        var file=File("group.txt");var neighbor=File("neighbor.txt");
        var box=new Box{Id="owned-box",Name="Owned box",Columns=4,Rows=2,Items=[File("inside.txt")],SortSettings=new(){Mode="size",LastMode="size",Descending=true,GroupBy="type"}};
        var card=new DesktopCard{Id=new string('a',32),Type="system.handoff",Columns=2,Rows=3,Settings=JsonSerializer.SerializeToElement(new{future=new{keep=true}})};
        var source=new Board{Id="a",Name="A",RootItems=[file,neighbor],Boxes=[box],Cards=[card],SortSettings=new(){Mode="name"}};
        var target=new Board{Id="b",Name="B",RootItems=[File("target.txt")],SortSettings=new(){Mode="modified"}};
        if(pages)
        {
            source.Pages=[new(){Id="a1",Grid=NewGrid()},new(){Id="a2",Grid=NewGrid()}];source.ActivePageId="a1";source.Paged=true;
            target.Pages=[new(){Id="b1",Grid=NewGrid(14,11)},new(){Id="b2",Grid=NewGrid(14,11)}];target.ActivePageId="b1";target.Paged=true;
            var other=File("other-page.txt");source.RootItems.Add(other);Page(source,"a2").Placements[DesktopGridActions.ItemKey(other)]=new(11,9,1,1);
            var held=File("held.txt");source.RootItems.Add(held);source.Unplaced[DesktopGridActions.ItemKey(held)]=new(0,0,1,1);
        }
        else{source.Grid=NewGrid();target.Grid=NewGrid(14,11);}
        string item=DesktopGridActions.ItemKey(file),folder=DesktopGridActions.FolderKey(box),key=DesktopCards.Key(card);
        source.Grid!.Placements[item]=new(1,1,1,1);source.Grid.Placements[folder]=new(3,1,4,2);source.Grid.Placements[key]=new(1,4,2,3);
        source.Grid.Placements[DesktopGridActions.ItemKey(neighbor)]=new(10,8,1,1);
        target.Grid!.Placements[DesktopGridActions.ItemKey(target.RootItems[0])]=new(12,9,1,1);
        var untouched=new Board{Id="c",Name="Unchanged",Grid=NewGrid(5,5)};
        var state=new LayoutState{SchemaVersion=12,Revision=7,Boards=[source,target,untouched]};StateStore.Validate(state);
        return new(state,source,target,item,folder,key);
    }
    public static object Run()
    {
        var checks=new List<object>();void Check(string name,bool pass){checks.Add(new{name,pass});if(!pass)throw new InvalidDataException(name);}
        void Refuse(string name,Fixture f,Action action)
        {
            string before=Stamp(f.State);var sourceGrid=f.Source.Grid;var targetGrid=f.Target.Grid;bool rejected=false;
            try{action();}catch(Exception error)when(error is LayoutEditException or InvalidDataException){rejected=true;}
            Check(name,rejected&&Stamp(f.State)==before&&ReferenceEquals(f.Source.Grid,sourceGrid)&&ReferenceEquals(f.Target.Grid,targetGrid));
        }
        void Relative(string name,Fixture f,string sourcePage,Board destination,string? destinationPage,string anchor,int x,int y)
        {
            var positions=DesktopRootGroupOperations.Validate(f.State,"a",sourcePage,f.Keys,anchor);
            string? sourceActive=f.Source.ActivePageId,targetActive=destination.ActivePageId;
            var unaffected=f.State.Boards[2];string other=Stamp(unaffected),card=Stamp(f.Source.Cards!.Single()),box=Stamp(f.Source.Boxes.Single());
            var result=DesktopRootGroupOperations.Move(f.State,"a",sourcePage,destination.Id,destinationPage,f.Keys,anchor,x,y);
            var target=Page(destination,destinationPage);var origin=positions[anchor];
            Check(name+" relative cells and every W/H",f.Keys.All(key=>target.Placements[key]==positions[key] with{X=x+positions[key].X-origin.X,Y=y+positions[key].Y-origin.Y})&&result==target.Placements[anchor]);
            Check(name+" preserves board identities and active pages",ReferenceEquals(f.State.Boards[0],f.Source)&&ReferenceEquals(f.State.Boards.Single(b=>b.Id==destination.Id),destination)&&f.Source.ActivePageId==sourceActive&&destination.ActivePageId==targetActive);
            Check(name+" preserves complete folder/card content and untouched board",Stamp(destination.Boxes.Single())==box&&Stamp(destination.Cards!.Single())==card&&ReferenceEquals(f.State.Boards[2],unaffected)&&Stamp(unaffected)==other);
            Check(name+" one placement per key and no helper revision change",f.Keys.All(key=>f.State.Boards.Sum(b=>DesktopPages.Grids(b).Count(g=>g.Placements.ContainsKey(key)))==1)&&f.State.Revision==7);
            StateStore.Validate(f.State);
        }
        foreach(int anchorIndex in Enumerable.Range(0,3))
        {
            var f=Create();string anchor=f.Keys[anchorIndex];var origin=f.Source.Grid!.Placements[anchor];
            Relative("same-page anchor "+anchorIndex,f,"a1",f.Source,"a1",anchor,origin.X+1,origin.Y);
            f=Create();anchor=f.Keys[anchorIndex];f.Source.ActivePageId="a2";origin=Page(f.Source,"a1").Placements[anchor];
            Relative("cross-page anchor "+anchorIndex,f,"a1",f.Source,"a2",anchor,origin.X+1,origin.Y);
            f=Create();anchor=f.Keys[anchorIndex];f.Source.ActivePageId="a2";f.Target.ActivePageId="b2";origin=Page(f.Source,"a1").Placements[anchor];
            Relative("cross-screen captured page anchor "+anchorIndex,f,"a1",f.Target,"b2",anchor,origin.X+1,origin.Y);
        }
        foreach(bool cross in new[]{false,true})
        {
            var f=Create(false);var target=cross?f.Target:f.Source;var before=DesktopRootGroupOperations.Validate(f.State,"a",null,f.Keys,f.Folder);
            DesktopRootGroupOperations.Move(f.State,"a",null,target.Id,null,f.Keys,f.Folder,4,1);
            Check("legacy grid "+cross,f.Keys.All(key=>target.Grid!.Placements[key]==before[key] with{X=before[key].X+1}));StateStore.Validate(f.State);
        }
        foreach(int mask in Enumerable.Range(1,7))
        {
            var f=Create();var keys=f.Keys.Where((_,i)=>(mask&(1<<i))!=0).ToArray();var anchor=keys[0];var old=f.Source.Grid!.Placements[anchor];
            DesktopRootGroupOperations.Move(f.State,"a","a1","a","a1",keys,anchor,old.X+1,old.Y);
            Check("pure/mixed root subset "+mask,keys.All(key=>f.Source.Grid.Placements[key].X== (key==f.File?2:key==f.Folder?4:2)));
        }
        {
            var f=Create();var hole=File("hole.txt");f.Source.RootItems.Add(hole);f.Source.Grid!.Placements[DesktopGridActions.ItemKey(hole)]=new(5,5,1,1);
            DesktopRootGroupOperations.Move(f.State,"a","a1","a","a1",f.Keys,f.File,2,1);
            Check("group bounding-box holes do not displace neighbors",f.Source.Grid.Placements[DesktopGridActions.ItemKey(hole)]==new GridRect(5,5,1,1));
        }
        {
            var f=Create();string neighbor=DesktopGridActions.ItemKey(f.Source.RootItems[1]);f.Source.Grid!.Placements[neighbor]=new(9,1,1,1);
            Refuse("large member collision is atomic although anchor fits",f,()=>DesktopRootGroupOperations.Move(f.State,"a","a1","a","a1",f.Keys,f.File,6,1));
        }
        foreach(var point in new[]{(8,1),(-1,1),(int.MaxValue,int.MinValue)})
        {var f=Create();Refuse("edge/overflow "+point,f,()=>DesktopRootGroupOperations.Move(f.State,"a","a1","a","a1",f.Keys,f.File,point.Item1,point.Item2));}
        {
            var f=Create();f.Target.RootItems.Add(File("block.txt"));f.Target.Grid!.Placements[DesktopGridActions.ItemKey(f.Target.RootItems[^1])]=new(3,0,1,1);
            Refuse("cross-screen late collision never removes source instances",f,()=>DesktopRootGroupOperations.Move(f.State,"a","a1","b","b1",f.Keys,f.File,0,0));
        }
        {
            var f=Create();var rect=f.Source.Grid!.Placements[f.File];f.Source.Grid.Placements.Remove(f.File);Page(f.Source,"a2").Placements.Add(f.File,rect);
            Refuse("member left captured source page",f,()=>DesktopRootGroupOperations.Move(f.State,"a","a1","b","b1",f.Keys,f.File,0,0));
        }
        foreach(string bad in new[]{"missing-page","b1"})
        {var f=Create();Refuse("invalid source page "+bad,f,()=>DesktopRootGroupOperations.Validate(f.State,"a",bad,f.Keys,f.File));}
        {
            var f=Create();Refuse("inactive destination page",f,()=>DesktopRootGroupOperations.Move(f.State,"a","a1","b","b2",f.Keys,f.File,0,0));
            Refuse("disconnected destination",f,()=>DesktopRootGroupOperations.Move(f.State,"a","a1","gone",null,f.Keys,f.File,0,0));
            Refuse("empty selection",f,()=>DesktopRootGroupOperations.Validate(f.State,"a","a1",[],f.File));
            Refuse("duplicate keys",f,()=>DesktopRootGroupOperations.Validate(f.State,"a","a1",[f.File,f.File],f.File));
            Refuse("missing anchor",f,()=>DesktopRootGroupOperations.Validate(f.State,"a","a1",f.Keys,"item:missing"));
            Refuse("unknown key prefix",f,()=>DesktopRootGroupOperations.Validate(f.State,"a","a1",["future:bad"],"future:bad"));
            Refuse("more than 256",f,()=>DesktopRootGroupOperations.Validate(f.State,"a","a1",Enumerable.Repeat(f.File,257).ToArray(),f.File));
            string child=DesktopGridActions.ItemKey(f.Source.Boxes[0].Items[0]);
            Refuse("folder child never resolves as root item",f,()=>DesktopRootGroupOperations.Validate(f.State,"a","a1",[child],child));
            Check("ItemRoot returns the authoritative root only",ReferenceEquals(DesktopRootGroupOperations.ItemRoot(f.Source,f.File),f.Source.RootItems[0]));
        }
        foreach(int type in Enumerable.Range(0,3))foreach(string mutation in new[]{"width","height","negative","overflow"})
        {
            var f=Create();string key=f.Keys[type];var rect=f.Source.Grid!.Placements[key];
            f.Source.Grid.Placements[key]=mutation switch{
                "width"=>rect with{W=rect.W+1},"height"=>rect with{H=rect.H+1},
                "negative"=>rect with{X=-1},_=>rect with{X=int.MaxValue}};
            Refuse("read rejects malicious source rect "+type+"/"+mutation,f,
                ()=>DesktopRootGroupOperations.Validate(f.State,"a","a1",f.Keys,f.File));
        }
        foreach(string duplicate in new[]{"root","root-case","folder","card-case","page","grid-alias","unplaced"})
        {
            var f=Create();
            switch(duplicate)
            {
                case "root":f.Source.RootItems.Add(f.Source.RootItems[0]);break;
                case "root-case":f.Source.RootItems.Add(new(){Name="Duplicate",Target=f.Source.RootItems[0].Target.ToLowerInvariant()});break;
                case "folder":f.Source.Boxes.Add(f.Source.Boxes[0]);break;
                case "card-case":var card=f.Source.Cards![0];f.Source.Cards.Add(new(){Id=card.Id.ToUpperInvariant(),Type=card.Type,Columns=card.Columns,Rows=card.Rows});break;
                case "page":f.Source.Pages!.Add(new(){Id="a1",Grid=NewGrid()});break;
                case "grid-alias":f.Source.Pages![1].Grid=f.Source.Pages[0].Grid;break;
                case "unplaced":f.Source.Unplaced[f.File]=f.Source.Grid!.Placements[f.File];break;
            }
            Refuse("read rejects duplicate source "+duplicate,f,
                ()=>DesktopRootGroupOperations.Validate(f.State,"a","a1",f.Keys,f.File));
        }
        foreach(bool origin in new[]{false,true})
        {
            var f=Create();var box=new Box{Name="Collected source",Columns=4,Rows=2};
            if(origin)box.SourceDirectory=f.Source.RootItems[0].Target;else box.Items=[f.Source.RootItems[0]];
            f.Target.Boxes.Add(box);f.Target.Grid!.Placements[DesktopGridActions.FolderKey(box)]=new(0,5,4,2);
            Refuse("read scans collected "+(origin?"origin":"member")+" targets on other boards",f,
                ()=>DesktopRootGroupOperations.Validate(f.State,"a","a1",f.Keys,f.File));
        }
        {
            var f=Create();string neighbor=DesktopGridActions.ItemKey(f.Source.RootItems[1]);
            f.Source.Grid!.Placements[neighbor]=f.Source.Grid.Placements[f.File];
            Refuse("source occupancy detects selected and unselected overlap",f,
                ()=>DesktopRootGroupOperations.Validate(f.State,"a","a1",[f.Card],f.Card));
        }
        {
            var f=Create();_=DesktopRootGroupOperations.Validate(f.State,"a","a1",f.Keys,f.File);
            f.Source.Cards![0].Columns++;
            Refuse("read never reuses an index after source instance size changes",f,
                ()=>DesktopRootGroupOperations.Validate(f.State,"a","a1",f.Keys,f.File));
        }
        {
            var f=Create();f.State.Boards[2].Name=new string('x',161);
            Check("read checks source rather than unrelated board metadata",
                DesktopRootGroupOperations.Validate(f.State,"a","a1",f.Keys,f.File).Count==3);
            Refuse("transaction still validates complete input before any plan mutation",f,
                ()=>DesktopRootGroupOperations.Move(f.State,"a","a1","b","b1",f.Keys,f.File,0,0));
        }
        foreach(string type in new[]{"cards","boxes","items"})
        {
            var f=Create();foreach(var grid in DesktopPages.Grids(f.Target)){grid.Columns=128;grid.Rows=128;}
            f.Target.Grid!.Placements[DesktopGridActions.ItemKey(f.Target.RootItems[0])]=new(127,127,1,1);
            if(type=="cards")for(int i=0;i<64;i++){var card=new DesktopCard{Columns=1,Rows=1,Type="system.todo"};(f.Target.Cards??=[]).Add(card);f.Target.Grid.Placements[DesktopCards.Key(card)]=new(i%128,i/128,1,1);}
            if(type=="boxes")for(int i=0;i<100;i++){var box=new Box{Name="Box "+i,Columns=2,Rows=1};f.Target.Boxes.Add(box);f.Target.Grid.Placements[DesktopGridActions.FolderKey(box)]=new(i%64*2,i/64,2,1);}
            if(type=="items")for(int i=0;i<4095;i++){var item=File("capacity-"+i+".txt");f.Target.RootItems.Add(item);f.Target.Grid.Placements[DesktopGridActions.ItemKey(item)]=new(i%128,i/128,1,1);}
            StateStore.Validate(f.State);Refuse("destination "+type+" capacity is whole-group atomic",f,()=>DesktopRootGroupOperations.MoveAuto(f.State,"a","a1","b","b1",f.Keys,f.File));
        }
        foreach(int anchorIndex in Enumerable.Range(0,3))
        {
            var f=Create();string anchor=f.Keys[anchorIndex],before=Stamp(f.State);var sourceBoard=f.Source;
            var slot=DesktopRootGroupOperations.PlanAuto(f.State,"a","a1","b","b1",f.Keys,anchor);
            Check("Auto plan is pure "+anchorIndex,Stamp(f.State)==before&&ReferenceEquals(sourceBoard,f.Source));
            var actual=DesktopRootGroupOperations.MoveAuto(f.State,"a","a1","b","b1",f.Keys,anchor);
            Check("Auto actual anchor equals complete plan "+anchorIndex,actual==slot&&f.Target.Grid!.Placements[anchor]==slot);
            Check("Auto starts footprint at first legal origin "+anchorIndex,f.Keys.Min(k=>f.Target.Grid!.Placements[k].X)==0&&f.Keys.Min(k=>f.Target.Grid!.Placements[k].Y)==0);
        }
        {
            var f=Create();var obstacle=File("auto-block.txt");f.Target.RootItems.Add(obstacle);f.Target.Grid!.Placements[DesktopGridActions.ItemKey(obstacle)]=new(0,0,1,1);
            var slot=DesktopRootGroupOperations.MoveAuto(f.State,"a","a1","b","b1",f.Keys,f.File);
            Check("Auto tests full footprint against obstacles",slot==new GridRect(1,0,1,1));
        }
        foreach(bool fragmented in new[]{false,true})
        {
            var f=Create();f.Target.RootItems.Clear();foreach(var grid in DesktopPages.Grids(f.Target)){grid.Placements.Clear();if(!fragmented){grid.Columns=5;grid.Rows=5;}}
            if(fragmented)for(int y=0;y<11;y++)for(int x=0;x<14;x++)if((x+y)%2==0){var item=File($"checker-{x}-{y}.txt");f.Target.RootItems.Add(item);f.Target.Grid!.Placements[DesktopGridActions.ItemKey(item)]=new(x,y,1,1);}
            Refuse("Auto rejects whole-group "+(fragmented?"fragmented free cells":"insufficient dimensions"),f,()=>DesktopRootGroupOperations.MoveAuto(f.State,"a","a1","b","b1",f.Keys,f.File));
        }
        foreach(bool shortcut in new[]{false,true})
        {
            var f=Create();var box=f.Source.Boxes[0];box.SourceDirectory=@"C:\Owned\RealFolder";box.Items=[File("RealFolder\\inside.txt")];
            if(shortcut)box.SourceShortcut=File("real-folder.lnk");string path=box.SourceDirectory,member=box.Items[0].Target,metadata=Stamp(box);
            DesktopRootGroupOperations.Move(f.State,"a","a1","b","b1",f.Keys,f.File,0,0);
            var moved=f.Target.Boxes.Single();Check("real directory/shortcut whole Box retains physical identities "+shortcut,moved.SourceDirectory==path&&moved.Items[0].Target==member&&Stamp(moved)==metadata);StateStore.Validate(f.State);
        }
        {
            var board=new Board{Id="maximum",Grid=NewGrid(128,3)};for(int i=0;i<256;i++){var item=File("max-"+i);board.RootItems.Add(item);board.Grid.Placements[DesktopGridActions.ItemKey(item)]=new(i%128,i/128,1,1);}
            var state=new LayoutState{SchemaVersion=12,Boards=[board]};var keys=board.RootItems.Select(DesktopGridActions.ItemKey).ToArray();DesktopRootGroupOperations.Move(state,board.Id,null,board.Id,null,keys,keys[0],0,0);
            Check("256 member boundary remains valid",board.Grid!.Placements.Count==256);StateStore.Validate(state);
        }
        return new{allPass=true,checks,count=checks.Count,scope="Pure root group model operations only",physicalFilesAccessed=false,
            windowsCreated=false,clipboardAccessed=false,productVersionChanged=false,failureSemantics="Full state and existing Board/Grid identities unchanged on rejection; success preserves Board identity"};
    }
}
