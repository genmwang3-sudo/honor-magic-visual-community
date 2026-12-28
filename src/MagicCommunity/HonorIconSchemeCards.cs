using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

internal static class HonorIconSchemeCards
{
    internal static BitmapImage? ReadPreview(string file)
    {
        try
        {
            using var input=File.OpenRead(file);
            // Match the renderer's per-asset budget before WPF allocates pixels.
            if(input.Length is 0 or > 2*1024*1024)return null;
            var frame=new PngBitmapDecoder(input,BitmapCreateOptions.DelayCreation,BitmapCacheOption.OnDemand).Frames[0];
            if(frame.PixelWidth is <1 or >2048||frame.PixelHeight is <1 or >2048)return null;
            input.Position=0;
            var image=new BitmapImage();
            image.BeginInit();
            image.CacheOption=BitmapCacheOption.OnLoad;
            if(frame.PixelWidth>=frame.PixelHeight)image.DecodePixelWidth=96;
            else image.DecodePixelHeight=96;
            image.StreamSource=input;
            image.EndInit();
            image.Freeze();
            return image;
        }
        catch(Exception error) when(error is IOException or UnauthorizedAccessException or FormatException
            or NotSupportedException or ArgumentException or InvalidOperationException or OverflowException
            or System.Runtime.InteropServices.COMException)
        {
            return null;
        }
    }

    internal static StackPanel Create(bool dark, string selected, bool enabled, Action<string> choose)
    {
        var palette = new NativeWpfTheme(dark);
        var rows = new StackPanel();
        var template = CommunitySettingsPresentation.FlatActionTemplate(typeof(RadioButton));
        string group = "honor-" + Guid.NewGuid().ToString("N");
        foreach (var (id, label, directory) in new[]
        {
            ("honor-white", "荣耀 · 白底", "DockIcon-白底"),
            ("honor-translucent", "荣耀 · 通透", "DockIcon-通透")
        })
        {
            if (rows.Children.Count > 0) rows.Children.Add(CommunitySettingsPresentation.Divider(palette.Divider));
            bool active = selected == id;
            var content = new Grid { VerticalAlignment = VerticalAlignment.Center };
            content.ColumnDefinitions.Add(new() { Width = new(1, GridUnitType.Star) });
            content.ColumnDefinitions.Add(new() { Width = GridLength.Auto });
            content.ColumnDefinitions.Add(new() { Width = GridLength.Auto });
            var title = new TextBlock
            {
                Text = label, FontSize = SettingsType.Body, VerticalAlignment = VerticalAlignment.Center,
                TextWrapping = TextWrapping.Wrap, Margin = new(0, 0, 10, 0), Foreground = palette.Ink
            };
            content.Children.Add(title);

            var images = new UniformGrid { Columns = 4, VerticalAlignment = VerticalAlignment.Center };
            foreach (string name in new[] { "msedge", "QQ", "Steam", "Weixin" })
            {
                string file = Path.Combine(AppContext.BaseDirectory, "honor-icons", "library", directory, name + ".png");
                var cell = new Grid { Width = 36, MinHeight = 32, Margin = new(1, 0, 1, 0) };
                if (ReadPreview(file) is { } image)
                {
                    cell.Children.Add(new Image { Source = image, MaxWidth = 32, MaxHeight = 32, ToolTip = name });
                }
                else
                {
                    cell.Children.Add(new TextBlock
                    {
                        Text = "素材暂缺", FontSize = SettingsType.Caption, Foreground = palette.Muted,
                        TextWrapping = TextWrapping.Wrap, TextAlignment = TextAlignment.Center,
                        VerticalAlignment = VerticalAlignment.Center
                    });
                }
                images.Children.Add(cell);
            }
            Grid.SetColumn(images, 1);
            content.Children.Add(images);

            var mark = CommunityLucideIcon.Create("check", SystemColors.HighlightBrush);
            mark.Margin = new(14, 0, 0, 0);
            mark.Visibility = active ? Visibility.Visible : Visibility.Hidden;
            Grid.SetColumn(mark, 2);
            content.Children.Add(mark);

            var radio = new RadioButton
            {
                Tag = id, GroupName = group, IsChecked = active, IsEnabled = enabled,
                Content = content, Template = template, MinHeight = 52,
                Padding = new(0, 8, 0, 8),
                HorizontalContentAlignment = HorizontalAlignment.Stretch,
                VerticalContentAlignment = VerticalAlignment.Center,
                Background = Brushes.Transparent
            };
            AutomationProperties.SetName(radio, label);
            radio.Checked += (_, _) => choose(id);
            rows.Children.Add(radio);
        }
        return rows;
    }
}
