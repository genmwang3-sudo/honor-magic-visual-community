using System.IO;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace MagicCommunity;

public sealed class DesktopMonitorLayoutState
{
    public string Mode { get; set; } = "recovery";
    public List<DesktopMonitorLoan> Loans { get; set; } = [];
    public List<DesktopMonitorTemporaryPage> TemporaryPages { get; set; } = [];
    public List<string> UnpagedBoards { get; set; } = [];
}
public sealed class DesktopMonitorAnchor
{
    public string? PageId { get; set; }
    public bool Unplaced { get; set; }
    public GridRect Rect { get; set; } = new(0,0,1,1);
}
public sealed class DesktopMonitorLoan
{
    public string Token { get; set; } = "";
    public string Target { get; set; } = "";
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingNull)]
    public string? ContentKey { get; set; }
    [JsonIgnore(Condition=JsonIgnoreCondition.WhenWritingNull)]
    public List<string>? FolderBrowseOrder { get; set; }
    public string OriginBoardId { get; set; } = "";
    public string OriginHardware { get; set; } = "";
    public DesktopMonitorAnchor Origin { get; set; } = new();
    public string BorrowerBoardId { get; set; } = "";
    public DesktopMonitorAnchor Borrower { get; set; } = new();
}
public sealed class DesktopMonitorTemporaryPage
{
    public string BoardId { get; set; } = "";
    public string PageId { get; set; } = "";
}

// Pure layout transactions. No Shell, file-system, HWND or polling calls.
public static class DesktopMonitorLayout
{
    public const int LayoutVersion=13;
    public const int ContentLayoutVersion=15;
    public const int MaximumLoans=8192;
    public const string Recovery="recovery", Windows="windows";
    public sealed record Result(bool Changed,int Borrowed,int Returned,int Pending,bool Deferred,string Status,int Overflow=0);
    private sealed class CapacityException(string message):Exception(message);
    public static string Mode(LayoutState state)=>state.MonitorLayout?.Mode??Recovery;
    public static bool HasOpenLoans(LayoutState state,string? boardId=null)=>
        state.MonitorLayout?.Loans.Any(loan=>boardId is null||loan.OriginBoardId==boardId||loan.BorrowerBoardId==boardId)==true;
    internal static bool HasOriginLoans(LayoutState state,string boardId)=>
        state.MonitorLayout?.Loans.Any(loan=>loan.OriginBoardId==boardId)==true;
    // A mode can be selected before the new primary grid registers. Such a
    // disconnected source has no token yet; its anchors are still authority.
    internal static bool PreserveRecoverySource(LayoutState state,string boardId)=>
        HasOriginLoans(state,boardId)||(Mode(state)==Windows&&
            state.Displays?.Any(display=>display.Id==boardId&&display.DisconnectedAt is not null)==true&&
            state.Boards.Any(board=>board.Id==boardId&&Members(board).Any()));
    public static bool HasAuthority(LayoutState state)=>HasOpenLoans(state)||state.Boards.Any(board=>
        board.Boxes.Count>0||DesktopCards.Items(board).Any()||board.IconGrid is not null||
        DesktopPages.Grids(board).Any(grid=>grid.NativeInitialized||grid.Placements.Count>0)||board.Unplaced.Count>0);
    internal static DesktopMonitorLayoutState? CopyMetadata(DesktopMonitorLayoutState? value)=>
        value is null?null:JsonSerializer.Deserialize<DesktopMonitorLayoutState>(JsonSerializer.Serialize(value,StateStore.Json),StateStore.Json)!;

