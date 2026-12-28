using System.Globalization;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

// Only for opaque input. Keep one small, fully composited patch rather than
// another full-resolution render target for the lifetime of the OCR view.
internal sealed record SnipOcrPatch(BitmapSource Source,BitmapSource Tile,Int32Rect Area)
{
    internal Task<BitmapSource> Flatten(CancellationToken token)=>
        Task.Run(()=>Crop(new(0,0,Source.PixelWidth,Source.PixelHeight),token),token);
    internal void WriteGray(nint pixels,int stride,int size)
    {
        if(pixels==0||stride<Source.PixelWidth||size<checked(stride*Source.PixelHeight)||
            Area.X<0||Area.Y<0||Tile.PixelWidth!=Area.Width||Tile.PixelHeight!=Area.Height||
            Area.X>Source.PixelWidth-Area.Width||Area.Y>Source.PixelHeight-Area.Height)
            throw new InvalidOperationException("截图标注与选区范围不一致。");
        int offset=checked(Area.Y*stride+Area.X);
        var gray=new FormatConvertedBitmap(Tile,PixelFormats.Gray8,null,0);
        gray.CopyPixels(new(0,0,Area.Width,Area.Height),pixels+offset,checked(size-offset),stride);
    }
    // Only materialize a colour copy if a secondary recognition crop actually
    // overlaps the patch or the user explicitly requests a flattened image.
    internal BitmapSource Crop(Int32Rect area,CancellationToken token=default)
    {
        token.ThrowIfCancellationRequested();
        if(area.X<0||area.Y<0||area.Width<=0||area.Height<=0||
            area.X>Source.PixelWidth-area.Width||area.Y>Source.PixelHeight-area.Height)
            throw new ArgumentOutOfRangeException(nameof(area));
        int x=Math.Max(area.X,Area.X),y=Math.Max(area.Y,Area.Y);
        int right=Math.Min(area.X+area.Width,Area.X+Area.Width);
        int bottom=Math.Min(area.Y+area.Height,Area.Y+Area.Height);
        if(right<=x||bottom<=y)return new CroppedBitmap(Source,area);
        // BitmapSource.Create takes its own copy. Release the temporary pixels
        // immediately instead of keeping a mutable, double-buffered surface.
        int stride=checked(area.Width*4),size=checked(stride*area.Height);
        nint pixels=Marshal.AllocHGlobal(size);
        try
        {
            Source.CopyPixels(area,pixels,size,stride);
            token.ThrowIfCancellationRequested();
            int offset=checked((y-area.Y)*stride+(x-area.X)*4);
            Tile.CopyPixels(new(x-Area.X,y-Area.Y,right-x,bottom-y),pixels+offset,size-offset,stride);
            token.ThrowIfCancellationRequested();
            var image=BitmapSource.Create(area.Width,area.Height,96,96,PixelFormats.Pbgra32,null,pixels,size,stride);
            image.Freeze();return image;
        }
        finally{Marshal.FreeHGlobal(pixels);}
    }
}

