using System.IO;
using System.Text.Json;
namespace MagicCommunity;

public sealed class DesktopIconGridSettings
{
    public int Columns{get;set;}=14;
    public int Rows{get;set;}=9;
    public int RefWidth{get;set;}
    public int RefHeight{get;set;}
    public string ColumnSide{get;set;}="split";
    public string RowSide{get;set;}="split";
    public DesktopIconGridSettings Copy()=>new(){Columns=Columns,Rows=Rows,RefWidth=RefWidth,RefHeight=RefHeight,ColumnSide=ColumnSide,RowSide=RowSide};
    internal void Validate(){if(Columns<1||Rows<1||RefWidth is <1 or >131072||RefHeight is <1 or >131072||ColumnSide is not ("split" or "left" or "right")||RowSide is not ("split" or "top" or "bottom"))throw new InvalidDataException("桌面图标设置无效。");}
}
public sealed class DesktopSortSettings
{
    public string Mode{get;set;}="custom";
    public bool Descending{get;set;}
    internal void Validate(){if(Mode is not ("custom" or "name" or "size" or "type" or "modified"))throw new InvalidDataException("排序方式无效。");}
}
public readonly record struct DesktopGridInsets(double Left,double Top,double Right,double Bottom);
public sealed record DesktopDockFootprint(bool Enabled,string Edge,double Thickness)
{
    public static readonly DesktopDockFootprint None=new(false,"Bottom",0);
    public DesktopGridInsets Insets(Display display,double scale)
    {
        if(!Enabled)return default;
        double left=display.PixelWidth>0?display.PixelX:display.X,top=display.PixelHeight>0?display.PixelY:display.Y;
        double right=left+(display.PixelWidth>0?display.PixelWidth:display.Width),bottom=top+(display.PixelHeight>0?display.PixelHeight:display.Height);
        double amount=Thickness*scale;
        return Edge switch{
            "Left"=>new(Math.Max(0,left+amount-display.X)/scale,0,0,0),
            "Right"=>new(0,0,Math.Max(0,display.X+display.Width-(right-amount))/scale,0),
            "Top"=>new(0,Math.Max(0,top+amount-display.Y)/scale,0,0),
            _=>new(0,0,0,Math.Max(0,display.Y+display.Height-(bottom-amount))/scale)};
    }
}
public static class DesktopGridLayout
{
    public const double MinimumCell=56,Edge=24,VerticalEdge=8; // Readability recommendation only.
    internal static int Count(double value)=>!double.IsFinite(value)?throw new LayoutEditException("网格数量无效。"):(int)Math.Clamp(value,1,(double)int.MaxValue);
    public static (int Width,int Height) Physical(Display display)=>(display.PixelWidth>0?display.PixelWidth:display.Width,display.PixelHeight>0?display.PixelHeight:display.Height);
    public static (int Width,int Height) Used(Board board)
    {
        var all=DesktopPages.Grids(board).SelectMany(g=>g.Placements.Values).ToArray();
        return(all.Select(r=>r.X+r.W).DefaultIfEmpty(1).Max(),all.Select(r=>r.Y+r.H).DefaultIfEmpty(1).Max());
    }
    public static DesktopIconGridSettings Settings(Board board,Display display)
    {
        if(board.IconGrid is {} settings)return settings.Copy();
        var physical=Physical(display);
        return new(){Columns=board.Grid?.Columns??14,Rows=board.Grid?.Rows??9,RefWidth=physical.Width,RefHeight=physical.Height};
    }
    public static AccessoryProjection Project(Board board,Display display,double scale,DesktopDockFootprint? dock=null,DesktopIconGridSettings? draft=null,bool protectAnchors=true,double preferredCell=UnifiedDesktopGrid.Cell)
    {
        if(!double.IsFinite(scale)||scale is <.5 or >8)throw new LayoutEditException("屏幕缩放比例无效。");
        var settings=draft??Settings(board,display);settings.Validate();
        var physical=Physical(display);
        var inset=(dock??DesktopDockFootprint.None).Insets(display,scale);
        double width=Math.Max(1,display.Width/scale-inset.Left-inset.Right),height=Math.Max(1,display.Height/scale-inset.Top-inset.Bottom);
        bool adaptive=!display.Primary&&board.IconGrid is null&&draft is null;
        int columns=settings.Columns,rows=settings.Rows;
        if(adaptive){
            if(!double.IsFinite(preferredCell)||preferredCell<=0)throw new LayoutEditException("参考网格大小无效。");
            columns=Count(Math.Floor(Math.Max(1,width-2*Edge)/preferredCell));
            rows=Count(Math.Floor(Math.Max(1,height-2*VerticalEdge)/preferredCell));
            // A large card still needs its own span; this is a content constraint,
            // not a fixed minimum number of rows/columns on a secondary display.
            var sizes=DesktopGridActions.Expected(board).Values;
            columns=Math.Max(columns,sizes.Select(size=>size.W).DefaultIfEmpty(1).Max());
            rows=Math.Max(rows,sizes.Select(size=>size.H).DefaultIfEmpty(1).Max());
        }
        if(draft is null&&board.IconGrid is not null){
            columns=Count(Math.Round((double)physical.Width/settings.RefWidth*columns,MidpointRounding.AwayFromZero));
            rows=Count(Math.Round((double)physical.Height/settings.RefHeight*rows,MidpointRounding.AwayFromZero));
        }
        int wantedColumns=columns,wantedRows=rows;
        if(protectAnchors&&!adaptive){var used=Used(board);columns=Math.Max(columns,used.Width);rows=Math.Max(rows,used.Height);}
        double cell=Math.Min(Math.Max(1,width-2*Edge)/columns,Math.Max(1,height-2*VerticalEdge)/rows);
        if(cell>=1)cell=Math.Floor(cell);
        if(adaptive)cell=Math.Min(cell,preferredCell);
        string notice=columns!=wantedColumns||rows!=wantedRows?$"当前分辨率建议 {wantedColumns} 列 × {wantedRows} 行；为保留已有位置，继续显示 {columns} 列 × {rows} 行。":"";
        if(cell<MinimumCell)notice="当前网格较密，图标将缩小显示。";
        return new((inset.Left+(width-columns*cell)/2)*scale,(inset.Top+(height-rows*cell)/2)*scale,cell*scale,cell*scale,scale,columns,rows)
            {WorkspaceWidth=width,WorkspaceHeight=height,Notice=notice,DockInsets=inset,AdaptiveSecondary=adaptive};
    }
    public static void ResizeAdaptiveSecondary(Board board,AccessoryProjection projection)
    {
        if(!projection.AdaptiveSecondary||board.IconGrid is not null)throw new LayoutEditException("仅自动副屏网格可以自适应重排。");
        if(board.Pages is null)throw new LayoutEditException("副屏网格尚未初始化。");
        foreach(var grid in DesktopPages.Grids(board)){grid.Columns=projection.Columns;grid.Rows=projection.Rows;grid.Bounded=true;grid.NativeInitialized=true;grid.FoldersOnly=false;}
        // Reconcile preserves valid anchors and page IDs. Only overflow moves;
        // additional pages keep content reachable when a rotated display shrinks.
        DesktopPages.Reconcile(board);
        if(board.Unplaced.Count>0){board.Paged=true;DesktopPages.Reconcile(board);}
    }
    public static void ResizeWithoutMoving(Board board,AccessoryProjection projection)
    {
        // Geometry changes never use Free() to relocate existing anchors.
        var grids=DesktopPages.Grids(board).ToArray();
        if(grids.Any(grid=>grid.Placements.Values.Any(r=>r.X<0||r.Y<0||r.X+r.W>projection.Columns||r.Y+r.H>projection.Rows)))throw new LayoutEditException("新工作区装不下原位置，已保留原布局。");
        foreach(var grid in grids){grid.Columns=projection.Columns;grid.Rows=projection.Rows;grid.Bounded=true;grid.NativeInitialized=true;grid.FoldersOnly=false;}
    }
    public static int Shift(int delta,string side)=>side is "left" or "top"?delta:side=="split"?delta/2:0;
    internal static string Stamp(Board board)=>JsonSerializer.Serialize(board,StateStore.Json);
    internal static Board Copy(Board board)=>JsonSerializer.Deserialize<Board>(JsonSerializer.SerializeToUtf8Bytes(board,StateStore.Json),StateStore.Json)!;
}
internal sealed class DesktopLayoutUndo
{
    private sealed record Entry(string Board,byte[] Before,byte[] After,string? Page,int Bytes);
    private readonly List<Entry> entries=[];
    private int bytes;
    private const int Limit=4*1024*1024;
    // Preserve the previous UTF-16 budget and history depth, including for non-ASCII names.
    private static int Cost(byte[] a,byte[] b) => checked(2*(System.Text.Encoding.UTF8.GetCharCount(a)+System.Text.Encoding.UTF8.GetCharCount(b)));
    private byte[] Previous(Board board)
    {
        var bytes=board.UndoSnapshot(board.ActivePageId);
        return entries.LastOrDefault() is {} last && bytes.AsSpan().SequenceEqual(last.After) ? last.After : bytes;
    }
    internal void CheckSize(Board board,Board after){if(Cost(board.UndoSnapshot(board.ActivePageId),after.UndoSnapshot(after.ActivePageId))>Limit)throw new LayoutEditException("布局过大，无法保留本次撤销快照；原布局未改动。");}
    internal void Push(Board before,Board after){
        var a=Previous(before);
        var b=after.UndoSnapshot(after.ActivePageId);
        int size=Cost(a,b);
        if(size>Limit)throw new InvalidOperationException("Undo snapshot exceeds checked bound.");
        while(entries.Count>0&&(entries.Count>=8||bytes+size>Limit)){bytes-=entries[0].Bytes;entries.RemoveAt(0);}
        entries.Add(new(after.Id,a,b,after.ActivePageId,size));bytes+=size;
    }
    internal bool CanUndo(Board board)=>entries.LastOrDefault() is {} e&&e.Board==board.Id&&
        board.UndoSnapshot(e.Page).AsSpan().SequenceEqual(e.After);
    internal bool Undo(AppController controller,string boardId){
        var current=controller.State.Boards.Single(b=>b.Id==boardId);if(!CanUndo(current))return false;
        var entry=entries[^1];var previous=JsonSerializer.Deserialize<Board>(entry.Before,StateStore.Json)!;
        if(previous.Pages?.Any(p=>p.Id==current.ActivePageId)==true)previous.ActivePageId=current.ActivePageId;
        controller.Commit(state=>{int i=state.Boards.FindIndex(b=>b.Id==boardId);state.Boards[i]=previous;}, "已撤销上次桌面布局操作。");
        entries.RemoveAt(entries.Count-1);bytes-=entry.Bytes;return true;
    }
}
internal sealed class DesktopGridEditSession
{
    private readonly AppController controller;
    private readonly DesktopLayoutUndo undo;
    private readonly Dictionary<string,Session> sessions=new(StringComparer.Ordinal);
    private sealed record Session(string Id,Board Before,int Columns,int Rows,string PreviewPage,bool Primary,BarSizingPreferences BeforeSizing,BarSizingPreferences Sizing);
    internal DesktopGridEditSession(AppController controller,DesktopLayoutUndo undo){this.controller=controller;this.undo=undo;}
    private static int ReadCount(JsonElement request,string key,int fallback){
        if(!request.TryGetProperty(key,out var value))return fallback;
        if(value.ValueKind!=JsonValueKind.Number||!value.TryGetInt32(out int count)||count<1)throw new LayoutEditException("请输入正整数。");
        return count;
    }
    internal object Handle(string boardId,Display display,double scale,DesktopDockFootprint dock,JsonElement request,AccessoryProjection? initialProjection=null,BarSizingPreferences? initialSizing=null)
    {
        string action=request.GetProperty("action").GetString()??"";
        var current=controller.State.Boards.Single(b=>b.Id==boardId);
        string token=request.TryGetProperty("editId",out var id)?id.GetString()??"":"";
        if(action=="begin"){
            if(controller.Store.ReadOnly||controller.Collections.IsBusy)throw new LayoutEditException("当前布局暂时不可编辑。");
            var projection=initialProjection??DesktopGridLayout.Project(current,display,scale,dock);
            var sizing=BarSizingPreferences.From(CommunityPreferences.Load(controller.Root),initialSizing);
            var session=new Session(Guid.NewGuid().ToString("N"),DesktopGridLayout.Copy(current),projection.Columns,projection.Rows,current.ActivePageId??"",display.Primary,sizing,sizing);
            sessions[boardId]=session;token=session.Id;
        }
        if(!sessions.TryGetValue(boardId,out var active)||active.Id!=token)throw new LayoutEditException("桌面编辑会话已变化，请重新打开。");
        if(action=="cancel"){sessions.Remove(boardId);return new{closed=true};}
        if(action is not ("begin" or "update" or "commit"))throw new InvalidDataException("未知桌面图标设置操作。");
        var pendingSizing=BarSizingPreferences.Read(request,active.Sizing,active.Primary);
        active=active with{Sizing=pendingSizing};sessions[boardId]=active;
        bool sizingStale=display.Primary!=active.Primary||BarSizingPreferences.From(CommunityPreferences.Load(controller.Root),initialSizing)!=active.BeforeSizing;
        bool stale=sizingStale||DesktopGridLayout.Stamp(current)!=DesktopGridLayout.Stamp(active.Before);
        var settings=DesktopGridLayout.Settings(active.Before,display);
        var physical=DesktopGridLayout.Physical(display);settings.RefWidth=physical.Width;settings.RefHeight=physical.Height;
        settings.Columns=ReadCount(request,"columns",active.Columns);
        settings.Rows=ReadCount(request,"rows",active.Rows);
        if(request.TryGetProperty("columnSide",out var columnSide))settings.ColumnSide=columnSide.GetString()??"";
        if(request.TryGetProperty("rowSide",out var rowSide))settings.RowSide=rowSide.GetString()??"";
        settings.Validate();
        var draft=DesktopGridLayout.Copy(active.Before);
        int dx=DesktopGridLayout.Shift(settings.Columns-active.Columns,settings.ColumnSide),dy=DesktopGridLayout.Shift(settings.Rows-active.Rows,settings.RowSide);
        int overflow=0,extentX=0,extentY=0,pageIndex=0;string warningPage="";
        foreach(var grid in DesktopPages.Grids(draft)){
            string thisPage=draft.Pages?[pageIndex].Id??draft.ActivePageId??"";pageIndex++;
            grid.Columns=settings.Columns;grid.Rows=settings.Rows;
            foreach(var key in grid.Placements.Keys.ToArray()){
                var rect=grid.Placements[key] with{X=grid.Placements[key].X+dx,Y=grid.Placements[key].Y+dy};grid.Placements[key]=rect;
                extentX=Math.Max(extentX,rect.X+rect.W);extentY=Math.Max(extentY,rect.Y+rect.H);
                if(rect.X<0||rect.Y<0||rect.X+rect.W>settings.Columns||rect.Y+rect.H>settings.Rows){overflow++;if(warningPage.Length==0||thisPage==active.PreviewPage)warningPage=thisPage;}
            }
        }
        if(!stale&&warningPage.Length>0){active=active with{PreviewPage=warningPage};sessions[boardId]=active;}
        if(draft.Pages?.Any(p=>p.Id==active.PreviewPage)==true)draft.ActivePageId=active.PreviewPage;
        int previewIndex=Math.Max(0,draft.Pages?.FindIndex(p=>p.Id==draft.ActivePageId)??0);
        var p=DesktopGridLayout.Project(draft,display,scale,dock,settings,false);
        string warning=stale?(sizingStale?"栏尺寸已在其它窗口修改，请取消后重新打开设置。":"桌面内容或页面已变化，请取消后重新打开设置。"):overflow>0?$"有 {overflow} 项超出网格，已有项目至少占用到 {extentX} 列 × {extentY} 行；请增大行列或取消整理。":"";
        bool canCommit=!stale&&overflow==0;
        if(action=="commit"){
            if(!canCommit)throw new LayoutEditException(warning);draft.IconGrid=settings.Copy();undo.CheckSize(current,draft);
            active.Sizing.Commit(controller,active.BeforeSizing,()=>controller.Commit(state=>{
                var target=state.Boards.Single(b=>b.Id==boardId);
                if(DesktopGridLayout.Stamp(target)!=DesktopGridLayout.Stamp(active.Before))throw new LayoutEditException("桌面已变化，原布局保留。");
                target.ActivePageId=draft.ActivePageId;target.IconGrid=settings.Copy();state.SchemaVersion=Math.Max(settings.Columns>128||settings.Rows>128?DesktopGrid.LayoutVersion:7,state.SchemaVersion);
                var grids=DesktopPages.Grids(target).ToArray();var source=DesktopPages.Grids(draft).ToArray();
                for(int i=0;i<grids.Length;i++){grids[i].Columns=settings.Columns;grids[i].Rows=settings.Rows;grids[i].Placements=new(source[i].Placements,StringComparer.Ordinal);}
                DesktopGridActions.Validate(target);
            },$"已保存桌面与栏尺寸：{settings.Columns} 列 × {settings.Rows} 行"),initialSizing);
            undo.Push(active.Before,controller.State.Boards.Single(b=>b.Id==boardId));sessions.Remove(boardId);return new{closed=true,saved=true};
        }
        int maxColumns=int.MaxValue,maxRows=int.MaxValue;
        double cell=p.StepX/scale;
        int fillColumns=Math.Max(settings.Columns,DesktopGridLayout.Count(Math.Floor(Math.Max(1,p.WorkspaceWidth-48)/cell)));
        return new{editId=active.Id,primaryDisplay=active.Primary,barSizing=active.Sizing.ForDisplay(active.Primary),columns=settings.Columns,rows=settings.Rows,baseColumns=active.Columns,baseRows=active.Rows,columnSide=settings.ColumnSide,rowSide=settings.RowSide,
            maxColumns,maxRows,minColumns=1,minRows=1,cell,icon=cell*44/96,font=Math.Max(8.5,cell*12/96),
            workspaceWidth=p.WorkspaceWidth,workspaceHeight=p.WorkspaceHeight,scale,physicalWidth=physical.Width,physicalHeight=physical.Height,
            paddingX=(p.WorkspaceWidth-settings.Columns*cell)/2,paddingY=(p.WorkspaceHeight-settings.Rows*cell)/2,
            nextColumnCell=Math.Floor(Math.Min((p.WorkspaceWidth-48)/((double)settings.Columns+1),(p.WorkspaceHeight-16)/settings.Rows)),nextRowCell=Math.Floor(Math.Min((p.WorkspaceWidth-48)/settings.Columns,(p.WorkspaceHeight-16)/((double)settings.Rows+1))),
            pageId=draft.ActivePageId,pageIndex=previewIndex+1,warningPageId=stale?"":warningPage,
            usedColumns=extentX,usedRows=extentY,pageCount=DesktopPages.Grids(draft).Count(),overflow,canCommit,warning,fillColumns,
            projection=new{originX=p.OriginX/scale,originY=p.OriginY/scale,stepX=cell,stepY=cell},
            placements=draft.Grid!.Placements.Select(v=>new{key=v.Key,x=v.Value.X,y=v.Value.Y,w=v.Value.W,h=v.Value.H}).ToArray()};
    }
    internal Board View(Board original){
        if(!sessions.TryGetValue(original.Id,out var edit)||edit.PreviewPage==original.ActivePageId||DesktopGridLayout.Stamp(original)!=DesktopGridLayout.Stamp(edit.Before)||original.Pages?.Any(p=>p.Id==edit.PreviewPage)!=true)return original;
        var view=DesktopGridLayout.Copy(original);view.ActivePageId=edit.PreviewPage;return view;
    }
    internal void Clear()=>sessions.Clear();
}