    public static Result SetMode(LayoutState state,IReadOnlyList<Display> screens,string mode)
    {
        if(mode is not (Recovery or Windows))throw new LayoutEditException("副屏文件图标模式无效。");
        if(Mode(state)==mode)return Reconcile(state,screens);
        using var originalLayout=StateStore.Capture(state,out var planned);
        planned.SchemaVersion=Math.Max(LayoutVersion,planned.SchemaVersion);
        var settings=planned.MonitorLayout??=new();
        ReconcileMembership(state,planned);
        int returned=0,borrowed=0,overflow=0;bool deferred=false;
        if(mode==Recovery)
        {
            var affected=new HashSet<string>(StringComparer.Ordinal);
            foreach(var loan in settings.Loans.ToArray())
            {
                if(!Return(planned,loan,affected))throw new LayoutEditException("原屏页面或位置已变化，暂不能切回收纳方式；当前文件图标和模式已保留。");
                returned++;
            }
            settings.Mode=Recovery;CleanupTemporaryPages(planned);DesktopDisplayRecovery.SyncMemberOrders(planned,affected);
        }
        else
        {
            settings.Mode=Windows;
            try{(borrowed,returned,deferred,overflow)=Plan(planned,screens);}
            catch(CapacityException error){throw new LayoutEditException(error.Message+" 当前模式和布局已保留。");}
        }
        ValidateCandidate(planned);
        bool changed=originalLayout.Changed(planned);
        if(changed)Install(state,planned);
        return Outcome(changed,borrowed,returned,settings.Loans.Count,deferred,overflow);
    }
    public static Result Reconcile(LayoutState state,IReadOnlyList<Display> screens)
    {
        if(state.MonitorLayout is null)return Outcome(false,0,0,0,false);
        if(state.MonitorLayout.Loans.Count==0&&state.MonitorLayout.TemporaryPages.Count==0&&state.MonitorLayout.UnpagedBoards.Count==0&&
            (Mode(state)==Recovery||!state.Boards.Any(board=>Members(board).Any()&&!screens.Any(screen=>screen.Id==board.Id))))return Outcome(false,0,0,0,false);
        if(!Displays.CanReconcile(screens))return Outcome(false,0,0,state.MonitorLayout.Loans.Count,true);
        using var originalLayout=StateStore.Capture(state,out var planned);
        ReconcileMembership(state,planned);
        int borrowed=0,returned=0,overflow=0;bool deferred=false;
        try
        {
            if(Mode(planned)==Windows)(borrowed,returned,deferred,overflow)=Plan(planned,screens);
            else CleanupTemporaryPages(planned);
        }
        catch(CapacityException error)
        {
            return new(false,0,0,state.MonitorLayout.Loans.Count,true,error.Message+" 原布局已保留，可从副屏内容取出。");
        }
        ValidateCandidate(planned);
        bool changed=originalLayout.Changed(planned);
        if(changed)Install(state,planned);
        return Outcome(changed,borrowed,returned,planned.MonitorLayout!.Loans.Count,deferred,overflow);
    }
    private static Result Outcome(bool changed,int borrowed,int returned,int pending,bool deferred,int overflow=0)=>
        new(changed,borrowed,returned,pending,deferred,
            borrowed>0?$"已将 {borrowed} 项副屏内容暂放主屏，重连后恢复。"+(overflow>0?$"其中 {overflow} 项已放到后续页面，请切换页面查看。":""):
            returned>0?$"已将 {returned} 项内容归还原屏。":
            deferred?"桌面网格或容量尚未就绪，副屏内容已保留，准备完成后重试。":
            pending>0?$"{pending} 项内容暂留当前屏幕，等待原屏或原位置可用。":"副屏内容布局已保留。",overflow);
    private static void ValidateCandidate(LayoutState state)=>StateStore.Validate(state);
    private sealed record Member(string Key,DesktopItem? Item=null,Box? Folder=null,DesktopCard? Card=null)
    {
        internal int W=>Folder?.Columns??Card?.Columns??1;
        internal int H=>Folder?.Rows??Card?.Rows??1;
    }
    private static IEnumerable<Member> Members(Board board)=>
        board.RootItems.Select(item=>new Member(DesktopGridActions.ItemKey(item),Item:item))
        .Concat(board.Boxes.Select(folder=>new Member(DesktopGridActions.FolderKey(folder),Folder:folder)))
        .Concat(DesktopCards.Items(board).Select(card=>new Member(DesktopCards.Key(card),Card:card)));
    private static string Key(DesktopMonitorLoan loan)=>loan.ContentKey??DesktopGridActions.ItemKey(new(){Target=loan.Target});
    private static bool Owns(Member member,DesktopMonitorLoan loan)=>loan.ContentKey is {} content?
        member.Item is null&&member.Key==content:
        member.Item?.MonitorLoanToken==loan.Token&&StringComparer.OrdinalIgnoreCase.Equals(member.Item.Target,loan.Target);
    private static Member? Find(Board board,DesktopMonitorLoan loan)
    {
        if(loan.ContentKey is null)
        {
            var item=board.RootItems.SingleOrDefault(item=>item.MonitorLoanToken==loan.Token&&StringComparer.OrdinalIgnoreCase.Equals(item.Target,loan.Target));
            return item is null?null:new(DesktopGridActions.ItemKey(item),Item:item);
        }
        if(loan.ContentKey.StartsWith("folder:",StringComparison.Ordinal))
        {var folder=board.Boxes.SingleOrDefault(folder=>DesktopGridActions.FolderKey(folder)==loan.ContentKey);return folder is null?null:new(loan.ContentKey,Folder:folder);}
        var card=DesktopCards.Items(board).SingleOrDefault(card=>DesktopCards.Key(card)==loan.ContentKey);
        return card is null?null:new(loan.ContentKey,Card:card);
    }
    private static void Remove(Board board,Member member)
    {
        if(member.Item is {} item)board.RootItems.Remove(item);
        else if(member.Folder is {} folder)board.Boxes.Remove(folder);
        else board.Cards!.Remove(member.Card!);
        DesktopPages.Forget(board,member.Key);
    }
    private static void Add(Board board,Member member)
    {
        if(member.Item is {} item)board.RootItems.Add(item);
        else if(member.Folder is {} folder)board.Boxes.Add(folder);
        else (board.Cards??=[]).Add(member.Card!);
    }
    private static (int Borrowed,int Returned,bool Deferred,int Overflow) Plan(LayoutState state,IReadOnlyList<Display> screens)
    {
        if(!Displays.CanReconcile(screens))return(0,0,true,0);
        var settings=state.MonitorLayout!;
        int returned=0;var affected=new HashSet<string>(StringComparer.Ordinal);
        foreach(var loan in settings.Loans.ToArray())
            if(ExactOrigin(state,loan,screens)&&Return(state,loan,affected))returned++;
        var disconnected=state.Boards.Where(board=>!screens.Any(screen=>screen.Id==board.Id)&&Members(board).Any()).ToArray();
        if(disconnected.Length==0){CleanupTemporaryPages(state);DesktopDisplayRecovery.SyncMemberOrders(state,affected);return(0,returned,false,0);}
        var primary=screens.Single(screen=>screen.Primary);
        var target=state.Boards.SingleOrDefault(board=>board.Id==primary.Id);
        if(target?.Pages is not {Count:>0}||target.Grid is not {NativeInitialized:true,FoldersOnly:false})
        {CleanupTemporaryPages(state);DesktopDisplayRecovery.SyncMemberOrders(state,affected);return(0,returned,true,0);}
        var loans=settings.Loans.ToDictionary(Key,StringComparer.Ordinal);
        var candidates=new List<(Board Board,Member Member,DesktopMonitorAnchor Anchor,DesktopMonitorLoan? Loan)>();
        bool deferred=false;
        foreach(var board in disconnected)foreach(var member in Members(board))
        {
            var anchor=Anchor(board,member.Key);
            if(anchor is null){deferred=true;continue;}
            loans.TryGetValue(member.Key,out var loan);
            if(loan is not null&&!Owns(member,loan))loan=null;
            candidates.Add((board,member,anchor,loan));
        }
        if(target.RootItems.Count+candidates.Count(row=>row.Member.Item is not null)>4096||
            target.Boxes.Count+candidates.Count(row=>row.Member.Folder is not null)>100||
            DesktopCards.Items(target).Count()+candidates.Count(row=>row.Member.Card is not null)>64)
            throw new CapacityException("主屏文件、卡片或大文件夹数量已达容量上限。");
        if(settings.Loans.Count+candidates.Count(row=>row.Loan is null)>MaximumLoans)throw new CapacityException("临时副屏记录已达上限。");
        var slots=PlanTemporarySlots(state,target,candidates.Select(row=>(row.Member.W,row.Member.H)).ToArray());
        int overflow=slots.Count(slot=>slot.PageId!=target.ActivePageId);
        for(int index=0;index<candidates.Count;index++)
        {
            var row=candidates[index];var slot=slots[index];
            var loan=row.Loan;
            if(loan is null)
            {
                loan=new(){Token=Guid.NewGuid().ToString("N"),Target=row.Member.Item?.Target??"",ContentKey=row.Member.Item is null?row.Member.Key:null,
                    OriginBoardId=row.Board.Id,OriginHardware=state.Displays?.SingleOrDefault(display=>display.Id==row.Board.Id)?.Hardware??"",Origin=row.Anchor,
                    FolderBrowseOrder=row.Member.Folder is {} folder?state.Displays?.SingleOrDefault(display=>display.Id==row.Board.Id)?.BrowseOrders?.GetValueOrDefault(folder.Id)?.ToList():null};
                settings.Loans.Add(loan);if(row.Member.Item is {} item)item.MonitorLoanToken=loan.Token;
                else state.SchemaVersion=Math.Max(ContentLayoutVersion,state.SchemaVersion);
            }
            Remove(row.Board,row.Member);Add(target,row.Member);
            target.Pages!.Single(page=>page.Id==slot.PageId).Grid.Placements.Add(row.Member.Key,slot.Rect);
            loan.BorrowerBoardId=target.Id;loan.Borrower=slot;affected.Add(row.Board.Id);affected.Add(target.Id);
        }
        foreach(var source in candidates.Select(row=>row.Board).Distinct())DesktopGridActions.ReconcileBoard(source);
        CleanupTemporaryPages(state);DesktopDisplayRecovery.SyncMemberOrders(state,affected);
        return(candidates.Count,returned,deferred,overflow);
    }
    private static List<DesktopMonitorAnchor> PlanTemporarySlots(LayoutState state,Board target,IReadOnlyList<(int W,int H)> sizes)
    {
        var result=new List<DesktopMonitorAnchor>();
        if(sizes.Count==0)return result;
        var pages=target.Pages!;var template=target.Grid!;
        if(sizes.Any(size=>size.W>template.Columns||size.H>template.Rows))
            throw new CapacityException("主屏网格放不下副屏卡片或大文件夹，原尺寸和布局已保留，请先调整主屏网格。");
        void Fill(DesktopPage page)
        {
            var source=page.Grid;
            if(source.Columns<1||source.Rows<1)throw new LayoutEditException("主屏网格无效，原布局已保留。");
            foreach(var rect in source.Placements.Values)
                if(rect.X<0||rect.Y<0||rect.W<=0||rect.H<=0||rect.X>source.Columns-rect.W||rect.Y>source.Rows-rect.H)
                    throw new LayoutEditException("主屏位置越界，原布局已保留。");
            var grid=new DesktopGrid{Columns=source.Columns,Rows=source.Rows,Placements=new(source.Placements,StringComparer.Ordinal)};
            while(result.Count<sizes.Count)
            {
                var size=sizes[result.Count];
                if(size==(1,1))
                {
                    int count=0;while(result.Count+count<sizes.Count&&sizes[result.Count+count]==(1,1))count++;
                    // Keep one interval sweep for contiguous icons even on a huge grid.
                    var cells=DesktopGridSearch.Cells(grid,count).ToArray();
                    foreach(var cell in cells){grid.Placements.Add("monitor-plan:"+result.Count,cell);result.Add(new(){PageId=page.Id,Rect=cell});}
                    if(cells.Length<count)break;
                }
                else
                {
                    var slot=DesktopGridActions.FindFree(grid,size.W,size.H);if(slot is null)break;
                    grid.Placements.Add("monitor-plan:"+result.Count,slot);result.Add(new(){PageId=page.Id,Rect=slot});
                }
            }
        }
        // Overflow follows the active page. Earlier user pages are never backfilled.
        foreach(var page in pages.SkipWhile(page=>page.Id!=target.ActivePageId).ToArray())
        {Fill(page);if(result.Count==sizes.Count)return result;}
        while(result.Count<sizes.Count)
        {
            if(pages.Count>=DesktopPages.MaximumPages)throw new CapacityException("主屏页面已达上限。");
            var page=new DesktopPage{Grid=new(){Columns=template.Columns,Rows=template.Rows,Bounded=true,NativeInitialized=true}};
            pages.Add(page);
            if(!target.Paged&&!state.MonitorLayout!.UnpagedBoards.Contains(target.Id))state.MonitorLayout!.UnpagedBoards.Add(target.Id);
            target.Paged=true;state.MonitorLayout!.TemporaryPages.Add(new(){BoardId=target.Id,PageId=page.Id});Fill(page);
        }
        return result;
    }
    private static bool ExactOrigin(LayoutState state,DesktopMonitorLoan loan,IReadOnlyList<Display> screens)
    {
        var matches=screens.Where(screen=>screen.Id==loan.OriginBoardId).ToArray();
        if(matches.Length!=1)return false;
        var screen=matches[0];
        if(loan.OriginHardware.Length>0)
            return screen.HardwareIdentity==loan.OriginHardware&&screens.Count(row=>row.HardwareIdentity==loan.OriginHardware)==1;
        // A unique exact interface ID is still usable on monitors without a serial.
        // A known hardware identity is never inferred from the remembered record.
        return state.Displays?.Any(record=>record.Id==loan.OriginBoardId&&record.Hardware.Length>0&&
            screen.HardwareIdentity.Length>0&&record.Hardware!=screen.HardwareIdentity)!=true;
    }
    private static bool Return(LayoutState state,DesktopMonitorLoan loan,HashSet<string> affected)
    {
        var origin=state.Boards.SingleOrDefault(board=>board.Id==loan.OriginBoardId);
        var borrower=state.Boards.SingleOrDefault(board=>board.Id==loan.BorrowerBoardId);
        var member=borrower is null?null:Find(borrower,loan);
        if(origin is null||borrower is null||member is null)return false;
        if(!ReferenceEquals(origin,borrower)&&
            (member.Item is not null&&origin.RootItems.Count>=4096||member.Folder is not null&&origin.Boxes.Count>=100||member.Card is not null&&DesktopCards.Items(origin).Count()>=64))return false;
        if(loan.Origin.Rect.W!=member.W||loan.Origin.Rect.H!=member.H)return false;
        if(!loan.Origin.Unplaced)
        {
            var grid=Grid(origin,loan.Origin);
            if(grid is null||!DesktopGridActions.CanFit(grid,loan.Origin.Rect,ReferenceEquals(origin,borrower)?member.Key:null))return false;
        }
        Remove(borrower,member);Add(origin,member);
        if(loan.Origin.Unplaced)origin.Unplaced.Add(member.Key,loan.Origin.Rect);
        else Grid(origin,loan.Origin)!.Placements.Add(member.Key,loan.Origin.Rect);
        if(member.Item is {} item)item.MonitorLoanToken=null;
        if(member.Folder is {} folder&&loan.FolderBrowseOrder is {} order&&state.Displays?.SingleOrDefault(display=>display.Id==origin.Id) is {} memory)
            (memory.BrowseOrders??=new(StringComparer.Ordinal))[folder.Id]=order.ToList();
        state.MonitorLayout!.Loans.Remove(loan);affected.Add(origin.Id);affected.Add(borrower.Id);
        return true;
    }
    private static DesktopGrid? Grid(Board board,DesktopMonitorAnchor anchor)=>
        anchor.PageId is null?(board.Pages is null?board.Grid:null):board.Pages?.SingleOrDefault(page=>page.Id==anchor.PageId)?.Grid;
    private static DesktopMonitorAnchor? Anchor(Board board,string key)
    {
        if(board.Unplaced.TryGetValue(key,out var unplaced))return new(){Unplaced=true,Rect=unplaced};
        if(board.Pages is {} pages)
        {
            var matches=pages.Where(page=>page.Grid.Placements.ContainsKey(key)).ToArray();
            return matches.Length==1?new(){PageId=matches[0].Id,Rect=matches[0].Grid.Placements[key]}:null;
        }
        return board.Grid?.Placements.TryGetValue(key,out var rect)==true?new(){Rect=rect}:null;
    }
    public static void ReconcileMembership(LayoutState before,LayoutState after)
    {
        var metadata=after.MonitorLayout;
        if(metadata is null)return;
        var byToken=new Dictionary<string,(Board Board,DesktopItem Item)>(StringComparer.Ordinal);
        foreach(var board in after.Boards)foreach(var item in board.RootItems)
            if(item.MonitorLoanToken is {} token&&!byToken.TryAdd(token,(board,item)))throw new LayoutEditException("临时文件图标身份重复，原布局已保留。");
        var ended=new HashSet<string>(StringComparer.Ordinal);
        foreach(var loan in metadata.Loans)
        {
            var borrower=after.Boards.SingleOrDefault(board=>board.Id==loan.BorrowerBoardId);
            var member=borrower is null?null:Find(borrower,loan);
            if(!after.Boards.Any(board=>board.Id==loan.OriginBoardId)||member is null)
            {ended.Add(loan.Token);continue;}
            if(Anchor(borrower!,member.Key) is {} anchor)loan.Borrower=anchor;
        }
        metadata.Loans.RemoveAll(loan=>ended.Contains(loan.Token));
        var live=metadata.Loans.Select(loan=>loan.Token).ToHashSet(StringComparer.Ordinal);
        foreach(var board in after.Boards)
        {
            foreach(var item in board.RootItems)if(item.MonitorLoanToken is {} token&&!live.Contains(token))item.MonitorLoanToken=null;
            foreach(var item in board.Boxes.SelectMany(box=>box.Items))item.MonitorLoanToken=null;
        }
        CleanupTemporaryPages(after);
    }
    public static void Rename(LayoutState state,string source,string destination)
    {
        if(state.MonitorLayout is null)return;
        foreach(var loan in state.MonitorLayout.Loans.Where(loan=>StringComparer.OrdinalIgnoreCase.Equals(loan.Target,source)))loan.Target=destination;
    }
    internal static void RebindDisplay(LayoutState state,string source,string destination)
    {
        if(state.MonitorLayout is not {} metadata)return;
        foreach(var loan in metadata.Loans){if(loan.OriginBoardId==source)loan.OriginBoardId=destination;if(loan.BorrowerBoardId==source)loan.BorrowerBoardId=destination;}
        foreach(var page in metadata.TemporaryPages)if(page.BoardId==source)page.BoardId=destination;
        for(int index=0;index<metadata.UnpagedBoards.Count;index++)if(metadata.UnpagedBoards[index]==source)metadata.UnpagedBoards[index]=destination;
    }
    private static void CleanupTemporaryPages(LayoutState state)
    {
        if(state.MonitorLayout is not {} metadata)return;
        var borrowedByBoard=metadata.TemporaryPages.Count==0?new Dictionary<string,HashSet<string>>(StringComparer.Ordinal):metadata.Loans
            .GroupBy(loan=>loan.BorrowerBoardId,StringComparer.Ordinal).ToDictionary(group=>group.Key,group=>group.Select(Key).ToHashSet(StringComparer.Ordinal),StringComparer.Ordinal);
        foreach(var mark in metadata.TemporaryPages.ToArray())
        {
            var board=state.Boards.SingleOrDefault(board=>board.Id==mark.BoardId);
            var page=board?.Pages?.SingleOrDefault(page=>page.Id==mark.PageId);
            if(board is null||page is null){metadata.TemporaryPages.Remove(mark);continue;}
            var borrowed=borrowedByBoard.GetValueOrDefault(board.Id);
            if(page.Grid.Placements.Keys.Any(key=>borrowed?.Contains(key)!=true)){metadata.TemporaryPages.Remove(mark);continue;}
            if(page.Grid.Placements.Count==0&&board.Pages!.Count>1&&board.ActivePageId!=page.Id)
            {board.Pages.Remove(page);metadata.TemporaryPages.Remove(mark);}
        }
        foreach(string id in metadata.UnpagedBoards.ToArray())
        {
            var board=state.Boards.SingleOrDefault(board=>board.Id==id);
            if(board is null){metadata.UnpagedBoards.Remove(id);continue;}
            if(board.Pages?.Count==1){board.Paged=false;metadata.UnpagedBoards.Remove(id);}
            else if(!metadata.TemporaryPages.Any(mark=>mark.BoardId==id))metadata.UnpagedBoards.Remove(id);
        }
    }
    public static void Validate(LayoutState state)
    {
        var tokenOwners=new Dictionary<string,(Board Board,DesktopItem Item)>(StringComparer.Ordinal);
        foreach(var board in state.Boards)
        {
            foreach(var item in board.RootItems)if(item.MonitorLoanToken is {} token)
            {
                if(token.Length!=32||!token.All(Uri.IsHexDigit)||!tokenOwners.TryAdd(token,(board,item)))throw new InvalidDataException("临时文件图标身份无效或重复。");
            }
            if(board.Boxes.SelectMany(box=>box.Items).Any(item=>item.MonitorLoanToken is not null))throw new InvalidDataException("收纳内容不能持有临时屏幕身份。");
        }
        if(state.MonitorLayout is not {} metadata)
        {if(tokenOwners.Count>0)throw new InvalidDataException("临时文件图标缺少恢复记录。");return;}
        if(state.SchemaVersion<LayoutVersion||metadata.Mode is not (Recovery or Windows)||metadata.Loans is null||metadata.Loans.Count>MaximumLoans||
            metadata.TemporaryPages is null||metadata.TemporaryPages.Count>8192||metadata.UnpagedBoards is null||metadata.UnpagedBoards.Count>64||
            metadata.UnpagedBoards.Distinct(StringComparer.Ordinal).Count()!=metadata.UnpagedBoards.Count||metadata.UnpagedBoards.Any(id=>!state.Boards.Any(board=>board.Id==id))||(metadata.Mode==Recovery&&metadata.Loans.Count>0))throw new InvalidDataException("副屏文件图标记录无效。");
        var tokens=new HashSet<string>(StringComparer.Ordinal);var keys=new HashSet<string>(StringComparer.Ordinal);int itemLoans=0;
        foreach(var loan in metadata.Loans)
        {
            if(loan is null||loan.Token is not {Length:32}||!loan.Token.All(Uri.IsHexDigit)||!tokens.Add(loan.Token)||
                loan.Target is null||loan.Target.Length>32768||loan.ContentKey is {Length:>160}||
                (loan.ContentKey is null?string.IsNullOrWhiteSpace(loan.Target):
                 state.SchemaVersion<ContentLayoutVersion||loan.Target.Length!=0||!(loan.ContentKey.StartsWith("card:",StringComparison.Ordinal)||loan.ContentKey.StartsWith("folder:",StringComparison.Ordinal)))||
                !keys.Add(Key(loan))||!state.Boards.Any(board=>board.Id==loan.OriginBoardId)||loan.OriginHardware is null||loan.OriginHardware.Length>80||
                !ValidAnchor(loan.Origin)||!ValidAnchor(loan.Borrower)||
                (loan.FolderBrowseOrder is {} browse&&(loan.ContentKey?.StartsWith("folder:",StringComparison.Ordinal)!=true||browse.Count>2000||
                 browse.Any(key=>string.IsNullOrWhiteSpace(key)||key.Length>160)||browse.Distinct(StringComparer.Ordinal).Count()!=browse.Count)))
                throw new InvalidDataException("副屏内容归属与恢复记录不一致。");
            var borrower=state.Boards.SingleOrDefault(board=>board.Id==loan.BorrowerBoardId);
            var member=borrower is null?null:Find(borrower,loan);
            if(member is null||loan.Borrower.Rect.W!=member.W||loan.Borrower.Rect.H!=member.H||
                (loan.ContentKey is null&&(loan.Origin.Rect.W!=1||loan.Origin.Rect.H!=1)))
                throw new InvalidDataException("副屏内容归属与恢复记录不一致。");
            if(loan.ContentKey is null)itemLoans++;
        }
        if(tokenOwners.Count!=itemLoans)throw new InvalidDataException("临时文件图标有未记录的身份。");
        var pages=new HashSet<string>(StringComparer.Ordinal);
        foreach(var page in metadata.TemporaryPages)
            if(page is null||!state.Boards.Any(board=>board.Id==page.BoardId)||string.IsNullOrWhiteSpace(page.PageId)||page.PageId.Length>160||!pages.Add(page.BoardId+"\n"+page.PageId))
                throw new InvalidDataException("副屏临时页面记录无效。");
    }
    private static bool ValidAnchor(DesktopMonitorAnchor? anchor)=>anchor?.Rect is {W:>0,H:>0,X:>=0,Y:>=0}&&
        (anchor.PageId is null||!string.IsNullOrWhiteSpace(anchor.PageId)&&anchor.PageId.Length<=160);
    private static void Install(LayoutState state,LayoutState planned)
    {
        foreach(var next in planned.Boards)
        {
            var current=state.Boards.Single(board=>board.Id==next.Id);
            if(JsonSerializer.Serialize(current,StateStore.Json)==JsonSerializer.Serialize(next,StateStore.Json))continue;
            current.RootItems=next.RootItems;current.Boxes=next.Boxes;current.Cards=next.Cards;current.Pages=next.Pages;current.LegacyGrid=next.LegacyGrid;
            current.Unplaced=next.Unplaced;current.Paged=next.Paged;current.ActivePageId=next.ActivePageId;
            foreach(var item in current.Boxes.SelectMany(box=>box.Items))item.MonitorLoanToken=null;
        }
        foreach(var current in state.Displays??[])
        {
            var next=planned.Displays?.SingleOrDefault(display=>display.Id==current.Id);
            if(next is null)continue;
            if(!current.Order.SequenceEqual(next.Order))current.Order=next.Order;
            if(JsonSerializer.Serialize(current.BrowseOrders,StateStore.Json)!=JsonSerializer.Serialize(next.BrowseOrders,StateStore.Json))current.BrowseOrders=next.BrowseOrders;
        }
        state.MonitorLayout=planned.MonitorLayout;state.SchemaVersion=planned.SchemaVersion;
    }
}
