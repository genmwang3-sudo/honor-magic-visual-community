using System.Windows;
using System.Windows.Media;

namespace MagicCommunity;

// A retained vector edge treatment above the existing DWM backdrop. WPF cannot
// sample that backdrop: Refraction is optical edge contrast/thickness, and Blur
// softens this edge, not the system Acrylic kernel. No capture, raster cache,
// input overlay, ShaderEffect on text, render callback or animation timer.
internal static class NativeWpfLiquidMaterial
{
    internal const int FeatherBands = 8;
    internal readonly record struct Profile(bool Enabled, double Refraction, double EdgeWidth, double Blur, double Highlight)
    {
        internal static Profile From(LiquidGlassPreferences? value) => value is null ? new(false,45,18,12,55) :
            new(value.Enabled, Number(value.Refraction,45,0,100), Number(value.EdgeWidth,18,1,40),
                Number(value.Blur,12,0,40), Number(value.Highlight,55,0,100));
        private static double Number(double value,double fallback,double min,double max) =>
            double.IsFinite(value)?Math.Clamp(value,min,max):fallback;
    }
    internal readonly record struct Environment(bool Backdrop, bool HighContrast, bool Remote, bool Saver,
        bool Transparency, bool Hardware, bool Visible)
    {
        internal bool Supports(SurfaceTranslucency level) => Backdrop && level!=SurfaceTranslucency.Low &&
            !HighContrast && !Remote && !Saver && Transparency && Hardware && Visible;
    }
    internal readonly record struct Key(Size Size, CornerRadius Radius, double Smoothing, bool Dark,
        SurfaceTranslucency Level, Profile Options);

    internal static DrawingBrush Create(Key key)
    {
        var size=key.Size;
        if(!double.IsFinite(size.Width)||!double.IsFinite(size.Height)||size.Width<=0||size.Height<=0)
            throw new ArgumentOutOfRangeException(nameof(key));
        // No second client rounding on caption windows whose root radius is 0.
        var bounds=new Rect(size);
        var corners=NativeContinuousCorners.NormalizeRadii(size,key.Radius);
        var contour=NativeContinuousCorners.Path(bounds,corners,key.Smoothing);
        double strength=key.Options.Refraction/100, light=key.Options.Highlight/100;
        double edge=Math.Min(key.Options.EdgeWidth,Math.Min(size.Width,size.Height)*.25);
        double soft=Math.Min(edge*.85,key.Options.Blur*.45);
        var drawing=new DrawingGroup();
        using(var dc=drawing.Open())
        {
            dc.PushClip(contour);
            // Tint is independent of the foreground and bounded even at extremes.
            var color=key.Dark?Color.FromRgb(42,45,54):Color.FromRgb(248,250,255);
            color.A=key.Level==SurfaceTranslucency.High
                ?(byte)(key.Dark?116:136)
                :(byte)(key.Dark?166:184);
            dc.DrawGeometry(Frozen(color),null,contour);
            for(int i=FeatherBands-1;i>=0;--i)
            {
                double t=(i+1d)/FeatherBands, inset=edge-soft+soft*t;
                double alpha=(.018+.09*strength)*(1-t*.78)/FeatherBands;
                dc.DrawGeometry(Light(alpha,key.Dark),null,Ring(bounds,corners,key.Smoothing,inset));
            }
            // Opposing inner caustic and bright shoulder create visible depth;
            // they never claim to refract pixels behind the HWND.
            dc.DrawGeometry(Light((.04+.18*light)*(1+.25*strength),key.Dark),null,
                Ring(bounds,corners,key.Smoothing,Math.Min(edge,.7+1.8*strength)));
            dc.DrawGeometry(Shade(.025+.10*strength),null,
                Ring(bounds,corners,key.Smoothing,Math.Min(edge,1.5+4*strength)));
            if(edge>1)
            {
                double inset=Math.Max(.5,edge*(.55+.25*strength));
                var inner=Inset(bounds,inset);
                if(inner.Width>1&&inner.Height>1)
                    dc.DrawGeometry(null,new Pen(Light(.02+.13*light,key.Dark),.65+strength*.65),
                        NativeContinuousCorners.Path(inner,Inset(corners,inset),key.Smoothing));
            }
            dc.Pop();
        }
        drawing.Freeze();
        var brush=new DrawingBrush(drawing){ViewboxUnits=BrushMappingMode.Absolute,Viewbox=bounds,
            ViewportUnits=BrushMappingMode.RelativeToBoundingBox,Viewport=new Rect(0,0,1,1),Stretch=Stretch.Fill};
        brush.Freeze();return brush;
    }
    private static Rect Inset(Rect rect,double inset) => new(inset,inset,Math.Max(0,rect.Width-2*inset),Math.Max(0,rect.Height-2*inset));
    private static CornerRadius Inset(CornerRadius r,double inset) => new(Math.Max(0,r.TopLeft-inset),Math.Max(0,r.TopRight-inset),
        Math.Max(0,r.BottomRight-inset),Math.Max(0,r.BottomLeft-inset));
    private static Geometry Ring(Rect bounds,CornerRadius radius,double smoothing,double inset)
    {
        var outer=NativeContinuousCorners.Path(bounds,radius,smoothing);
        var inner=Inset(bounds,inset);
        if(inner.Width<=0||inner.Height<=0)return outer;
        var ring=new CombinedGeometry(GeometryCombineMode.Exclude,outer,
            NativeContinuousCorners.Path(inner,Inset(radius,inset),smoothing));ring.Freeze();return ring;
    }
    private static Brush Frozen(Color value){var brush=new SolidColorBrush(value);brush.Freeze();return brush;}
    private static Brush Light(double alpha,bool dark)
    {
        byte a=(byte)Math.Clamp(Math.Round(alpha*255),0,255);
        var brush=new LinearGradientBrush(new GradientStopCollection{
            new(Color.FromArgb(a,255,255,255),0),new(Color.FromArgb((byte)(a*.18),255,255,255),.43),
            new(Colors.Transparent,.64),new(Color.FromArgb((byte)(a*.7),dark?(byte)184:(byte)225,217,255),1)
        },new Point(0,0),new Point(1,1));brush.Freeze();return brush;
    }
    private static Brush Shade(double alpha)
    {
        byte a=(byte)Math.Clamp(Math.Round(alpha*255),0,255);
        var brush=new LinearGradientBrush(new GradientStopCollection{new(Colors.Transparent,0),
            new(Color.FromArgb((byte)(a*.15),18,27,43),.4),new(Color.FromArgb(a,18,27,43),1)},new Point(0,0),new Point(1,1));
        brush.Freeze();return brush;
    }
}
