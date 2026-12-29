using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Media;

namespace MagicCommunity;

// Same perimeter tokens as native-contour.h. This never paints a body fill and
// does not change DWM, high-contrast, transparency or power-saving decisions.
internal static class NativeContour
{
    private static Pen Stroke(byte alpha, byte red = 255, byte green = 255, byte blue = 255, double width = .5)
    {
        var brush = new SolidColorBrush(Color.FromArgb(alpha, red, green, blue)); brush.Freeze();
        var pen = new Pen(brush, width); pen.Freeze(); return pen;
    }
    private static readonly Pen band = Stroke(217, width: 1), rim = Stroke(13, 33, 55, 82);
    private static readonly Pen innerBand = Stroke(110, width: 1), innerRim = Stroke(36, 45, 72, 95);
    private static CornerRadius Adjust(CornerRadius r, double inset) => new(
        Math.Max(0,r.TopLeft-inset),Math.Max(0,r.TopRight-inset),Math.Max(0,r.BottomRight-inset),Math.Max(0,r.BottomLeft-inset));
    internal static void Draw(DrawingContext context, Size size, CornerRadius radius, bool inner, double smoothing)
    {
        if (size.Width < 3 || size.Height < 3) return;
        radius = NativeContinuousCorners.NormalizeRadii(size,radius);
        if (SystemParameters.HighContrast)
        {
            context.DrawGeometry(null, new Pen(SystemColors.WindowTextBrush, 1), NativeContinuousCorners.Path(new Rect(.5,.5,size.Width-1,size.Height-1),Adjust(radius,.5),smoothing));
            return;
        }
        context.DrawGeometry(null,inner?innerRim:rim,NativeContinuousCorners.Path(new Rect(-.25,-.25,size.Width+.5,size.Height+.5),Adjust(radius,-.25),smoothing));
        // A continuous 1-DIP band avoids the internal antialiasing seam between
        // the two former adjacent half-DIP strokes.
        context.DrawGeometry(null,inner?innerBand:band,NativeContinuousCorners.Path(new Rect(.5,.5,size.Width-1,size.Height-1),Adjust(radius,.5),smoothing));
    }
    internal static void Attach(FrameworkElement surface)
    {
        if(surface is NativeSmoothBorder)return;
        NativeContinuousCorners.ClipSurface(surface,8);
        var layer = AdornerLayer.GetAdornerLayer(surface);
        if (layer is null || layer.GetAdorners(surface)?.OfType<ContourAdorner>().Any() == true) return;
        layer.Add(new ContourAdorner(surface) { IsHitTestVisible = false, Focusable = false });
    }
    private sealed class ContourAdorner(FrameworkElement surface) : Adorner(surface)
    {
        public override GeneralTransform GetDesiredTransform(GeneralTransform transform) => transform;
        protected override void OnRender(DrawingContext context)
        {
            IsHitTestVisible = false;
            Draw(context, AdornedElement.RenderSize, surface is Border border ? border.CornerRadius : new(8), false,NativeContinuousCorners.GetSmoothing(surface));
        }
    }
}

// Border retains its original measurement, padding and child arrangement. The
// visual clip is shared by background, border, child controls and input testing.
public class NativeSmoothBorder : Border
{
    private Geometry? band;
    private (Size Size,CornerRadius Corners,Thickness Thickness,double Smoothing) bandKey;
    protected override Geometry? GetLayoutClip(Size layoutSlotSize)
    {
        if(RenderSize.Width<=0||RenderSize.Height<=0)return base.GetLayoutClip(layoutSlotSize);
        if(MatchingAncestor())return base.GetLayoutClip(layoutSlotSize);
        var shape=NativeContinuousCorners.Path(RenderSize,CornerRadius,NativeContinuousCorners.GetSmoothing(this));
        var inherited=base.GetLayoutClip(layoutSlotSize);
        if(inherited is null)return shape;
        var intersection=new CombinedGeometry(GeometryCombineMode.Intersect,inherited,shape);intersection.Freeze();return intersection;
    }
    private bool MatchingAncestor()
    {
        DependencyObject? parent=this;
        for(int i=0;i<8&&(parent=VisualTreeHelper.GetParent(parent)) is not null;i++)
        {
            if(parent is not NativeSmoothBorder mask||mask.RenderSize!=RenderSize)continue;
            var transform=TransformToAncestor(mask);
            if(!transform.TryTransform(new(0,0),out var origin)||origin!=new Point()||
               !transform.TryTransform(new(1,0),out var x)||x!=new Point(1,0)||!transform.TryTransform(new(0,1),out var y)||y!=new Point(0,1))continue;
            return ReferenceEquals(NativeContinuousCorners.Path(RenderSize,CornerRadius,NativeContinuousCorners.GetSmoothing(this)),
                NativeContinuousCorners.Path(mask.RenderSize,mask.CornerRadius,NativeContinuousCorners.GetSmoothing(mask)));
        }
        return false;
    }
    protected override void OnRender(DrawingContext context)
    {
        if(RenderSize.Width<=0||RenderSize.Height<=0)return;
        // GetLayoutClip supplies the one outer AA boundary for all layers.
        if(Background is not null)context.DrawRectangle(Background,null,new Rect(RenderSize));
        if(BorderBrush is null||BorderThickness==new Thickness())return;
        double smoothing=NativeContinuousCorners.GetSmoothing(this);
        var key=(RenderSize,CornerRadius,BorderThickness,smoothing);
        if(band is null||bandKey!=key)
        {
            Geometry outer=new RectangleGeometry(new Rect(-2,-2,RenderSize.Width+4,RenderSize.Height+4));outer.Freeze();
            double left=BorderThickness.Left,top=BorderThickness.Top,width=RenderSize.Width-left-BorderThickness.Right,height=RenderSize.Height-top-BorderThickness.Bottom;
            if(width<=0||height<=0)band=outer;
            else
            {
                var radii=NativeContinuousCorners.NormalizeRadii(RenderSize,CornerRadius);
                var inside=new CornerRadius(Math.Max(0,radii.TopLeft-Math.Min(left,top)),Math.Max(0,radii.TopRight-Math.Min(BorderThickness.Right,top)),
                    Math.Max(0,radii.BottomRight-Math.Min(BorderThickness.Right,BorderThickness.Bottom)),Math.Max(0,radii.BottomLeft-Math.Min(left,BorderThickness.Bottom)));
                var inner=NativeContinuousCorners.Path(new Rect(left,top,width,height),inside,smoothing);
                band=new CombinedGeometry(GeometryCombineMode.Exclude,outer,inner);band.Freeze();
            }
            bandKey=key;
        }
        context.DrawGeometry(BorderBrush,null,band);
    }
}

internal sealed class NativeContourBorder : NativeSmoothBorder
{
    public NativeContourBorder() { }
    protected override void OnRender(DrawingContext context)
    {
        base.OnRender(context);
        NativeContour.Draw(context,RenderSize,CornerRadius,true,NativeContinuousCorners.GetSmoothing(this));
    }
}
