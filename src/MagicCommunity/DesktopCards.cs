using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace MagicCommunity;

public sealed class DesktopCard
{
    public string Id{get;set;}=Guid.NewGuid().ToString("N");
    public string Type{get;set;}="";
    public int Columns{get;set;}=2;
    public int Rows{get;set;}=2;
    public JsonElement Settings{get;set;}=JsonSerializer.SerializeToElement(new{});
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public List<DesktopCard>? StackedCards{get;set;}
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingDefault)]
    public int StackIndex{get;set;}
}
public sealed record DesktopCardSize(int Columns,int Rows);
// Optional built-in prototype. Sizes keeps legacy preferred ordering and is also
// the single expanded whitelist sent to the picker, menus and resize gesture.
public sealed record DesktopCardRange(int MinColumns,int MaxColumns,int MinRows,int MaxRows)
{
    internal List<DesktopCardSize> Expand(List<DesktopCardSize> preferred)
    {
        if(!DesktopCards.ValidSize(MinColumns,MinRows)||!DesktopCards.ValidSize(MaxColumns,MaxRows)||
           MinColumns>MaxColumns||MinRows>MaxRows||preferred is null||preferred.Count>63)
            throw new InvalidDataException("卡片尺寸范围无效。");
        var allowed=new List<DesktopCardSize>();
        for(int r=MinRows;r<=MaxRows;r++)
            for(int c=MinColumns;c<=MaxColumns;c++)
                if(c!=1||r!=1)allowed.Add(new(c,r));
        if(allowed.Count==0||preferred.Any(s=>!allowed.Contains(s)))
            throw new InvalidDataException("卡片默认尺寸超出范围。");
        return preferred.Union(allowed).ToList();
    }
}
public sealed class DesktopCardDependency
{
    public string Title{get;set;}="";
    public string Description{get;set;}="";
    public string Url{get;set;}="";
    public Uri ReleaseUri()
    {
        if(!Uri.TryCreate(Url,UriKind.Absolute,out var uri)||uri.Scheme!=Uri.UriSchemeHttps||uri.Host!="github.com"||!uri.IsDefaultPort||uri.UserInfo.Length!=0||uri.Query.Length!=0||uri.Fragment.Length!=0||!uri.AbsolutePath.Contains("/releases/",StringComparison.Ordinal))throw new InvalidDataException("卡片下载入口必须是 GitHub Releases 的 HTTPS 地址。");
        return uri;
    }
}
public sealed class DesktopCardDefinition
{
    public string Type{get;set;}="";
    public string Title{get;set;}="";
    public DesktopCardRange? Responsive{get;set;}
    // A second catalog construction can reuse the same definitions. Capture the original
    // presets exactly once, before expanding the placement/resize whitelist.
    public bool PreferPresets{get;set;}
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<DesktopCardSize>? RecommendedSizes{get;internal set;}
    public List<DesktopCardSize> Sizes{get;set;}=[];
    // Build-derived type/size difference; absent on historical offline catalogs.
    public List<DesktopCardSize> NewSizes{get;set;}=[];
    public List<string> DataSources{get;set;}=[];
    public CustomCardManifest? Custom{get;set;}
    public DesktopCardDependency? Dependency{get;set;}
}

