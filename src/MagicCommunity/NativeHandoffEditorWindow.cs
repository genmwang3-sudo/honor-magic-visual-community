using System.Windows;
using System.Windows.Controls;
using System.Windows.Interop;
using System.Windows.Media;

namespace MagicCommunity;

// An ordinary owned application surface, independent of the desktop renderer.
// Losing activation, releasing the launching mouse button, or hiding a desktop
// page never closes this window. Only explicit close actions run CloseGuard.
internal sealed class NativeHandoffEditorWindow : CommunityWindow
{
    internal readonly Grid InputRoot = new();
    internal readonly TextBlock Status = new() { TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center };
    internal Action? PrepareSource;
    internal Func<bool>? CloseGuard;
    internal Action<string>? Command;
    internal event Action<NativeWpfTheme>? PaletteChanged;
    // The normal resizable caption window's outside contour belongs to DWM.
    // A second 16-DIP full-client mask cut a different bottom-right arc into it.
    // Keep the smooth-border root type (no auto contour adorner), with a square
    // client fill reaching the system frame; internal controls retain radii.
    private readonly Border chrome = new NativeSmoothBorder() { CornerRadius = new(0) };
    private readonly TextBlock heading = new() { Text = "编辑交接内容", FontSize = 18, FontWeight = FontWeights.SemiBold };
    private readonly Button insert = new() { Content = "插入文件", Height = 36, Padding = new(16, 0, 16, 0) };
    private readonly Button copy = new() { Content = "复制", Height = 36, Padding = new(16, 0, 16, 0), Margin = new(10, 0, 0, 0) };
    private readonly Button done = new() { Content = "完成", Height = 36, MinWidth = 82, Margin = new(10, 0, 0, 0) };
    private readonly string preferenceRoot;
    private readonly bool? previewTheme;
    private HwndSource? source;
    private NativePowerSubscription? power;
    private bool forced, closed;

    internal NativeHandoffEditorWindow(string preferenceRoot, bool? dark = null)
    {
        AppearanceRoot=preferenceRoot;
        this.preferenceRoot = preferenceRoot; previewTheme = dark;
        Title = "文本交接台"; Width = 640; Height = 420; MinWidth = 380; MinHeight = 280;
        WindowStartupLocation = WindowStartupLocation.Manual;
        ResizeMode = ResizeMode.CanResize; ShowInTaskbar = true;
        var panel = new Grid { Margin = new(20, 14, 20, 20) };
        panel.RowDefinitions.Add(new() { Height = GridLength.Auto });
        panel.RowDefinitions.Add(new() { Height = new(1, GridUnitType.Star) });
        panel.RowDefinitions.Add(new() { Height = GridLength.Auto });
        heading.Margin = new(0, 0, 0, 14); panel.Children.Add(heading);
        Grid.SetRow(InputRoot, 1); panel.Children.Add(InputRoot);
        var footer = new DockPanel { Margin = new(0, 14, 0, 0), LastChildFill = true };
        var actions = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        actions.Children.Add(copy); actions.Children.Add(done); DockPanel.SetDock(actions, Dock.Right); footer.Children.Add(actions);
        DockPanel.SetDock(insert, Dock.Left); footer.Children.Add(insert); Status.Margin = new(12, 0, 0, 0); footer.Children.Add(Status);
        Grid.SetRow(footer, 2); panel.Children.Add(footer); chrome.Child = panel; Content = chrome;
        insert.Click += (_, _) => Command?.Invoke("insert"); copy.Click += (_, _) => Command?.Invoke("copy"); done.Click += (_, _) => Close();
        Closing += (_, e) => { if (!forced && CloseGuard?.Invoke() == false) e.Cancel = true; };
        SourceInitialized += (_, _) => {
            source = HwndSource.FromHwnd(new WindowInteropHelper(this).Handle); source?.AddHook(WindowMessage);
            power = new(this, ApplyAppearance); ApplyAppearance();
        };
        Closed += (_, _) => { closed = true; power?.Dispose(); source?.RemoveHook(WindowMessage); source = null; };
        NativeWindowMaterial.WatchPreference(this, preferenceRoot, ApplyAppearance); ApplyAppearance();
    }

    protected override void OnSourceInitialized(EventArgs e)
    {
        // Geometry and normal-band Z order precede caption/material setup.
        var prepare=PrepareSource;PrepareSource=null;prepare?.Invoke();
        base.OnSourceInitialized(e);
    }

    private IntPtr WindowMessage(IntPtr h, int message, IntPtr w, IntPtr l, ref bool handled)
    {
        if (message is 0x1a or 0x218 or 0x31a or 0x320) ApplyAppearance();
        return IntPtr.Zero;
    }
    internal void ApplyAppearance()
    {
        var theme = new NativeWpfTheme(previewTheme); theme.Apply(this);
        chrome.Background = NativeWindowMaterial.Background(this, theme, NativeWindowMaterial.Preference(preferenceRoot));
        heading.Foreground = theme.Ink; Status.Foreground = theme.Muted;
        done.Foreground = Brushes.White; done.SetResourceReference(Control.BackgroundProperty, NativeWpfTheme.AccentKey(theme.Dark)); done.BorderThickness = new(0);
        PaletteChanged?.Invoke(theme);
    }
    internal bool TryClose() { if (closed) return true; Close(); return closed; }
    internal void ForceClose() { if (closed) return; forced = true; Close(); }
}
