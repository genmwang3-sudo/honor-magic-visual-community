namespace MagicCommunity;

// All editing coordinates are physical desktop pixels, including negatives.
// The model has no screen, registry, clipboard, window or file access.
internal readonly record struct SnipPoint(double X,double Y);
internal readonly record struct SnipRect(int X,int Y,int Width,int Height)
{
    internal int Right=>checked(X+Width);
    internal int Bottom=>checked(Y+Height);
    internal bool Contains(SnipPoint p)=>p.X>=X&&p.X<Right&&p.Y>=Y&&p.Y<Bottom;
    internal bool Contains(SnipRect r)=>r.Width>0&&r.Height>0&&r.X>=X&&r.Y>=Y&&(long)r.X+r.Width<=Right&&(long)r.Y+r.Height<=Bottom;
    internal SnipPoint Clamp(SnipPoint p)=>new(Math.Clamp(p.X,X,Right-1),Math.Clamp(p.Y,Y,Bottom-1));
    internal static SnipRect Drag(SnipPoint a,SnipPoint b,SnipRect bounds)
    {
        a=bounds.Clamp(a);b=new(Math.Clamp(b.X,bounds.X,bounds.Right),Math.Clamp(b.Y,bounds.Y,bounds.Bottom));
        int x=Math.Clamp((int)Math.Floor(Math.Min(a.X,b.X)),bounds.X,bounds.Right-1);
        int y=Math.Clamp((int)Math.Floor(Math.Min(a.Y,b.Y)),bounds.Y,bounds.Bottom-1);
        int right=Math.Clamp((int)Math.Ceiling(Math.Max(a.X,b.X)),x+1,bounds.Right);
        int bottom=Math.Clamp((int)Math.Ceiling(Math.Max(a.Y,b.Y)),y+1,bounds.Bottom);
        return new(x,y,right-x,bottom-y);
    }
}
internal readonly record struct SnipViewMap(SnipRect Monitor,double ScaleX,double ScaleY)
{
    internal SnipPoint Local(SnipPoint global)=>new((global.X-Monitor.X)/ScaleX,(global.Y-Monitor.Y)/ScaleY);
    internal SnipPoint Global(SnipPoint local)=>new(Monitor.X+local.X*ScaleX,Monitor.Y+local.Y*ScaleY);
}
internal enum SnipTool { Select,Rectangle,Ellipse,Arrow,Pen,Text,Mosaic,Highlight }
internal enum SnipHandle { None=-1,NW,N,NE,E,SE,S,SW,W }
internal sealed record SnipMark(SnipTool Tool,SnipPoint[] Points,uint Color,int Stroke,string Text="");
internal sealed record SnipEffects(int Radius=0,bool Shadow=false,string Watermark="");
internal sealed record SnipSnapshot(SnipRect Selection,SnipMark[] Marks,SnipEffects Effects,long Revision);

