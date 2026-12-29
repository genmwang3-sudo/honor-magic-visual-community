using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

// A bounded child visual, never part of the full screenshot/annotation drawing.
// Pointer moves damage the old/new lens rectangles rather than the entire scene.
internal sealed class NativeSnipMagnifier : FrameworkElement
{
    private readonly NativeSnipSession session;
    private readonly SnipMonitor monitor;
    private readonly NativeSnipCanvas canvas;
    private readonly TranslateTransform position=new();
    private readonly byte[] sample=new byte[9*9*4];
    internal uint Color {get;private set;}
    private readonly Typeface face=new(CommunityFont.Family,FontStyles.Normal,FontWeights.Normal,FontStretches.Normal);
    private readonly Brush background=NativeSnipRenderer.Brush(0xd91e2027);
    private readonly Pen border=new(NativeSnipRenderer.Brush(0xff8b91a0),1),cross=new(Brushes.Red,1),swatch=new(Brushes.White,1);
    private readonly DrawingGroup hint=new();
    private double hintDpi;
    internal int RenderCount{get;private set;}
    internal NativeSnipMagnifier(NativeSnipSession session,SnipMonitor monitor,NativeSnipCanvas canvas)
    {
        this.session=session;this.monitor=monitor;this.canvas=canvas;RenderTransform=position;
        border.Freeze();cross.Freeze();swatch.Freeze();
        Width=162;Height=102;IsHitTestVisible=false;Focusable=false;Visibility=Visibility.Collapsed;
        RenderOptions.SetBitmapScalingMode(this,BitmapScalingMode.NearestNeighbor);
    }
    internal void UpdatePointer()
    {
        if(session.Closed||!session.Editing||session.Reading||!monitor.Bounds.Contains(session.Pointer))
        {
            if(Visibility==Visibility.Visible)Visibility=Visibility.Collapsed;
            return;
        }
        if(Visibility!=Visibility.Visible)Visibility=Visibility.Visible;
        // Coalesce placement and sampling in the same WPF pass, using the last physical pixel.
        InvalidateVisual();
    }
    private void Place()
    {
        var scale=NativeSnipSession.CurrentScale(canvas);
        double w=Width*scale.X,h=Height*scale.Y,x=session.Pointer.X+22*scale.X,y=session.Pointer.Y+22*scale.Y;
        if(x+w>monitor.Bounds.Right)x=session.Pointer.X-w-22*scale.X;
        if(y+h>monitor.Bounds.Bottom)y=session.Pointer.Y-h-22*scale.Y;
        x=Math.Clamp(x,monitor.Bounds.X,Math.Max(monitor.Bounds.X,monitor.Bounds.Right-w));
        y=Math.Clamp(y,monitor.Bounds.Y,Math.Max(monitor.Bounds.Y,monitor.Bounds.Bottom-h));
        var at=new SnipViewMap(monitor.Bounds,scale.X,scale.Y).Local(new(x,y));position.X=at.X;position.Y=at.Y;
    }
    protected override void OnRender(DrawingContext dc)
    {
        if(session.Closed||!session.Editing||session.Reading)return;
        ++RenderCount;Place();
        var frame=session.Frame;var p=frame.Bounds.Clamp(session.Pointer);
        dc.DrawRoundedRectangle(background,border,new(0,0,Width,Height),9,9);
        var pixels=frame.MagnifierPixels(p);int stride=pixels.Width*4;
        frame.Image.CopyPixels(pixels,sample,stride,0);
        // Never lock a surface that the compositor may still be presenting.
        var zoomImage=BitmapSource.Create(pixels.Width,pixels.Height,96,96,frame.Image.Format,null,sample,stride);
        zoomImage.Freeze();
        int offset=((int)(p.Y-frame.Bounds.Y)-pixels.Y)*stride+((int)(p.X-frame.Bounds.X)-pixels.X)*4;
        Color=frame.PixelColor(sample.AsSpan(offset,4));
        double side=63,zoom=side/Math.Max(pixels.Width,pixels.Height),x=9+(side-pixels.Width*zoom)/2,y=9+(side-pixels.Height*zoom)/2;
        dc.DrawImage(zoomImage,new(x,y,pixels.Width*zoom,pixels.Height*zoom));
        double cx=x+((int)(p.X-frame.Bounds.X)-pixels.X+.5)*zoom,cy=y+((int)(p.Y-frame.Bounds.Y)-pixels.Y+.5)*zoom;
        dc.DrawLine(cross,new(cx-5,cy),new(cx+5,cy));dc.DrawLine(cross,new(cx,cy-5),new(cx,cy+5));
        dc.DrawRoundedRectangle(NativeSnipRenderer.Brush(Color),swatch,new(82,10,70,18),3,3);
        double dpi=VisualTreeHelper.GetDpi(this).PixelsPerDip;
        FormattedText Line(string value,double size)=>new(value,CultureInfo.CurrentUICulture,
            FlowDirection.LeftToRight,face,size,Brushes.White,dpi);
        // Lay out both dynamic lines together. Fit unusually long virtual coordinates
        // without dropping a sign or digit on monitors left of the primary.
        string xy=$"{(int)p.X}, {(int)p.Y}";
        var values=Line($"#{Color&0xffffff:X6}\n{xy}",12);
        if(xy.Length>=10&&Line(xy,12).Width is >78 and var width)
            values.SetFontSize(12*78/width,8,xy.Length);
        values.MaxTextWidth=80;values.LineHeight=21;values.TextAlignment=TextAlignment.Center;
        dc.DrawText(values,new(77,27));
        if(hintDpi!=dpi)
        {
            hintDpi=dpi;
            var text=Line("C 复制色号（文字框除外）",12);
            using var buffer=hint.Open();
            buffer.DrawText(text,new((Width-text.Width)/2,86-text.Height/2));
        }
        dc.DrawDrawing(hint);
    }
}
