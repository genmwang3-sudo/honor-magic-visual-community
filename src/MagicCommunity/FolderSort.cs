using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
namespace MagicCommunity;

public sealed class FolderSortSettings
{
    public string Mode {get;set;}="custom";
    public string LastMode {get;set;}="name";
    public bool Descending {get;set;}
    public string GroupBy {get;set;}="none";
    public List<FolderSortGroup> Groups {get;set;}=[];
    internal void Validate()
    {
        new DesktopSortSettings{Mode=Mode}.Validate();
        if(LastMode is not ("name" or "size" or "type" or "modified")||GroupBy is not ("none" or "type" or "modified")||Groups is null||Groups.Count>2000)throw new InvalidDataException("大文件夹排序设置无效。");
        var keys=new HashSet<string>(StringComparer.Ordinal);var ids=new HashSet<string>(StringComparer.Ordinal);
        foreach(var group in Groups){if(group is null||string.IsNullOrWhiteSpace(group.Key)||group.Key.Length>180||!ids.Add(group.Key)||group.Label is null||group.Label.Length>160||group.Items is null||group.Items.Count>2000)throw new InvalidDataException("大文件夹分组无效。");foreach(var key in group.Items)if(key is null||key.Length>100||!key.StartsWith("item:",StringComparison.Ordinal)||!keys.Add(key)||keys.Count>2000)throw new InvalidDataException("大文件夹分组项目无效。");}
    }
}
public sealed class FolderSortGroup
{
    public string Key {get;set;}="";
    public string Label {get;set;}="";
    public List<string> Items {get;set;}=[];
}

