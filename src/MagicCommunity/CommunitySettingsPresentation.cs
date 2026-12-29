using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Media;

namespace MagicCommunity;

// The settings window has its own type scale. Compact top-bar panels keep NativePanelType.
internal static class SettingsType
{
    internal const double Caption = 12;
    internal const double Body = 14;
    internal const double Title = 13.5;
    internal const double Page = 22;
    internal const double Metric = 18;
}

internal static class CommunitySettingsPresentation
{
    internal const string HoverBrush = "CommunitySettings.HoverBrush";

    internal static StackPanel Heading(string title, string icon, Brush ink, bool page)
    {
        var content = new StackPanel { Orientation = Orientation.Horizontal };
        if (!page)
        {
            var glyph = CommunityLucideIcon.Create(icon, ink);
            glyph.Width = 14;
            glyph.Height = 14;
            glyph.Opacity = 0.78;
            glyph.Margin = new(0, 0, 8, 0);
            content.Children.Add(glyph);
        }
        var label = new TextBlock
        {
            Text = title,
            FontSize = page ? SettingsType.Page : SettingsType.Title,
            FontWeight = page ? FontWeights.SemiBold : FontWeights.Medium,
            Opacity = page ? 1 : 0.88,
            Foreground = ink,
            VerticalAlignment = VerticalAlignment.Center
        };
        AutomationProperties.SetHeadingLevel(label, page ? AutomationHeadingLevel.Level1 : AutomationHeadingLevel.Level2);
        content.Children.Add(label);
        return content;
    }

    internal static Border Divider(Brush brush) => new Border()
    {
        Height = 1,
        Background = brush,
        SnapsToDevicePixels = true,
        IsHitTestVisible = false
    };

    internal static ControlTemplate FlatActionTemplate(Type controlType, bool rowFeedback = true)
    {
        static Binding Parent(string name) => new(name) { RelativeSource = RelativeSource.TemplatedParent };
        var root = new FrameworkElementFactory(typeof(Grid));
        root.SetBinding(Panel.BackgroundProperty, Parent(nameof(Control.Background)));
        var hover = new FrameworkElementFactory(typeof(NativeSmoothBorder), "HoverFilm");
        hover.SetResourceReference(Border.BackgroundProperty, HoverBrush);
        hover.SetValue(Border.CornerRadiusProperty, new CornerRadius(8));
        hover.SetValue(FrameworkElement.MarginProperty, new Thickness(4, 2, 4, 2));
        hover.SetValue(UIElement.VisibilityProperty, Visibility.Collapsed);
        hover.SetValue(UIElement.IsHitTestVisibleProperty, false);
        if (rowFeedback) root.AppendChild(hover);

        var focus = new FrameworkElementFactory(typeof(NativeSmoothBorder), "FocusMark");
        focus.SetResourceReference(Border.BackgroundProperty,
            SystemParameters.HighContrast ? SystemColors.HighlightBrushKey : SystemColors.AccentColorBrushKey);
        focus.SetValue(FrameworkElement.WidthProperty, 2d);
        focus.SetValue(FrameworkElement.HorizontalAlignmentProperty, HorizontalAlignment.Left);
        focus.SetValue(FrameworkElement.MarginProperty, new Thickness(0, 7, 0, 7));
        focus.SetValue(UIElement.VisibilityProperty, Visibility.Collapsed);
        focus.SetValue(UIElement.IsHitTestVisibleProperty, false);
        if (rowFeedback) root.AppendChild(focus);

        var inset = new FrameworkElementFactory(typeof(NativeSmoothBorder));
        inset.SetBinding(Border.PaddingProperty, Parent(nameof(Control.Padding)));
        var content = new FrameworkElementFactory(typeof(ContentPresenter));
        content.SetBinding(ContentPresenter.ContentProperty, Parent(nameof(ContentControl.Content)));
        content.SetBinding(FrameworkElement.HorizontalAlignmentProperty, Parent(nameof(Control.HorizontalContentAlignment)));
        content.SetBinding(FrameworkElement.VerticalAlignmentProperty, Parent(nameof(Control.VerticalContentAlignment)));
        inset.AppendChild(content);
        root.AppendChild(inset);

        var template = new ControlTemplate(controlType) { VisualTree = root };
        if (!rowFeedback) return template;
        var pointer = new MultiTrigger();
        pointer.Conditions.Add(new System.Windows.Condition(UIElement.IsMouseOverProperty, true));
        pointer.Conditions.Add(new System.Windows.Condition(UIElement.IsEnabledProperty, true));
        pointer.Setters.Add(new Setter(UIElement.VisibilityProperty, Visibility.Visible, "HoverFilm"));
        template.Triggers.Add(pointer);
        var keyboard = new Trigger { Property = UIElement.IsKeyboardFocusWithinProperty, Value = true };
        keyboard.Setters.Add(new Setter(UIElement.VisibilityProperty, Visibility.Visible, "FocusMark"));
        template.Triggers.Add(keyboard);
        return template;
    }
}
