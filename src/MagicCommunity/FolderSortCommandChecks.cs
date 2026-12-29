using System.IO;
using System.Text.Json;
namespace MagicCommunity;

internal static class FolderSortCommandChecks
{
    // Actual NativeMenus/App.Request packets use the same business helpers as
    // the RPC, without constructing a desktop or touching real file contents.
    internal static object Run(string commandFile)
    {
        if(new FileInfo(commandFile).Length>512*1024)throw new InvalidDataException("Command fixture exceeds bound.");
        using var document=JsonDocument.Parse(File.ReadAllText(commandFile));var checks=new List<object>();int applied=0,stale=0;
        void Expect(bool condition,string label){if(!condition)throw new InvalidOperationException(label);checks.Add(new{name=label,pass=true});}
        foreach(var row in document.RootElement.EnumerateArray()){
            var request=row.GetProperty("request");string entry=row.GetProperty("entry").GetString()!;var command=FolderSort.ReadCommand(request);
            var items=new List<DesktopItem>{new(){Name="资料",Target=@"C:\OwnedFolderSort\folder",IsFolder=true},new(){Name="file10.txt",Target=@"C:\OwnedFolderSort\file10.txt"},new(){Name="file2.txt",Target=@"C:\OwnedFolderSort\file2.txt"},new(){Name="picture.png",Target=@"C:\OwnedFolderSort\picture.png"}};
            var metadata=items.Select((item,index)=>new DesktopSort.Properties(item.Target,item.IsFolder?null:index*10,new DateTime(2026,11,30,8,0,0,DateTimeKind.Utc).AddDays(-index).Ticks,item.IsFolder?"文件夹":item.Name.EndsWith(".png")?"PNG 图像":"文本文档")).ToDictionary(p=>p.Target,StringComparer.OrdinalIgnoreCase);
            var box=FolderSort.Arrange(new(){Id="owned-sort",Name="Owned",Items=items},"custom",true,"type",metadata);box.SortSettings!.LastMode="size";
            var board=new Board{Id="owned-sort-board",Boxes=[box,new(){Id="untouched",Name="Untouched"}]};var state=new LayoutState{SchemaVersion=12,Revision=request.GetProperty("revision").GetInt64(),Boards=[board]};string prior=JsonSerializer.Serialize(state,StateStore.Json);
            Expect(command.Board==board.Id&&command.Folder==box.Id,entry+": wire identifies offered folder");
            if(entry.EndsWith("-stale",StringComparison.Ordinal)){
                bool rejected=false;try{FolderSort.Snapshot(state,command,false,false);}catch(LayoutEditException){rejected=true;}Expect(rejected&&prior==JsonSerializer.Serialize(state,StateStore.Json),entry+": transport revision cannot replace stale menuRevision");++stale;continue;
            }
            var snapshot=FolderSort.Snapshot(state,command,false,false);var sorted=FolderSort.Arrange(snapshot,command.Mode,command.Descending,command.GroupBy,metadata);FolderSort.Apply(state,command.Board,snapshot,sorted);var result=state.Boards[0].Boxes[0];StateStore.Validate(state);
            Expect(result.SortSettings is {} settings&&settings.Mode==command.Mode&&settings.Descending==command.Descending&&settings.GroupBy==command.GroupBy,entry+": exact selection applied");
            Expect(result.Items.Select(i=>i.Target).ToHashSet().SetEquals(items.Select(i=>i.Target))&&result.Columns==box.Columns&&result.Rows==box.Rows&&state.Boards[0].Boxes[1].Id=="untouched",entry+": members and other footprint preserved");
            var view=FolderSort.Project(result);Expect(command.GroupBy=="none"?view.Groups.Length==0:view.Groups.Sum(g=>g.Count)==items.Count,entry+": groups cover flattened members");
            foreach(bool busy in new[]{false,true}){bool rejected=false;try{FolderSort.Snapshot(state,command,!busy,busy);}catch(LayoutEditException){rejected=true;}Expect(rejected,entry+": read-only or file-operation busy rejected");}
            result.Name="changed while awaiting metadata";bool staleBox=false;try{FolderSort.Apply(state,command.Board,snapshot,sorted);}catch(LayoutEditException){staleBox=true;}Expect(staleBox&&state.Boards[0].Boxes[0].Name.StartsWith("changed"),entry+": later edit wins over pending result");++applied;
        }
        Expect(applied==80&&stale==2,"Both native entries and stale dispatches exercised");
        return new{allPass=true,applied,stale,checks,scope="Actual 82 native-menu packets through production parsing/snapshot/apply helpers with synthetic metadata; no real file operations, UI input, desktop, Shell queries or layout writes."};
    }
}