// Build-owned declarative metadata. Links open only after an explicit user action;
// no code, dependency downloads or installers are executed by the catalog.
public sealed class DesktopCardCatalog
{
    public const int ApiVersion=1;
    // Built-in types must not consume the existing allowance of 64 custom types.
    public const int MaximumTypes=128;
    public IReadOnlyList<DesktopCardDefinition> Types{get;}
    public DesktopCardCatalog(IEnumerable<DesktopCardDefinition> definitions)
    {
        Types=definitions.ToArray();if(Types.Count>MaximumTypes||Types.Any(value=>value is null)||Types.Select(value=>value.Type).Distinct(StringComparer.Ordinal).Count()!=Types.Count)throw new InvalidDataException("卡片目录无效。");
        foreach(var value in Types)
        {
            int limit=16;
            if(value.Responsive is {} range){
                if(value.Custom is not null||value.Type?.StartsWith("system.",StringComparison.Ordinal)!=true)
                    throw new InvalidDataException("仅内置卡片支持响应式范围。");
                var expanded=range.Expand(value.Sizes);
                if(value.PreferPresets)value.RecommendedSizes??=value.Sizes.ToArray();
                value.Sizes=expanded;
                limit=63;
            }
            if(!DesktopCards.ValidType(value.Type)||string.IsNullOrWhiteSpace(value.Title)||value.Title.Length>80||value.Sizes is null||value.Sizes.Count<1||value.Sizes.Count>limit||value.Sizes.Any(size=>size is null||!DesktopCards.ValidSize(size.Columns,size.Rows))||value.DataSources is null||value.DataSources.Count>16||value.DataSources.Any(source=>!DesktopCards.ValidType(source)))throw new InvalidDataException("卡片声明无效。");
            if(value.NewSizes is null||value.NewSizes.Count>limit||value.NewSizes.Any(size=>size is null||!value.Sizes.Contains(size))||value.NewSizes.Distinct().Count()!=value.NewSizes.Count)throw new InvalidDataException("卡片新增尺寸声明无效。");
            if(value.Dependency is {} dependency){
                if(value.Custom is not null||!value.Type.StartsWith("system.",StringComparison.Ordinal)||string.IsNullOrWhiteSpace(dependency.Title)||dependency.Title.Length>80||string.IsNullOrWhiteSpace(dependency.Description)||dependency.Description.Length>400||string.IsNullOrWhiteSpace(dependency.Url)||dependency.Url.Length>512)throw new InvalidDataException("卡片依赖声明无效。");
                dependency.ReleaseUri();
            }
        }
    }
    public static DesktopCardCatalog Load(string path)
    {
        using var stream=File.OpenRead(path);
        long length=stream.Length;
        if(length>65536)throw new InvalidDataException("卡片目录过大。");
        byte[] bytes=new byte[length];
        stream.ReadExactly(bytes);
        using var json=JsonDocument.Parse(bytes);
        if(json.RootElement.GetProperty("apiVersion").GetInt32()!=ApiVersion)throw new InvalidDataException("不支持的卡片接口版本。");
        return new(JsonSerializer.Deserialize<DesktopCardDefinition[]>(json.RootElement.GetProperty("types"),StateStore.Json)??throw new InvalidDataException());
    }
    // Only the running desktop can degrade. Package and review callers use Load directly.
    internal static DesktopCardCatalog LoadForDesktop(string path,Action<string,object> log)
    {
        try
        {
            var catalog=Load(path);
            // A damaged built-in entry must not collide with a user package on merge.
            if(catalog.Types.Count==0||catalog.Types.Any(d=>d.Custom is not null||!d.Type.StartsWith("system.",StringComparison.Ordinal)))
                throw new InvalidDataException("内置卡片目录无效。");
            return catalog;
        }
        catch(Exception error) when(error is IOException or UnauthorizedAccessException or InvalidDataException
            or JsonException or KeyNotFoundException or InvalidOperationException or FormatException or OverflowException)
        {
            log("desktop_card_catalog_unavailable",new{reason=error.GetType().Name,error.HResult});
            return new([]);
        }
    }
    public DesktopCardDefinition Require(string type)=>Types.SingleOrDefault(value=>value.Type==type)??throw new LayoutEditException("该卡片类型尚未安装。");
    public Uri DependencyUri(string type)=>Require(type).Dependency?.ReleaseUri()??throw new LayoutEditException("该卡片没有外部下载入口。");
}

