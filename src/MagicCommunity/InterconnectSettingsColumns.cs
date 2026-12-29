using System.Windows;
using System.Windows.Controls;

namespace MagicCommunity;

// Width-based reflow does not rebuild controls or discard a draft/focus.
internal sealed class InterconnectSettingsColumns : Panel
{
    private const double Gap = 12, TwoColumnWidth = 570, ResizeBand = 14;
    private int measuredColumns;
    protected override Size MeasureOverride(Size availableSize)
    {
        double width = double.IsFinite(availableSize.Width) ? availableSize.Width : TwoColumnWidth;
        // Use the same decision for measure and arrange. A real resize can reflow;
        // fractional DPI rounding or a scrollbar at the threshold cannot flip it back.
        int columns = measuredColumns switch {
            1 when width < TwoColumnWidth + ResizeBand => 1,
            2 when width > TwoColumnWidth - ResizeBand => 2,
            _ => width >= TwoColumnWidth ? 2 : 1
        };
        measuredColumns = columns;
        double cell = Math.Max(0, (width - Gap * (columns - 1)) / columns), total = 0;
        for (int i = 0; i < InternalChildren.Count; i += columns)
        {
            double height = 0;
            for (int c = 0; c < columns && i + c < InternalChildren.Count; ++c)
            { var child = InternalChildren[i + c]; child.Measure(new(cell, double.PositiveInfinity)); height = Math.Max(height, child.DesiredSize.Height); }
            total += height;
        }
        return new(width, total);
    }
    protected override Size ArrangeOverride(Size finalSize)
    {
        int columns = Math.Max(1, measuredColumns);
        double cell = Math.Max(0, (finalSize.Width - Gap * (columns - 1)) / columns), y = 0;
        for (int i = 0; i < InternalChildren.Count; i += columns)
        {
            double height = 0;
            for (int c = 0; c < columns && i + c < InternalChildren.Count; ++c) height = Math.Max(height, InternalChildren[i + c].DesiredSize.Height);
            for (int c = 0; c < columns && i + c < InternalChildren.Count; ++c) InternalChildren[i + c].Arrange(new Rect(c * (cell + Gap), y, cell, height));
            y += height;
        }
        return finalSize;
    }
}
