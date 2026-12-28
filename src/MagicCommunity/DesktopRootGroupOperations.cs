using System.Collections.ObjectModel;
using System.IO;

namespace MagicCommunity;

// Root placements only. Folder membership and Windows file transactions retain
// their own APIs. Call on the serialized layout owner; no I/O, events or awaits.
// Plan on private board copies, then install after the complete state validates.
// Thus callers do not need Controller.Commit merely to obtain failure atomicity.
public static class DesktopRootGroupOperations
{
    public static DesktopItem ItemRoot(Board board,string key)
    {
        if(string.IsNullOrEmpty(key)||!key.StartsWith("item:",StringComparison.Ordinal))
            throw new LayoutEditException("所选项目不是桌面根层文件引用。");
        return board.RootItems.SingleOrDefault(item=>DesktopGridActions.ItemKey(item)==key)
            ??throw new LayoutEditException("来源项目已离开桌面根层。");
    }

    // A null page means the currently active page (or the legacy single grid).
    // A leased drag must supply its captured source page, not the page after a turn.
    public static IReadOnlyDictionary<string,GridRect> Validate(LayoutState state,string sourceBoardId,
        string? sourcePageId,string[] keys,string anchor)
    {
        var board=Board(state,sourceBoardId);var grid=Grid(board,sourcePageId,false);
        if(keys is null||keys.Length is <1 or >256||keys.Any(string.IsNullOrEmpty)||
            keys.Distinct(StringComparer.Ordinal).Count()!=keys.Length||!keys.Contains(anchor,StringComparer.Ordinal))
            throw new LayoutEditException("拖动选择或锚点已变化。");
        // The controller owns a committed state. Recheck the authoritative source
        // page and instances here, without revalidating every other screen/page.
        // Hash each root identity once per action, never once per selected key.
        var index=new SourceIndex(board);
        ValidateSourcePage(grid,index);
        var rootTargets=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var result=new Dictionary<string,GridRect>(StringComparer.Ordinal);
        foreach(string key in keys)
        {
            if(key.StartsWith("item:",StringComparison.Ordinal))
            {
                if(!index.Roots.TryGetValue(key,out var item))
                    throw new LayoutEditException("来源项目已离开桌面根层。");
                rootTargets.Add(item.Target);
            }
            else if(key.StartsWith("folder:",StringComparison.Ordinal))
            {
                if(!index.Folders.ContainsKey(key))
                    throw new LayoutEditException("来源大文件夹已变化。");
            }
            else if(key.StartsWith("card:",StringComparison.Ordinal))
            {
                if(!index.Cards.ContainsKey(key))
                    throw new LayoutEditException("来源卡片已变化。");
            }
            else throw new LayoutEditException("拖动项目类型无效。");
            if(!grid.Placements.TryGetValue(key,out var rect))
                throw new LayoutEditException("来源项目已离开该页面。");
            if(board.Unplaced.ContainsKey(key)||(board.Pages is {} pages&&
                pages.Count(page=>page.Grid.Placements.ContainsKey(key))!=1))
                throw new LayoutEditException("来源项目在多个页面重复，请刷新后重试。");
            result.Add(key,rect);
        }
        // Only retain selected targets; a large collected folder is scanned once
        // and does not allocate a second dictionary containing all its members.
        if(rootTargets.Count>0)foreach(var other in state.Boards)foreach(var box in other.Boxes)
        {
            if((WindowsFolderExpansion.Origin(box) is {} origin&&rootTargets.Contains(origin))||
                box.Items.Any(member=>rootTargets.Contains(member.Target)))
                throw new LayoutEditException("来源项目已被文件夹收纳，请刷新后重试。");
        }
        return new ReadOnlyDictionary<string,GridRect>(result);
    }

