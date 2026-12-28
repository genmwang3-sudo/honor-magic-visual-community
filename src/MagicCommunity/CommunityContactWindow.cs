using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Automation.Peers;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace MagicCommunity;

internal sealed partial class CommunityContactWindow : CommunityWindow
{
    internal const string GroupNumber = "1108281645";
    private static WeakReference<CommunityContactWindow>? current;
    private readonly DispatcherTimer reset = new();
    private readonly TextBox number = new() {
        Text = GroupNumber, IsReadOnly = true, IsUndoEnabled = false, Style = null,
        FontSize = 16, FontWeight = FontWeights.SemiBold, Padding = new(0), BorderThickness = new(0),
        Background = Brushes.Transparent, VerticalContentAlignment = VerticalAlignment.Center
    };
    private readonly Button copy = new() {
        Width = 23, Height = 23, Foreground = Brushes.White, BorderThickness = new(0),
        Padding = new(0), VerticalContentAlignment = VerticalAlignment.Center, IsDefault = true
    };
    private readonly TextBlock feedback = new() { FontSize = 12, TextAlignment = TextAlignment.Center, Height = 22, Margin = new(0,7,0,0) };
    private readonly Action<string> write;
    private bool darkTheme;

    internal static void Open(string root)
    {
        if (current?.TryGetTarget(out var window) == true && window.IsLoaded) {
            if (window.WindowState == WindowState.Minimized) window.WindowState = WindowState.Normal;
            window.Activate();
            return;
        }
        window = new(root, null, Clipboard.SetText);
        current = new(window);
        window.Show();
    }

