using System.Runtime.CompilerServices;
using System.Windows;
using System.Windows.Data;
using System.Windows.Media;

namespace MagicCommunity;

// Same unrounded defaults and normalization as shared/native-continuous-corners.h.
// Rendering backends retain each surface's existing radius, including zero.
internal static class NativeContinuousCorners
{
    internal const double DefaultSmoothing = .6;
    internal static double Normalize(double value) =>
        double.IsFinite(value) ? Math.Clamp(value, 0, 1) : DefaultSmoothing;

    internal static readonly DependencyProperty SmoothingProperty = DependencyProperty.RegisterAttached(
        "Smoothing", typeof(double), typeof(NativeContinuousCorners),
        new FrameworkPropertyMetadata(DefaultSmoothing, FrameworkPropertyMetadataOptions.Inherits |
            FrameworkPropertyMetadataOptions.AffectsRender | FrameworkPropertyMetadataOptions.AffectsArrange,
            Changed, (_, value) => Normalize((double)value)));
    internal static double GetSmoothing(DependencyObject element) => (double)element.GetValue(SmoothingProperty);
    internal static void SetSmoothing(DependencyObject element, double value) => element.SetValue(SmoothingProperty, value);
    internal static string? DefaultRoot { get; set; }
    internal static bool PathsSupported { get; set; } = OperatingSystem.IsWindowsVersionAtLeast(10,0,22000);
    internal static void Inherit(DependencyObject target,DependencyObject source) => BindingOperations.SetBinding(target,SmoothingProperty,
        new Binding { Source=source,Path=new PropertyPath("(0)",SmoothingProperty),Mode=BindingMode.OneWay });

    internal readonly record struct Metrics(double Radius, double Smoothing, double Reach, double Theta,
        double Intercept, double Control, double X, double Y);
    internal static Metrics Corner(double radius, double smoothing)
    {
        if (!double.IsFinite(radius) || radius <= 0) return default;
        smoothing = Normalize(smoothing);
        if (smoothing <= .001) return new(radius, 0, radius, 0, radius, radius, radius, 0);
        double theta = Math.PI * .25 * smoothing, u = Math.Tan(theta * .5);
        return new(radius, smoothing, (1 + smoothing) * radius, theta, radius * (1 - u),
            radius * (1 - u * .25 * (1 - 3 * u * u)), radius * (1 - Math.Sin(theta)), radius * (1 - Math.Cos(theta)));
    }

    private readonly record struct Key(Rect Bounds, CornerRadius Corners, double Smoothing);
    private sealed record Entry(StreamGeometry Geometry, long Age);
    private static readonly Dictionary<Key, Entry> paths = new();
    private static long age;
    internal const int CacheEntries = 128;
    internal static int RetainedCount { get { lock (paths) return paths.Count; } }
    internal static void Clear() { lock (paths) paths.Clear(); }
    private static double Positive(double value) => double.IsFinite(value) ? Math.Max(0, value) : 0;
    internal static CornerRadius NormalizeRadii(Size size, CornerRadius radius)
    {
        double a = Positive(radius.TopLeft), b = Positive(radius.TopRight), c = Positive(radius.BottomRight), d = Positive(radius.BottomLeft);
        double ratio = 1;
        void Limit(double available, double sum) { if (sum > 0) ratio = Math.Min(ratio, available / sum); }
        Limit(size.Width, a + b); Limit(size.Width, d + c); Limit(size.Height, a + d); Limit(size.Height, b + c);
        ratio = Math.Clamp(ratio, 0, 1);
        return new(a * ratio, b * ratio, c * ratio, d * ratio);
    }
    internal static StreamGeometry Path(Size size, CornerRadius radius, double smoothing) => Path(new Rect(size), radius, smoothing);
    internal static StreamGeometry Path(Rect bounds, CornerRadius radius, double smoothing)
    {
        if (bounds.IsEmpty || !double.IsFinite(bounds.X) || !double.IsFinite(bounds.Y) || !double.IsFinite(bounds.Width) || !double.IsFinite(bounds.Height) || bounds.Width <= 0 || bounds.Height <= 0)
            return empty;
        radius = NormalizeRadii(bounds.Size, radius); smoothing = PathsSupported?Normalize(smoothing):0;
        double room = 1;
        void Limit(double available, double sum) { if (sum > 0) room = Math.Min(room, Math.Max(0, available / sum - 1)); }
        Limit(bounds.Width, radius.TopLeft + radius.TopRight); Limit(bounds.Width, radius.BottomLeft + radius.BottomRight);
        Limit(bounds.Height, radius.TopLeft + radius.BottomLeft); Limit(bounds.Height, radius.TopRight + radius.BottomRight);
        smoothing = Math.Min(smoothing, room);
        var key = new Key(bounds, radius, smoothing);
        lock (paths)
        {
            if (paths.TryGetValue(key, out var cached)) { paths[key] = cached with { Age = ++age }; return cached.Geometry; }
            var path = Build(bounds, radius, smoothing);
            if (paths.Count >= CacheEntries) paths.Remove(paths.MinBy(entry => entry.Value.Age).Key);
            paths.Add(key, new(path, ++age)); return path;
        }
    }
    private static readonly StreamGeometry empty = EmptyPath();
    private static StreamGeometry EmptyPath() { var value = new StreamGeometry(); value.Freeze(); return value; }
    private static StreamGeometry Build(Rect r, CornerRadius radius, double smoothing)
    {
        var a = Corner(radius.TopLeft, smoothing); var b = Corner(radius.TopRight, smoothing);
        var c = Corner(radius.BottomRight, smoothing); var d = Corner(radius.BottomLeft, smoothing);
        var path = new StreamGeometry { FillRule = FillRule.Nonzero };
        using (var sink = path.Open())
        {
            void Line(double x, double y) => sink.LineTo(new(x, y), true, false);
            void Bezier(double x1, double y1, double x2, double y2, double x, double y) => sink.BezierTo(new(x1,y1),new(x2,y2),new(x,y),true,false);
            void Arc(double x,double y, double corner) => sink.ArcTo(new(x,y),new(corner,corner),0,false,SweepDirection.Clockwise,true,false);
            sink.BeginFigure(new(r.Left + a.Reach, r.Top), true, true); Line(r.Right - b.Reach, r.Top);
            Bezier(r.Right-b.Control,r.Top,r.Right-b.Intercept,r.Top,r.Right-b.X,r.Top+b.Y);
            Arc(r.Right-b.Y,r.Top+b.X,b.Radius); Bezier(r.Right,r.Top+b.Intercept,r.Right,r.Top+b.Control,r.Right,r.Top+b.Reach);
            Line(r.Right,r.Bottom-c.Reach); Bezier(r.Right,r.Bottom-c.Control,r.Right,r.Bottom-c.Intercept,r.Right-c.Y,r.Bottom-c.X);
            Arc(r.Right-c.X,r.Bottom-c.Y,c.Radius); Bezier(r.Right-c.Intercept,r.Bottom,r.Right-c.Control,r.Bottom,r.Right-c.Reach,r.Bottom);
            Line(r.Left+d.Reach,r.Bottom); Bezier(r.Left+d.Control,r.Bottom,r.Left+d.Intercept,r.Bottom,r.Left+d.X,r.Bottom-d.Y);
            Arc(r.Left+d.Y,r.Bottom-d.X,d.Radius); Bezier(r.Left,r.Bottom-d.Intercept,r.Left,r.Bottom-d.Control,r.Left,r.Bottom-d.Reach);
            Line(r.Left,r.Top+a.Reach); Bezier(r.Left,r.Top+a.Control,r.Left,r.Top+a.Intercept,r.Left+a.Y,r.Top+a.X);
            Arc(r.Left+a.X,r.Top+a.Y,a.Radius); Bezier(r.Left+a.Intercept,r.Top,r.Left+a.Control,r.Top,r.Left+a.Reach,r.Top);
        }
        path.Freeze(); return path;
    }