internal static class NativeSnipRenderer
{
    internal static Rect Rect(SnipRect r)=>new(r.X,r.Y,r.Width,r.Height);
    internal static Point Point(SnipPoint p)=>new(p.X,p.Y);
    internal static SolidColorBrush Brush(uint color)
    {
        var b=new SolidColorBrush(Color.FromArgb((byte)(color>>24),(byte)(color>>16),(byte)(color>>8),(byte)color));b.Freeze();return b;
    }
    internal static void Marks(DrawingContext dc,NativeSnipFrame frame,IEnumerable<SnipMark> marks,NativeSnipRenderCache? cache=null)
    {
        foreach(var mark in marks)Mark(dc,frame,mark,cache);
    }
    internal static void Mark(DrawingContext dc,NativeSnipFrame frame,SnipMark mark,NativeSnipRenderCache? cache=null)
    {
        if(mark.Points.Length==0)return;
        var color=Brush(mark.Color);var pen=new Pen(color,Math.Clamp(mark.Stroke,1,24)){StartLineCap=PenLineCap.Round,EndLineCap=PenLineCap.Round,LineJoin=PenLineJoin.Round};
        var a=Point(mark.Points[0]);var b=Point(mark.Points[^1]);
        var rect=new Rect(a,b);
        switch(mark.Tool)
        {
            case SnipTool.Rectangle:dc.DrawRectangle(null,pen,rect);break;
            case SnipTool.Ellipse:dc.DrawEllipse(null,pen,new((rect.Left+rect.Right)/2,(rect.Top+rect.Bottom)/2),rect.Width/2,rect.Height/2);break;
            case SnipTool.Arrow:
                dc.DrawLine(pen,a,b);Vector delta=a-b;if(delta.Length<1)break;delta.Normalize();
                double head=Math.Max(9,mark.Stroke*4);var side=new Vector(-delta.Y,delta.X);
                dc.DrawLine(pen,b,b+delta*head+side*head*.45);dc.DrawLine(pen,b,b+delta*head-side*head*.45);break;
            case SnipTool.Pen:
                var geometry=new StreamGeometry();
                using(var path=geometry.Open()){path.BeginFigure(a,false,false);path.PolyLineTo(mark.Points.Skip(1).Select(Point).ToArray(),true,true);}
                geometry.Freeze();dc.DrawGeometry(null,pen,geometry);break;
            case SnipTool.Text:
                var text=(cache??new NativeSnipRenderCache()).Text(frame,mark);dc.DrawText(text,a);break;
            case SnipTool.Mosaic:
                var block=SnipRect.Drag(mark.Points[0],mark.Points[^1],frame.Bounds);
                var tiny=(cache??new NativeSnipRenderCache()).Mosaic(frame,block,Math.Max(8,mark.Stroke*4));
                dc.DrawImage(tiny,Rect(block));break;
            case SnipTool.Highlight:
                dc.PushOpacity(.32);dc.DrawRectangle(color,null,rect);dc.Pop();break;
        }
    }
    // OCR consumes a read-only view while the editing frame is still alive.
    // Never let that view escape into saved images, the clipboard or stickers.
    internal static BitmapSource? PlainOcrView(NativeSnipFrame frame,SnipSnapshot shot)
    {
        if(shot.Marks.Length!=0||shot.Effects is not {Radius:0,Shadow:false,Watermark.Length:0})return null;
        var area=shot.Selection;
        if(!frame.Bounds.Contains(area))throw new InvalidOperationException("选区已超出截图。");
        if(area==frame.Bounds)return frame.Image;
        var crop=new CroppedBitmap(frame.Image,new(area.X-frame.Bounds.X,area.Y-frame.Bounds.Y,area.Width,area.Height));
        crop.Freeze();
        return crop;
    }
    internal static SnipOcrPatch? LocalOcrPatch(NativeSnipFrame frame,SnipSnapshot shot)
    {
        var s=shot.Selection;
        if(!frame.Opaque||shot.Marks.Length==0||shot.Effects is not {Radius:0,Shadow:false,Watermark.Length:0}
            ||!frame.Bounds.Contains(s)||(long)s.Width*s.Height<262144)return null;
        Rect extent=System.Windows.Rect.Empty;
        foreach(var mark in shot.Marks)
        {
            // Preserve the original sampling origin for mosaic images. Text
            // overhang and vector joins may also exceed their nominal bounds.
            if(mark.Points.Length<2||mark.Tool is not (SnipTool.Rectangle or SnipTool.Ellipse or SnipTool.Highlight))return null;
            var bounds=new Rect(Point(mark.Points[0]),Point(mark.Points[^1]));
            double margin=Math.Clamp(mark.Stroke,1,24)+3;
            bounds.Inflate(margin,margin);extent.Union(bounds);
        }
        extent.Intersect(Rect(s));if(extent.IsEmpty)return null;
        var part=SnipRect.Drag(new(extent.Left,extent.Top),new(extent.Right,extent.Bottom),s);
        if((long)part.Width*part.Height>Math.Min(512*512,(long)s.Width*s.Height/4))return null;
        var source=PlainOcrView(frame,shot with{Marks=[]})!;
        var tile=Export(frame,shot with{Selection=part});
        return new(source,tile,new(part.X-s.X,part.Y-s.Y,part.Width,part.Height));
    }
    internal static BitmapSource Export(NativeSnipFrame frame,SnipSnapshot shot)
    {
        if(!frame.Bounds.Contains(shot.Selection))throw new InvalidOperationException("选区已超出截图。");
        int margin=shot.Effects.Shadow?24:0,w=checked(shot.Selection.Width+margin*2),h=checked(shot.Selection.Height+margin*2);
        if((long)w*h>36_000_000||w>32767||h>32767)throw new InvalidOperationException("导出图像过大，请缩小选区。");
        var visual=new DrawingVisual();RenderOptions.SetBitmapScalingMode(visual,BitmapScalingMode.NearestNeighbor);
        using(var dc=visual.RenderOpen())
        {
            var r=new Rect(margin,margin,shot.Selection.Width,shot.Selection.Height);
            double radius=Math.Min(shot.Effects.Radius,Math.Min(r.Width,r.Height)/2);
            if(shot.Effects.Shadow)
                for(int n=16;n>=1;n--){var shadow=Brush((uint)((17-n)/4+1)<<24);dc.DrawRoundedRectangle(shadow,null,new(r.X-n*.65,r.Y+6-n*.65,r.Width+n*1.3,r.Height+n*1.3),radius+n*.65,radius+n*.65);}
            dc.PushClip(new RectangleGeometry(r,radius,radius));
            var selected=new CroppedBitmap(frame.Image,new(shot.Selection.X-frame.Bounds.X,shot.Selection.Y-frame.Bounds.Y,shot.Selection.Width,shot.Selection.Height));
            dc.DrawImage(selected,r);dc.PushTransform(new TranslateTransform(margin-shot.Selection.X,margin-shot.Selection.Y));
            Marks(dc,frame,shot.Marks,new NativeSnipRenderCache());dc.Pop();
            if(shot.Effects.Watermark.Length>0)
            {
                double font=Math.Clamp(Math.Min(r.Width,r.Height)/18,10,24);
                var text=new FormattedText(shot.Effects.Watermark,CultureInfo.CurrentUICulture,FlowDirection.LeftToRight,new Typeface(CommunityFont.Family,FontStyles.Normal,FontWeights.Normal,FontStretches.Normal),font,Brush(0xe6ffffff),1);
                text.MaxTextWidth=Math.Max(1,r.Width-12);text.Trimming=TextTrimming.CharacterEllipsis;
                double x=r.Right-6-Math.Min(text.Width,r.Width-12),y=Math.Max(r.Top+2,r.Bottom-text.Height-6);
                dc.DrawRoundedRectangle(Brush(0x80000000),null,new(Math.Max(r.Left,x-4),y-2,Math.Min(r.Width,text.Width+8),text.Height+4),3,3);dc.DrawText(text,new(x,y));
            }
            dc.Pop();
        }
        var image=new RenderTargetBitmap(w,h,96,96,PixelFormats.Pbgra32);image.Render(visual);image.Freeze();return image;
    }
}

