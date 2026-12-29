using System.Collections.Concurrent;
using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Media;
using System.Xml.Linq;
using IconPath = System.Windows.Shapes.Path;

namespace MagicCommunity;

// Use the same embedded 24-unit Lucide assets and 1.75-unit stroke as the native panels.
internal static class CommunityLucideIcon
{
    internal const double Size = 16;
    private const string ResourcePrefix = "MagicCommunity.Lucide.";
    private static readonly ConcurrentDictionary<string, Geometry> Glyphs = new(StringComparer.Ordinal);

    internal static Viewbox Create(string name, Brush? ink = null)
    {
        var path = new IconPath
        {
            Data = Glyphs.GetOrAdd(name, Load),
            StrokeThickness = 1.75,
            StrokeStartLineCap = PenLineCap.Round,
            StrokeEndLineCap = PenLineCap.Round,
            StrokeLineJoin = PenLineJoin.Round,
            Stretch = Stretch.None
        };
        if (ink is null)
            path.SetBinding(IconPath.StrokeProperty, new Binding(nameof(Control.Foreground))
            {
                RelativeSource = new RelativeSource(RelativeSourceMode.FindAncestor, typeof(ContentControl), 1)
            });
        else
            path.Stroke = ink;
        var canvas = new Canvas { Width = 24, Height = 24 };
        canvas.Children.Add(path);
        return new Viewbox
        {
            Width = Size,
            Height = Size,
            VerticalAlignment = VerticalAlignment.Center,
            IsHitTestVisible = false,
            Child = canvas
        };
    }

    private static Geometry Load(string name)
    {
        using var asset = typeof(CommunityLucideIcon).Assembly.GetManifestResourceStream(ResourcePrefix + name + ".svg");
        if (asset is null)
            return Geometry.Empty;
        var glyph = new GeometryGroup();
        foreach (var shape in XDocument.Load(asset).Root!.Elements())
        {
            double Number(string attr, double fallback = 0) =>
                shape.Attribute(attr) is { } value
                    ? double.Parse(value.Value, CultureInfo.InvariantCulture)
                    : fallback;
            Geometry? stroke = shape.Name.LocalName switch
            {
                "path" => Geometry.Parse(shape.Attribute("d")!.Value),
                "line" => new LineGeometry(new(Number("x1"), Number("y1")), new(Number("x2"), Number("y2"))),
                "circle" => new EllipseGeometry(new Point(Number("cx"), Number("cy")), Number("r"), Number("r")),
                "rect" => new RectangleGeometry(
                    new Rect(Number("x"), Number("y"), Number("width"), Number("height")),
                    Number("rx"), Number("ry", Number("rx"))),
                _ => null
            };
            if (stroke is not null)
                glyph.Children.Add(stroke);
        }
        glyph.Freeze();
        return glyph;
    }
}