    private sealed class SourceIndex
    {
        internal readonly Dictionary<string,DesktopItem> Roots=new(StringComparer.Ordinal);
        internal readonly Dictionary<string,Box> Folders=new(StringComparer.Ordinal);
        internal readonly Dictionary<string,DesktopCard> Cards=new(StringComparer.Ordinal);
        internal SourceIndex(Board board)
        {
            if(board.Unplaced is null||board.RootItems is null||board.RootItems.Count>4096||board.Boxes is null||board.Boxes.Count>100||
                (board.Cards?.Count??0)>64)throw new LayoutEditException("来源桌面结构已变化。");
            foreach(var item in board.RootItems)
            {
                if(item is null||string.IsNullOrWhiteSpace(item.Name)||item.Name.Length>512||
                    string.IsNullOrWhiteSpace(item.Target)||item.Target.Length>32768||
                    (item.IsVirtual?!item.Target.StartsWith("::",StringComparison.Ordinal):!Path.IsPathFullyQualified(item.Target))||
                    !Roots.TryAdd(DesktopGridActions.ItemKey(item),item))
                    throw new LayoutEditException("来源文件实例无效或重复。");
            }
            foreach(var box in board.Boxes)
                if(box is null||string.IsNullOrWhiteSpace(box.Id)||!DesktopGridActions.ValidSize(box.Columns,box.Rows)||
                    !DesktopFolderLayouts.Valid(box.Columns,box.Rows,box.CoverLayout)||
                    !Folders.TryAdd(DesktopGridActions.FolderKey(box),box))
                    throw new LayoutEditException("来源大文件夹实例无效或重复。");
            var cardIds=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach(var card in DesktopCards.Items(board))
                if(card is null||card.Id is not {Length:32}||!card.Id.All(Uri.IsHexDigit)||
                    !cardIds.Add(card.Id)||!DesktopCards.ValidType(card.Type)||
                    !DesktopCards.ValidSize(card.Columns,card.Rows)||!Cards.TryAdd(DesktopCards.Key(card),card))
                    throw new LayoutEditException("来源卡片实例无效或重复。");
        }
        internal (int W,int H) Size(string key)
        {
            if(Roots.ContainsKey(key))return(1,1);
            if(Folders.TryGetValue(key,out var box))return(box.Columns,box.Rows);
            if(Cards.TryGetValue(key,out var card))return(card.Columns,card.Rows);
            throw new LayoutEditException("来源占位没有对应实例。");
        }
    }
    private static void ValidateSourcePage(DesktopGrid grid,SourceIndex index)
    {
        var occupied=new List<GridRect>();
        foreach(var row in grid.Placements){
            var rect=row.Value;var size=index.Size(row.Key);
            if(rect is null||rect.W!=size.W||rect.H!=size.H||rect.X<0||rect.Y<0||
                rect.X>grid.Columns-rect.W||rect.Y>grid.Rows-rect.H)
                throw new LayoutEditException("来源占位尺寸或边界已变化。");
            if(occupied.Any(other=>UnifiedDesktopGrid.Overlap(rect,other)))throw new LayoutEditException("来源页面占位重叠。");
            occupied.Add(rect);
        }
    }

    public static GridRect Move(LayoutState state,string sourceBoardId,string? sourcePageId,
        string destinationBoardId,string? destinationPageId,string[] keys,string anchor,int x,int y)
    {
        var plan=Prepare(state,sourceBoardId,sourcePageId,destinationBoardId,destinationPageId,keys,anchor,(x,y));
        Install(plan.Source,plan.SourcePlan);
        if(!ReferenceEquals(plan.Source,plan.Destination))Install(plan.Destination,plan.DestinationPlan);
        state.MonitorLayout=plan.MonitorLayout;
        return plan.Anchor;
    }

    public static GridRect PlanAuto(LayoutState state,string sourceBoardId,string? sourcePageId,
        string destinationBoardId,string? destinationPageId,string[] keys,string anchor)
        =>Prepare(state,sourceBoardId,sourcePageId,destinationBoardId,destinationPageId,keys,anchor,null).Anchor;

    public static GridRect MoveAuto(LayoutState state,string sourceBoardId,string? sourcePageId,
        string destinationBoardId,string? destinationPageId,string[] keys,string anchor)
    {
        var plan=Prepare(state,sourceBoardId,sourcePageId,destinationBoardId,destinationPageId,keys,anchor,null);
        Install(plan.Source,plan.SourcePlan);
        if(!ReferenceEquals(plan.Source,plan.Destination))Install(plan.Destination,plan.DestinationPlan);
        state.MonitorLayout=plan.MonitorLayout;
        return plan.Anchor;
    }