// Cache only committed low-resolution mosaics/text layouts. Mouse movement
// never re-samples a large committed mosaic. No timer or full-frame undo copies.
internal sealed class NativeSnipRenderCache
{
    internal const int MaximumBytes=4*1024*1024;
    internal int Bytes {get;private set;}
    private readonly Dictionary<(SnipRect,int),BitmapSource> mosaics=[];
    private readonly Dictionary<SnipMark,FormattedText> text=[];
    internal BitmapSource Mosaic(NativeSnipFrame frame,SnipRect block,int step)
    {
        var key=(block,step);if(mosaics.TryGetValue(key,out var previous))return previous;
        var crop=new CroppedBitmap(frame.Image,new(block.X-frame.Bounds.X,block.Y-frame.Bounds.Y,block.Width,block.Height));
        var scaled=new TransformedBitmap(crop,new ScaleTransform(Math.Max(1,Math.Ceiling(block.Width/(double)step))/block.Width,Math.Max(1,Math.Ceiling(block.Height/(double)step))/block.Height));
        int stride=checked(scaled.PixelWidth*4);var pixels=new byte[checked(stride*scaled.PixelHeight)];
        scaled.CopyPixels(pixels,stride,0);
        var bitmap=BitmapSource.Create(scaled.PixelWidth,scaled.PixelHeight,96,96,scaled.Format,null,pixels,stride);bitmap.Freeze();
        if(pixels.Length<=MaximumBytes){if(Bytes+pixels.Length>MaximumBytes){mosaics.Clear();Bytes=0;}mosaics.Add(key,bitmap);Bytes+=pixels.Length;}
        return bitmap;
    }
    internal FormattedText Text(NativeSnipFrame frame,SnipMark mark)
    {
        if(text.TryGetValue(mark,out var previous))return previous;
        var at=mark.Points[0];
        var value=new FormattedText(mark.Text,CultureInfo.CurrentUICulture,FlowDirection.LeftToRight,new Typeface(CommunityFont.Family,FontStyles.Normal,FontWeights.SemiBold,FontStretches.Normal),Math.Clamp(16+mark.Stroke*2,18,40),NativeSnipRenderer.Brush(mark.Color),1);
        value.MaxTextWidth=Math.Max(1,frame.Bounds.Right-at.X);value.MaxTextHeight=Math.Max(1,frame.Bounds.Bottom-at.Y);
        if(text.Count>=NativeSnipDocument.MaximumMarks)text.Clear();text.Add(mark,value);return value;
    }
    internal void Clear(){mosaics.Clear();text.Clear();Bytes=0;}
}