    internal CommunityContactWindow(string? root, bool? dark, Action<string> write)
    {
        this.write = write;
        Title = "QQ 交流群";
        Width = 469; Height = 514; MinWidth = 280; MinHeight = 350;
        WindowStartupLocation = WindowStartupLocation.CenterScreen;
        Background = Brushes.Transparent;
        FontFamily = CommunityFont.Family;
        FontSize = 13;
        UseLayoutRounding = true;
        var theme = new NativeWpfTheme(dark);
        theme.Apply(this);
        var chrome = new NativeSmoothBorder { CornerRadius = new(NativeWpfTheme.FloatingRadius) };
        var body = new StackPanel { Width = 300 };
        chrome.Child = new Viewbox { Child = body, Stretch = Stretch.Uniform, StretchDirection = StretchDirection.DownOnly, Margin = new(8) };
        Content = chrome;

        static NativeSmoothBorder Picture(string file, string name, int side, int radius, int padding)
        {
            var bitmap = new BitmapImage(new Uri("pack://application:,,,/MagicCommunity;component/" + file));
            var image = new Image { Source = bitmap, Stretch = Stretch.Uniform };
            AutomationProperties.SetName(image, name);
            return new NativeSmoothBorder {
                Width = side, Height = side, CornerRadius = new(radius), Padding = new(padding),
                Background = Brushes.White, Child = image, HorizontalAlignment = HorizontalAlignment.Center
            };
        }

        body.Children.Add(new Border { Height = 29 });
        body.Children.Add(Picture("ContactQQ.jpg", "QQ", 63, 14, 0));
        var headline = new TextBlock { Text = "扫码加入交流群", FontSize = 21, FontWeight = FontWeights.SemiBold,
            TextAlignment = TextAlignment.Center, Margin = new(0,8,0,0), Height = 27 };
        var hint = new TextBlock { Text = "使用手机 QQ 扫描下方二维码", FontSize = 12, TextAlignment = TextAlignment.Center,
            Margin = new(0,2,0,0), Height = 17 };
        body.Children.Add(headline);
        body.Children.Add(hint);
        var qr = Picture("ContactGroup.jpg", "QQ 交流群二维码，群号 " + GroupNumber, 190, 15, 6);
        qr.Margin = new(0,15,0,0);
        body.Children.Add(qr);

        var row = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        var label = new TextBlock { Text = "群号", FontSize = 11, VerticalAlignment = VerticalAlignment.Center };
        row.Children.Add(label);
        var divider = new Border { Width = 1, Height = 13, Margin = new(7,0,7,0) };
        row.Children.Add(divider);
        AutomationProperties.SetName(number, "QQ群号");
        row.Children.Add(number);
        copy.Margin = new(8,0,0,0);
        row.Children.Add(copy);
        var pill = new NativeSmoothBorder { Height = 38, CornerRadius = new(11), Child = row,
            HorizontalAlignment = HorizontalAlignment.Center, Margin = new(0,13,0,0), Padding = new(13,0,5,0), BorderThickness = new(1) };
        body.Children.Add(pill);
        AutomationProperties.SetLiveSetting(feedback, AutomationLiveSetting.Polite);
        body.Children.Add(feedback);

        void Refresh()
        {
            theme = new(dark);
            darkTheme = theme.Dark;
            chrome.Background = NativeWindowMaterial.Background(this, theme, NativeWindowMaterial.Preference(root));
            headline.Foreground = number.Foreground = feedback.Foreground = theme.Ink;
            hint.Foreground = label.Foreground = theme.Muted;
            pill.Background = theme.WindowCard;
            divider.Background = pill.BorderBrush = theme.Divider;
            if (!reset.IsEnabled) SetFeedback(null);
        }
        NativeWindowMaterial.WatchPreference(this, root, Refresh);
        NativePowerSubscription? power = null;
        HwndSource? source = null;
        IntPtr Changed(IntPtr hwnd, int message, IntPtr w, IntPtr l, ref bool handled)
        {
            if (message is 0x1a or 0x218 or 0x31a or 0x320) Refresh();
            return IntPtr.Zero;
        }
        SourceInitialized += (_, _) => {
            source = HwndSource.FromHwnd(new WindowInteropHelper(this).Handle);
            source?.AddHook(Changed);
            power = new(this, Refresh);
            Refresh();
        };
        Closed += (_, _) => { reset.Stop(); power?.Dispose(); source?.RemoveHook(Changed); };
        reset.Tick += (_, _) => SetFeedback(null);
        copy.Click += (_, _) => CopyGroup();
        PreviewKeyDown += (_, e) => {
            if (e.Key == Key.Escape) { e.Handled = true; Close(); }
            else if (e.Key == Key.C && Keyboard.Modifiers == ModifierKeys.Control) {
                e.Handled = true;
                if (!e.IsRepeat) CopyGroup();
            }
        };
        Loaded += (_, _) => copy.Focus();
        Refresh();
    }

    private void CopyGroup()
    {
        try { write(GroupNumber); }
        catch (Exception ex) when (ex is ExternalException or System.Security.SecurityException or InvalidOperationException) {
            number.Focus();
            number.SelectAll();
            SetFeedback(false);
            return;
        }
        SetFeedback(true);
    }

    private void SetFeedback(bool? success)
    {
        reset.Stop();
        string message = success switch { true => "已复制群号", false => "复制失败，已选中群号，请手动复制", _ => "" };
        feedback.Text = message;
        copy.ToolTip = success == null ? "复制群号" : message;
        AutomationProperties.SetName(copy, "复制群号 " + GroupNumber);
        var glyph = CommunityLucideIcon.Create(success == true ? "check" : "copy", Brushes.White);
        glyph.Width = glyph.Height = 12;
        copy.Content = glyph;
        if (success == null) {
            copy.SetResourceReference(Control.BackgroundProperty, NativeWpfTheme.AccentKey(darkTheme));
            return;
        }
        copy.Background = new SolidColorBrush(success.Value ? Color.FromRgb(11,127,91) : Color.FromRgb(181,58,47));
        UIElementAutomationPeer.FromElement(feedback)?.RaiseAutomationEvent(AutomationEvents.LiveRegionChanged);
        reset.Interval = TimeSpan.FromMilliseconds(success.Value ? 2200 : 2600);
        reset.Start();
    }
}