public static class DesktopCards
{
    public static IEnumerable<DesktopCard> Items(Board board)=>board.Cards is null?Enumerable.Empty<DesktopCard>():board.Cards;
    public static string Key(DesktopCard card)=>"card:"+card.Id;
    public static bool ValidType(string? type)=>type is {Length:>0 and <=96}&&type.All(c=>c is >= 'a' and <= 'z' or >= '0' and <= '9' or '.' or '-' or '_' or '/');
    public static bool ValidSize(int columns,int rows)=>columns is >=1 and <=8&&rows is >=1 and <=8;
    public static void ValidateSettings(JsonElement settings)
    {
        if(settings.ValueKind!=JsonValueKind.Object||System.Text.Encoding.UTF8.GetByteCount(settings.GetRawText())>16384)throw new LayoutEditException("卡片设置必须是至多16KiB的JSON对象。");
        void Walk(JsonElement value,int depth){if(depth>8)throw new LayoutEditException("卡片设置层级过深。");if(value.ValueKind==JsonValueKind.Object){var names=new HashSet<string>(StringComparer.Ordinal);foreach(var p in value.EnumerateObject()){if(p.Name.Length is <1 or >128||!names.Add(p.Name))throw new LayoutEditException("卡片设置键名无效或重复。");Walk(p.Value,depth+1);}}else if(value.ValueKind==JsonValueKind.Array)foreach(var child in value.EnumerateArray())Walk(child,depth+1);}
        Walk(settings,0);
    }
    public static void Validate(Board board,HashSet<string> ids)
    {
        if(board.Cards is null)return;if(board.Cards.Count>64)throw new InvalidDataException("每屏卡片数量超过上限。");
        foreach(var card in board.Cards)
        {
            if(card is null||string.IsNullOrEmpty(card.Id)||card.Id.Length!=32||!card.Id.All(Uri.IsHexDigit)||!ids.Add(card.Id)||!ValidType(card.Type)||!ValidSize(card.Columns,card.Rows)||board.Grid is null||board.Grid.FoldersOnly)throw new InvalidDataException("卡片结构无效。");
            try{ValidateSettings(card.Settings);}catch(LayoutEditException error){throw new InvalidDataException("卡片设置无效。",error);}
            if(card.StackedCards is { Count:>0 } stack)
            {
                if(stack.Count>7)throw new InvalidDataException("卡片组成员数量超过上限。");
                foreach(var member in stack)
                {
                    if(member is null||string.IsNullOrEmpty(member.Id)||member.Id.Length!=32||!member.Id.All(Uri.IsHexDigit)||!ids.Add(member.Id)||!ValidType(member.Type)||!ValidSize(member.Columns,member.Rows))
                        throw new InvalidDataException("卡片组成员结构无效。");
                    try{ValidateSettings(member.Settings);}catch(LayoutEditException error){throw new InvalidDataException("卡片组成员设置无效。",error);}
                }
            }
        }
    }
    public static DesktopCard Require(Board board,string id)=>Items(board).SingleOrDefault(card=>card.Id==id)??throw new LayoutEditException("该卡片已移除。");
    public static DesktopCard Add(LayoutState state,Board board,DesktopCardCatalog catalog,string type,int columns,int rows,JsonElement settings,int? x=null,int? y=null)
    {
        var definition=catalog.Require(type);if(!definition.Sizes.Contains(new(columns,rows)))throw new LayoutEditException("该卡片不支持此尺寸。");ValidateSettings(settings);
        if((board.Cards?.Count??0)>=64||board.Grid is null||!board.Grid.NativeInitialized||board.Grid.FoldersOnly)throw new LayoutEditException("桌面尚未就绪或卡片已达上限。");
        if(type=="system.countdown")settings=CardCountdown.Validate(settings,true);
        var rect=DesktopGridActions.ReserveRect(board,columns,rows,x,y);var card=new DesktopCard{Type=type,Columns=columns,Rows=rows,Settings=settings.Clone()};
        if(type=="system.clock")card.Settings=ClockSettings(card,card.Settings,true);
        (board.Cards??=[]).Add(card);board.Grid.Placements.Add(Key(card),rect);state.SchemaVersion=Math.Max(5,state.SchemaVersion);return card;
    }
    internal static JsonElement ClockSettings(DesktopCard card,JsonElement settings,bool resizing=false)
    {
        var next=JsonNode.Parse(settings.GetRawText())!.AsObject();
        int font=settings.TryGetProperty("fontSize",out var f)&&f.ValueKind==JsonValueKind.Number&&f.TryGetInt32(out var n)&&n is 56 or 72 or 82 or 92 or 108?n:82;
        int weight=settings.TryGetProperty("fontWeight",out var w)&&w.ValueKind==JsonValueKind.Number&&w.TryGetInt32(out var v)&&v==300?300:900;
        if(card.Columns==2&&card.Rows==1&&font>56){if(!resizing)throw new LayoutEditException($"「1 行 × 2 列」只放得下 56 号时间，无法使用 {font} 号。");font=56;}
        next["fontSize"]=font;next["fontWeight"]=weight;return JsonSerializer.SerializeToElement(next);
    }
    public static void Configure(Board board,string id,JsonElement settings){ValidateSettings(settings);var card=Require(board,id);card.Settings=card.Type switch{"system.clock"=>ClockSettings(card,settings),"system.countdown"=>CardCountdown.Validate(settings,false),_=>settings.Clone()};}
    public static void Resize(Board board,DesktopCardCatalog catalog,string id,int columns,int rows)
    {
        var card=Require(board,id);if(!catalog.Require(card.Type).Sizes.Contains(new(columns,rows)))throw new LayoutEditException("该卡片不支持此尺寸。");
        var grid=board.Grid!;string key=Key(card);var rect=grid.Placements[key] with{W=columns,H=rows};if(!DesktopGridActions.CanFit(grid,rect,key))throw new LayoutEditException("卡片周围空间不足，原位置保留。");
        card.Columns=columns;card.Rows=rows;if(card.Type=="system.clock")card.Settings=ClockSettings(card,card.Settings,true);grid.Placements[key]=rect;
    }
    public static void Remove(Board board,string id){var card=Require(board,id);board.Cards!.Remove(card);DesktopPages.Forget(board,Key(card));}
    public const int MaxStackSize=8;
    public static void Fuse(LayoutState state,Board sourceBoard,string sourceId,Board targetBoard,string targetId)
    {
        if(sourceBoard.Id==targetBoard.Id&&sourceId==targetId)throw new LayoutEditException("不能与自身融合。");
        var source=Require(sourceBoard,sourceId);
        var target=Require(targetBoard,targetId);
        var incoming=new List<DesktopCard>();
        var sourceExtras=source.StackedCards;
        source.StackedCards=null;
        incoming.Add(source);
        if(sourceExtras is { Count:>0 })incoming.AddRange(sourceExtras);
        int currentTotal=1+(target.StackedCards?.Count??0);
        if(currentTotal+incoming.Count>MaxStackSize)
            throw new LayoutEditException($"卡片组最多支持 {MaxStackSize} 张小组件。");
        target.StackedCards??=[];
        target.StackedCards.AddRange(incoming);
        target.StackIndex=Math.Clamp(target.StackIndex,0,currentTotal+incoming.Count-1);
        sourceBoard.Cards!.Remove(source);
        DesktopPages.Forget(sourceBoard,Key(source));
        state.SchemaVersion=Math.Max(5,state.SchemaVersion);
    }
    public static void SwitchStack(Board board,string cardId,int deltaOrIndex,bool absolute=false)
    {
        var card=Require(board,cardId);
        var stack=card.StackedCards;
        if(stack is null||stack.Count==0){card.StackIndex=0;return;}
        int total=1+stack.Count;
        int current=((card.StackIndex%total)+total)%total;
        int next=absolute
            ?Math.Clamp(deltaOrIndex,0,total-1)
            :((current+deltaOrIndex)%total+total)%total;
        int shift=((next-current)%total+total)%total;
        if(shift==0){card.StackIndex=next;return;}
        var ring=new (string Type,JsonElement Settings)[total];
        ring[0]=(card.Type,card.Settings);
        for(int i=0;i<stack.Count;i++)ring[i+1]=(stack[i].Type,stack[i].Settings);
        card.Type=ring[shift].Type;
        card.Settings=ring[shift].Settings;
        for(int i=0;i<stack.Count;i++)
        {
            var src=ring[(shift+1+i)%total];
            stack[i].Type=src.Type;
            stack[i].Settings=src.Settings;
        }
        card.StackIndex=next;
    }
    public static DesktopCard UnfuseActive(Board board,string cardId)
    {
        var card=Require(board,cardId);
        var stack=card.StackedCards;
        if(stack is null||stack.Count==0)throw new LayoutEditException("该小组件不是卡片组。");
        if(board.Grid is null||board.Grid.FoldersOnly)throw new LayoutEditException("桌面尚未就绪。");
        var released=new DesktopCard
        {
            Id=Guid.NewGuid().ToString("N"),
            Type=card.Type,
            Columns=card.Columns,
            Rows=card.Rows,
            Settings=card.Settings.Clone()
        };
        var rect=DesktopGridActions.ReserveRect(board,released.Columns,released.Rows);
        var next=stack[0];
        stack.RemoveAt(0);
        card.Type=next.Type;
        card.Settings=next.Settings.Clone();
        if(stack.Count==0){card.StackedCards=null;card.StackIndex=0;}
        else card.StackIndex=card.StackIndex%(1+stack.Count);
        (board.Cards??=[]).Add(released);
        board.Grid.Placements.Add(Key(released),rect);
        return released;
    }
    public static int DissolveStack(Board board,string cardId)
    {
        var card=Require(board,cardId);
        var stack=card.StackedCards;
        if(stack is null||stack.Count==0)return 0;
        if(board.Grid is null||board.Grid.FoldersOnly)throw new LayoutEditException("桌面尚未就绪。");
        int moved=0;
        while(stack.Count>0)
        {
            var member=stack[0];
            stack.RemoveAt(0);
            var released=new DesktopCard
            {
                Id=member.Id,
                Type=member.Type,
                Columns=card.Columns,
                Rows=card.Rows,
                Settings=member.Settings.Clone()
            };
            var rect=DesktopGridActions.ReserveRect(board,released.Columns,released.Rows);
            (board.Cards??=[]).Add(released);
            board.Grid.Placements.Add(Key(released),rect);
            moved++;
        }
        card.StackedCards=null;
        card.StackIndex=0;
        return moved;
    }
    public static void Transfer(Board source,Board destination,string id,int? x=null,int? y=null)
    {
        if(source.Id==destination.Id)throw new LayoutEditException("请选择另一块屏幕。");var card=Require(source,id);
        if((destination.Cards?.Count??0)>=64||destination.Grid is null||destination.Grid.FoldersOnly)throw new LayoutEditException("目标桌面尚未就绪。");
        var rect=DesktopGridActions.ReserveRect(destination,card.Columns,card.Rows,x,y);source.Cards!.Remove(card);DesktopPages.Forget(source,Key(card));(destination.Cards??=[]).Add(card);destination.Grid.Placements.Add(Key(card),rect);
    }
}