    private sealed record Plan(Board Source,Board Destination,Board SourcePlan,Board DestinationPlan,GridRect Anchor,DesktopMonitorLayoutState? MonitorLayout);
    private static Plan Prepare(LayoutState state,string sourceId,string? sourcePage,string destinationId,
        string? destinationPage,string[] keys,string anchor,(int X,int Y)? point)
    {
        StateStore.Validate(state);
        var positions=Validate(state,sourceId,sourcePage,keys,anchor);
        // Freeze caller-owned keys before building the private plan.
        keys=(string[])keys.Clone();
        var source=Board(state,sourceId);var destination=Board(state,destinationId);
        _=Grid(destination,destinationPage,true);
        bool same=ReferenceEquals(source,destination);
        if(!same)
        {
            var expected=DesktopGridActions.Expected(destination);
            if(keys.Any(expected.ContainsKey))throw new LayoutEditException("目标桌面已包含所选项目。");
            if(destination.RootItems.Count+keys.Count(k=>k.StartsWith("item:",StringComparison.Ordinal))>4096||
                destination.Boxes.Count+keys.Count(k=>k.StartsWith("folder:",StringComparison.Ordinal))>100||
                DesktopCards.Items(destination).Count()+keys.Count(k=>k.StartsWith("card:",StringComparison.Ordinal))>64)
                throw new LayoutEditException("目标桌面的项目数量已达上限，原位置已保留。");
        }
        var sourcePlan=DesktopGridLayout.Copy(source);
        var destinationPlan=same?sourcePlan:DesktopGridLayout.Copy(destination);
        var sourceIndex=same?null:new SourceIndex(sourcePlan);
        if(!same)foreach(string key in keys)
        {
            if(key.StartsWith("item:",StringComparison.Ordinal))
            {var item=sourceIndex!.Roots[key];sourcePlan.RootItems.Remove(item);destinationPlan.RootItems.Add(item);}
            else if(key.StartsWith("folder:",StringComparison.Ordinal))
            {var box=sourceIndex!.Folders[key];sourcePlan.Boxes.Remove(box);destinationPlan.Boxes.Add(box);}
            else
            {var card=sourceIndex!.Cards[key];sourcePlan.Cards!.Remove(card);(destinationPlan.Cards??=[]).Add(card);}
        }
        foreach(string key in keys)DesktopPages.Forget(sourcePlan,key);
        var target=Grid(destinationPlan,destinationPage,true);
        // Place explicitly supports staging the source slots in a different grid.
        // It validates the complete translated proposal, not these temporary slots.
        foreach(string key in keys)target.Placements.Add(key,positions[key]);
        var next=point??Auto(target,positions,keys,anchor);
        DesktopGroupOperations.Place(destinationPlan,keys,anchor,next.X,next.Y);
        DesktopSort.Manual(sourcePlan);if(!same)DesktopSort.Manual(destinationPlan);
        var candidate=new LayoutState{SchemaVersion=state.SchemaVersion,Revision=state.Revision,
            SoftwareRendering=state.SoftwareRendering,SharedTodos=state.SharedTodos,Displays=state.Displays,MonitorLayout=DesktopMonitorLayout.CopyMetadata(state.MonitorLayout),
            Boards=state.Boards.Select(board=>ReferenceEquals(board,source)?sourcePlan:
                ReferenceEquals(board,destination)?destinationPlan:board).ToList()};
        WindowsFolderExpansion.ProtectMembership(state,candidate,null);
        DesktopMonitorLayout.ReconcileMembership(state,candidate);
        StateStore.Validate(candidate);
        return new(source,destination,sourcePlan,destinationPlan,target.Placements[anchor],candidate.MonitorLayout);
    }

    // Search forbidden anchor rectangles. Group holes remain available;
    // neither allocation nor iteration depends on the number of empty cells.
    private static (int X,int Y) Auto(DesktopGrid target,IReadOnlyDictionary<string,GridRect> positions,
        string[] keys,string anchor)
    {
        var origin=positions[anchor];var moved=keys.ToHashSet(StringComparer.Ordinal);
        var members=positions.Values.Select(r=>r with{X=r.X-origin.X,Y=r.Y-origin.Y}).ToArray();
        return DesktopGridSearch.First(target.Columns,target.Rows,members,
            target.Placements.Where(row=>!moved.Contains(row.Key)).Select(row=>row.Value))
            ??throw new LayoutEditException("目标页面没有整组空位，原位置已保留。");
    }

    private static Board Board(LayoutState state,string id)=>state.Boards.SingleOrDefault(board=>board.Id==id)
        ??throw new LayoutEditException("来源或目标屏幕已变化。");
    private static DesktopGrid Grid(Board board,string? page,bool destination)
    {
        DesktopGrid? grid;
        if(board.Pages is null)
        {
            if(page is not null)throw new LayoutEditException("桌面页面已变化。");
            grid=board.Grid;
        }
        else
        {
            var ids=new HashSet<string>(StringComparer.Ordinal);
            if(board.Pages.Count is <1 or >DesktopPages.MaximumPages||
                board.Pages.Any(value=>value is null||string.IsNullOrWhiteSpace(value.Id)||!ids.Add(value.Id)||value.Grid?.Placements is null))
                throw new LayoutEditException("来源页面实例无效或重复。");
            page??=board.ActivePageId;
            if(destination&&page!=board.ActivePageId)throw new LayoutEditException("目标当前页面已变化。");
            grid=board.Pages.SingleOrDefault(value=>value.Id==page)?.Grid;
        }
        if(grid is null||!grid.NativeInitialized||grid.FoldersOnly||grid.Placements is null||
            grid.Columns<1||grid.Rows<1)
            throw new LayoutEditException("桌面网格尚未就绪。");
        return grid;
    }
    private static void Install(Board target,Board planned)
    {
        // Only non-throwing property assignments remain. Preserve Board identity
        // and install the candidate flags with its pages; callers hold this Board.
        target.RootItems=planned.RootItems;target.Boxes=planned.Boxes;target.Cards=planned.Cards;
        target.Pages=planned.Pages;target.LegacyGrid=planned.LegacyGrid;
        target.Paged=planned.Paged;target.ActivePageId=planned.ActivePageId;
        target.Unplaced=planned.Unplaced;target.SortSettings=planned.SortSettings;
    }
}