    private static readonly ConditionalWeakTable<FrameworkElement, SurfaceClip> clips = new();
    internal static void ClipSurface(FrameworkElement surface, double radius, bool preserveOriginal=true)
    {
        if (surface is NativeSmoothBorder) return;
        if (!clips.TryGetValue(surface, out var clip)) { clip = new(surface, radius,preserveOriginal); clips.Add(surface, clip); }
        clip.Apply();
    }
    private static void Changed(DependencyObject element, DependencyPropertyChangedEventArgs _)
    {
        if (element is FrameworkElement surface && clips.TryGetValue(surface, out var clip)) clip.Apply();
    }
    internal static double SurfaceRadius(FrameworkElement surface)=>clips.TryGetValue(surface,out var clip)?clip.Radius:0;
    private sealed class SurfaceClip
    {
        private readonly FrameworkElement element; private readonly double radius; private readonly Geometry? original;
        internal double Radius=>radius;
        internal SurfaceClip(FrameworkElement element, double radius,bool preserveOriginal)
        {
            this.element=element;this.radius=radius;original=preserveOriginal?element.Clip:null;
            element.SizeChanged += (_, _) => Apply();
        }
        internal void Apply()
        {
            if (element.RenderSize.Width <= 0 || element.RenderSize.Height <= 0) return;
            Geometry shape=Path(element.RenderSize,new(radius),GetSmoothing(element));
            if(original is not null){shape=new CombinedGeometry(GeometryCombineMode.Intersect,original,shape);shape.Freeze();}
            if(!ReferenceEquals(element.Clip,shape))element.Clip=shape;
        }
    }

    private static readonly ConditionalWeakTable<Window, Profile> profiles = new();
    internal static int ActiveProfiles { get; private set; }
    internal static void Bind(Window window, string? root)
    {
        root ??= (window.Owner as CommunityWindow)?.AppearanceRoot ?? DefaultRoot;
        if (profiles.TryGetValue(window, out _)) return;
        if(window is CommunityWindow community && community.AppearanceRoot is null)community.AppearanceRoot=root;
        var profile = new Profile(window, root); profiles.Add(window, profile); profile.Apply();
    }
    private sealed class Profile
    {
        private readonly Window window; private readonly string? root; private bool closed;
        internal Profile(Window window, string? root)
        {
            this.window = window; this.root = root;
            ++ActiveProfiles;
            if (root is not null) CommunityPreferences.CornerSmoothingChanged += Changed;
            window.Closed += Closed;
            window.IsVisibleChanged+=Visible;
        }
        internal void Apply() { if (!closed) SetSmoothing(window,root is null?DefaultSmoothing:CommunityPreferences.Load(root).CornerSmoothing); }
        private void Changed(string changedRoot)
        {
            if (!closed && StringComparer.OrdinalIgnoreCase.Equals(root,changedRoot))
                _ = window.Dispatcher.InvokeAsync(()=>{if(window.IsVisible)Apply();});
        }
        private void Visible(object sender,DependencyPropertyChangedEventArgs args){if(!closed&&window.IsVisible)Apply();}
        private void Closed(object? sender, EventArgs args)
        {
            closed=true;--ActiveProfiles;CommunityPreferences.CornerSmoothingChanged-=Changed;window.Closed-=Closed;window.IsVisibleChanged-=Visible;profiles.Remove(window);
            // Immutable geometries are cheap to recreate; closed windows retain none.
            Clear();
        }
    }
}