// Explicit operations use the existing disposable Shell worker. The stored
// order/group membership is a layout snapshot, never a per-frame file query.
internal static class FolderSort
{
    internal const int LayoutVersion=12;
    internal sealed record Group(string Key,string Label,int Start,int Count);
    internal sealed record View(DesktopItem[] Items,Group[] Groups);
    internal sealed record Command(string Board,string Folder,long MenuRevision,string Mode,bool Descending,string GroupBy);
    [DllImport("shlwapi.dll",CharSet=CharSet.Unicode)]private static extern int StrCmpLogicalW(string a,string b);
    internal static string Stamp(Box box)=>JsonSerializer.Serialize(box,StateStore.Json);
    internal static Box Copy(Box box)=>JsonSerializer.Deserialize<Box>(Stamp(box),StateStore.Json)!;
    internal static Command ReadCommand(JsonElement request)
    {
        if(request.GetProperty("op").GetString()!="folder-sort")throw new InvalidDataException("未知文件夹排序请求。");
        var command=new Command(request.GetProperty("board").GetString()??"",request.GetProperty("folder").GetString()??"",request.GetProperty("menuRevision").GetInt64(),request.GetProperty("mode").GetString()??"",request.GetProperty("descending").GetBoolean(),request.GetProperty("groupBy").GetString()??"");
        if(command.Board.Length is <1 or >256||command.Folder.Length is <1 or >128||command.MenuRevision<0)throw new InvalidDataException("文件夹排序来源无效。");
        new FolderSortSettings{Mode=command.Mode,GroupBy=command.GroupBy}.Validate();return command;
    }
    internal static Box Snapshot(LayoutState state,Command command,bool readOnly,bool filesBusy)
    {
        if(readOnly||filesBusy||command.MenuRevision!=state.Revision)throw new LayoutEditException("文件夹或布局已变化，请重新打开菜单。");
        var box=state.Boards.SingleOrDefault(b=>b.Id==command.Board)?.Boxes.SingleOrDefault(b=>b.Id==command.Folder)??throw new LayoutEditException("大文件夹已变化，请重新打开菜单。");return Copy(box);
    }
    internal static void Apply(LayoutState state,string boardId,Box expected,Box sorted)
    {
        var board=state.Boards.Single(b=>b.Id==boardId);int at=board.Boxes.FindIndex(b=>b.Id==expected.Id);
        if(at<0||sorted.Id!=expected.Id||Stamp(board.Boxes[at])!=Stamp(expected))throw new LayoutEditException("读取排序信息期间文件夹已变化，原顺序已保留，请重试。");
        sorted.SortSettings?.Validate();board.Boxes[at]=Copy(sorted);state.SchemaVersion=Math.Max(LayoutVersion,state.SchemaVersion);
    }
    internal static async Task<Dictionary<string,DesktopSort.Properties>> Metadata(string root,Box box,string mode,string groupBy,CancellationToken cancellation)
    {
        new FolderSortSettings{Mode=mode,GroupBy=groupBy}.Validate();
        if((mode is "name" or "custom")&&groupBy=="none")return new(StringComparer.OrdinalIgnoreCase);
        using var worker=new DesktopMenuHost(root,reuseQueries:false);
        var fields=new[]{mode,groupBy}.Where(field=>field is "size" or "modified" or "type").Distinct(StringComparer.Ordinal).ToArray();
        var body=JsonSerializer.SerializeToElement(new{requestId=Guid.NewGuid().ToString("N"),mode="folder",fields,items=box.Items});
        var response=JsonSerializer.SerializeToElement(await worker.Route("/desktop-sort-properties",body,cancellation));
        return response.GetProperty("items").Deserialize<DesktopSort.Properties[]>(StateStore.Json)!.ToDictionary(p=>p.Target,StringComparer.OrdinalIgnoreCase);
    }
    internal static Box Arrange(Box original,string mode,bool descending,string groupBy,IReadOnlyDictionary<string,DesktopSort.Properties> properties,DateTime? localNow=null)
    {
        var settings=new FolderSortSettings{Mode=mode,LastMode=mode=="custom"?original.SortSettings?.LastMode??"name":mode,Descending=descending,GroupBy=groupBy};settings.Validate();
        var box=Copy(original);var input=Project(original).Items.ToList();
        int Name(DesktopItem a,DesktopItem b){int n=StrCmpLogicalW(a.Name,b.Name);return n!=0?n:StringComparer.OrdinalIgnoreCase.Compare(a.Target,b.Target);}
        int Compare(DesktopItem a,DesktopItem b){
            if(a.IsFolder!=b.IsFolder)return a.IsFolder?-1:1;
            var pa=properties.GetValueOrDefault(a.Target);var pb=properties.GetValueOrDefault(b.Target);
            object? ka=mode switch{"size"=>pa?.Size,"modified"=>pa?.Modified,"type"=>pa?.Type,_=>a.Name};
            object? kb=mode switch{"size"=>pb?.Size,"modified"=>pb?.Modified,"type"=>pb?.Type,_=>b.Name};
            if(ka is null||kb is null)return ka is null?(kb is null?Name(a,b):1):-1;
            int n=ka is long x&&kb is long y?x.CompareTo(y):StrCmpLogicalW((string)ka,(string)kb);
            return n==0?Name(a,b):descending?-Math.Sign(n):Math.Sign(n);
        }
        if(mode!="custom")input.Sort(Compare);
        if(groupBy!="none"){
            var today=(localNow??DateTime.Now).Date;var week=today.AddDays(-(((int)today.DayOfWeek+6)%7));
            (string Key,string Label,int Rank) GroupOf(DesktopItem item){
                var property=properties.GetValueOrDefault(item.Target);
                if(groupBy=="type"){string label=item.IsFolder?"文件夹":property?.Type??"未知类型";return ("type:"+label,label,0);}
                if(property?.Modified is not long ticks||ticks<=0||ticks>DateTime.MaxValue.Ticks)return ("date:unknown","日期未知",5);
                var date=new DateTime(ticks,DateTimeKind.Utc).ToLocalTime().Date;
                return date>today?("date:future","未来",0):date==today?("date:today","今天",1):date==today.AddDays(-1)?("date:yesterday","昨天",2):date>=week?("date:week","本周早些时候",3):("date:earlier","更早",4);
            }
            var groups=input.GroupBy(GroupOf).ToList();groups.Sort((a,b)=>{
                int n=groupBy=="type"?StrCmpLogicalW(a.Key.Label,b.Key.Label):a.Key.Rank.CompareTo(b.Key.Rank);
                bool reverse=groupBy=="type"?mode=="type"&&descending:mode=="modified"&&!descending;
                if(a.Key.Key=="date:unknown"||b.Key.Key=="date:unknown")return a.Key.Key==b.Key.Key?0:a.Key.Key=="date:unknown"?1:-1;
                return reverse?-Math.Sign(n):Math.Sign(n);
            });
            input=groups.SelectMany(g=>g).ToList();settings.Groups=groups.Select(g=>new FolderSortGroup{Key=g.Key.Key,Label=g.Key.Label,Items=g.Select(DesktopGridActions.ItemKey).ToList()}).ToList();
        }
        box.Items=input;box.SortSettings=settings;return box;
    }
    internal static View Project(Box box)
    {
        if(box.SortSettings is not {GroupBy:not "none"} settings||settings.Groups.Count==0)return new(box.Items.ToArray(),[]);
        var live=box.Items.ToDictionary(DesktopGridActions.ItemKey,StringComparer.Ordinal);var result=new List<DesktopItem>();var groups=new List<Group>();
        foreach(var group in settings.Groups){int start=result.Count;foreach(var key in group.Items)if(live.Remove(key,out var item))result.Add(item);if(result.Count>start)groups.Add(new(group.Key,group.Label,start,result.Count-start));}
        if(live.Count>0){int start=result.Count;result.AddRange(box.Items.Where(i=>live.ContainsKey(DesktopGridActions.ItemKey(i))));groups.Add(new("other","其他项目",start,result.Count-start));}
        return new(result.ToArray(),groups.ToArray());
    }
    internal static void Manual(Box box)
    {
        if(box.SortSettings is not {} settings)return;
        box.Items=Project(box).Items.ToList();settings.Mode="custom";settings.GroupBy="none";settings.Groups.Clear();
    }
}