internal sealed class NativeSnipDocument
{
    internal const long MaximumPixels=32_000_000;
    internal const int MaximumMarks=128,MaximumPoints=8192,MaximumHistory=64;
    internal SnipRect Bounds {get;}
    internal SnipRect? Selection {get;private set;}
    internal SnipTool Tool {get;set;}=SnipTool.Select;
    internal uint Color {get;set;}=0xffff4545;
    internal int Stroke {get;set;}=3;
    internal IReadOnlyList<SnipMark> Marks=>marks;
    internal SnipEffects Effects {get;private set;}=new();
    internal long Revision {get;private set;}
    internal bool Dragging=>gesture!=Gesture.None;
    internal bool CanUndo=>history.Count>0;
    internal SnipMark? Pending=>gesture==Gesture.Mark&&points.Count>0?new(Tool,points.ToArray(),Color,Stroke):null;
    private enum Gesture { None,New,Move,Resize,Mark }
    private Gesture gesture;
    private readonly List<SnipMark> marks=[];
    private readonly List<State> history=[];
    private readonly List<SnipPoint> points=[];
    private SnipPoint start;
    private SnipRect? original;
    private State? before;
    private SnipHandle handle;
    private bool overflow;
    private sealed record State(SnipRect? Selection,SnipMark[] Marks,SnipEffects Effects);
    internal NativeSnipDocument(SnipRect bounds)
    {
        ValidateFrame(bounds);Bounds=bounds;
    }
    internal static void ValidateFrame(SnipRect r)
    {
        if(r.Width<1||r.Height<1||r.Width>32767||r.Height>32767||(long)r.Width*r.Height>MaximumPixels||
            (long)r.X+r.Width>int.MaxValue||(long)r.Y+r.Height>int.MaxValue)
            throw new InvalidOperationException("截图范围过大或不可用（最多 3200 万像素），请调整显示器布局后重试。");
    }
    private State Capture()=>new(Selection,marks.ToArray(),Effects);
    private void Remember(State state)
    {
        history.Add(state);if(history.Count>MaximumHistory)history.RemoveAt(0);Revision++;
    }
    private void Restore(State state)
    {
        Selection=state.Selection;marks.Clear();marks.AddRange(state.Marks);Effects=state.Effects;
    }
    internal SnipPoint[] Handles()
    {
        if(Selection is not {} r)return [];
        double cx=r.X+r.Width/2d,cy=r.Y+r.Height/2d;
        return [new(r.X,r.Y),new(cx,r.Y),new(r.Right,r.Y),new(r.Right,cy),new(r.Right,r.Bottom),new(cx,r.Bottom),new(r.X,r.Bottom),new(r.X,cy)];
    }
    internal SnipHandle HitHandle(SnipPoint p,double radius)
    {
        var handles=Handles();
        for(int n=0;n<handles.Length;n++)if(Math.Abs(p.X-handles[n].X)<=radius&&Math.Abs(p.Y-handles[n].Y)<=radius)return (SnipHandle)n;
        return SnipHandle.None;
    }
    internal void Begin(SnipPoint p,double handleRadius)
    {
        CancelGesture();before=Capture();start=Bounds.Clamp(p);original=Selection;overflow=false;
        if(Tool==SnipTool.Select||Selection is null)
        {
            handle=Selection is not null?HitHandle(p,handleRadius):SnipHandle.None;
            gesture=handle!=SnipHandle.None?Gesture.Resize:Selection?.Contains(p)==true?Gesture.Move:Gesture.New;
            if(gesture==Gesture.New)Selection=SnipRect.Drag(start,start,Bounds);
        }
        else
        {
            if(!Selection.Value.Contains(p))return;
            if(Tool==SnipTool.Text)return;
            gesture=Gesture.Mark;points.Add(start);
        }
    }
    internal void Move(SnipPoint p)
    {
        if(gesture==Gesture.None)return;
        p=new(Math.Clamp(p.X,Bounds.X,Bounds.Right),Math.Clamp(p.Y,Bounds.Y,Bounds.Bottom));
        if(gesture==Gesture.New)Selection=SnipRect.Drag(start,p,Bounds);
        else if(gesture==Gesture.Move&&original is {} r)
        {
            int x=Math.Clamp(r.X+(int)Math.Round(p.X-start.X),Bounds.X,Bounds.Right-r.Width);
            int y=Math.Clamp(r.Y+(int)Math.Round(p.Y-start.Y),Bounds.Y,Bounds.Bottom-r.Height);
            Selection=r with{X=x,Y=y};
        }
        else if(gesture==Gesture.Resize&&original is {} resize)Selection=Resize(resize,handle,p,Bounds);
        else if(gesture==Gesture.Mark&&Selection is {} selected)
        {
            p=selected.Clamp(p);
            if(Tool==SnipTool.Pen)
            {
                var previous=points[^1];if(Math.Abs(previous.X-p.X)+Math.Abs(previous.Y-p.Y)<1)return;
                if(points.Count>=MaximumPoints){overflow=true;return;}points.Add(p);
            }
            else{if(points.Count==1)points.Add(p);else points[1]=p;}
        }
    }
    internal void End(SnipPoint p)
    {
        if(gesture==Gesture.None)return;
        Move(p);var kind=gesture;gesture=Gesture.None;
        if(overflow){if(before is {} restore)Restore(restore);points.Clear();before=null;throw new InvalidOperationException("笔迹过长，请分段标注。");}
        if(kind==Gesture.Mark&&points.Count>1)
        {
            if(marks.Count>=MaximumMarks){points.Clear();before=null;throw new InvalidOperationException("本次标注已达 128 项，请撤销或结束本次截图。");}
            marks.Add(new(Tool,points.ToArray(),Color,Math.Clamp(Stroke,1,24)));
            Remember(before!);
        }
        else if(kind!=Gesture.Mark&&before is {} prior&&prior.Selection!=Selection)Remember(prior);
        points.Clear();before=null;
    }
    internal void CancelGesture()
    {
        if(gesture!=Gesture.None&&before is {} state)Restore(state);
        gesture=Gesture.None;points.Clear();before=null;
    }
    internal void AddText(SnipPoint at,string text)
    {
        text=text.Trim();if(text.Length==0)return;
        if(text.Length>2048||text.Any(c=>char.IsControl(c)&&c is not '\r' and not '\n' and not '\t'))
            throw new InvalidOperationException("文字最多 2048 字符。");
        if(Selection is not {} selected||!selected.Contains(at))throw new InvalidOperationException("请在选区内添加文字。");
        if(marks.Count>=MaximumMarks)throw new InvalidOperationException("本次标注已达上限。");
        var prior=Capture();marks.Add(new(SnipTool.Text,[at],Color,Math.Clamp(Stroke,1,24),text));Remember(prior);
    }
    internal void SetEffects(SnipEffects value)
    {
        if(value.Radius is <0 or >64||value.Watermark.Length>80||value.Watermark.Any(char.IsControl))
            throw new InvalidOperationException("水印最多 80 字符，圆角范围为 0–64 像素。");
        if(value==Effects)return;var prior=Capture();Effects=value;Remember(prior);
    }
    internal void ClearSelection()
    {
        CancelGesture();
        if(Selection is null)return;
        // One bounded undo step recovers the whole annotated selection.
        Remember(Capture());Selection=null;marks.Clear();Effects=new();
    }
    internal bool Undo()
    {
        CancelGesture();if(history.Count==0)return false;
        var state=history[^1];history.RemoveAt(history.Count-1);Restore(state);Revision++;return true;
    }
    internal SnipSnapshot Snapshot()
    {
        if(Dragging||Selection is not {} selected||!Bounds.Contains(selected))throw new InvalidOperationException("请先完成选区。");
        return new(selected,marks.ToArray(),Effects,Revision);
    }
    internal static SnipRect Resize(SnipRect r,SnipHandle handle,SnipPoint point,SnipRect bounds)
    {
        int x=r.X,y=r.Y,right=r.Right,bottom=r.Bottom,px=(int)Math.Round(point.X),py=(int)Math.Round(point.Y);
        if(handle is SnipHandle.NW or SnipHandle.W or SnipHandle.SW)x=Math.Clamp(px,bounds.X,right-1);
        if(handle is SnipHandle.NE or SnipHandle.E or SnipHandle.SE)right=Math.Clamp(px,x+1,bounds.Right);
        if(handle is SnipHandle.NW or SnipHandle.N or SnipHandle.NE)y=Math.Clamp(py,bounds.Y,bottom-1);
        if(handle is SnipHandle.SW or SnipHandle.S or SnipHandle.SE)bottom=Math.Clamp(py,y+1,bounds.Bottom);
        return new(x,y,right-x,bottom-y);
    }
}
