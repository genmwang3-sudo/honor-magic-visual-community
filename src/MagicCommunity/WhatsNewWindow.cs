using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Threading;

namespace MagicCommunity;

internal sealed class WhatsNewWindow : CommunityWindow
{
    internal const string CurrentReleaseId = "0.8.2-r3-custom.10";
    private static WhatsNewWindow? active;

    private readonly AppController controller;
    private readonly Action<string?> openSettings;
    private readonly bool dark;
    private readonly bool allowMotion;
    private readonly NativeSmoothBorder root;
    private readonly StackPanel layout;
    private bool markedSeen;
    private bool exiting;
    private bool closeCompleted;

    internal static void TryShowOnFirstLaunch(AppController controller, Action<string?> openSettings)
    {
        var prefs = CommunityPreferences.Load(controller.Root);
        if (string.Equals(prefs.LastSeenWhatsNewVersion, CurrentReleaseId, StringComparison.Ordinal))
            return;

        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(1200) };
        timer.Tick += (_, _) =>
        {
            timer.Stop();
            try
            {
                var latest = CommunityPreferences.Load(controller.Root);
                if (string.Equals(latest.LastSeenWhatsNewVersion, CurrentReleaseId, StringComparison.Ordinal))
                    return;
                ShowManual(controller, openSettings);
            }
            catch (Exception ex) when (ex is not OutOfMemoryException)
            {
                controller.Log("whats_new_show_failed", new { error = ex.ToString() });
            }
        };
        timer.Start();
    }

    internal static void ShowManual(AppController controller, Action<string?> openSettings)
    {
        try
        {
            if (active is { IsLoaded: true })
            {
                if (active.WindowState == WindowState.Minimized) active.WindowState = WindowState.Normal;
                active.Activate();
                return;
            }
            var window = new WhatsNewWindow(controller, openSettings);
            active = window;
            window.Show();
            window.Activate();
        }
        catch (Exception ex) when (ex is not OutOfMemoryException)
        {
            controller.Log("whats_new_show_failed", new { error = ex.ToString() });
        }
    }

    private WhatsNewWindow(AppController controller, Action<string?> openSettings)
    {
        this.controller = controller;
        this.openSettings = openSettings;
        AppearanceRoot = controller.Root;

        var prefs = CommunityPreferences.Load(controller.Root);
        var palette = new NativeWpfTheme();
        dark = palette.Dark;
        palette.Apply(this);

        Title = $"Magic 视界社区版 v{AppController.Version} 新功能";
        AutomationProperties.SetName(this, Title);
        WindowStyle = WindowStyle.None;
        ResizeMode = ResizeMode.NoResize;
        ShowInTaskbar = false;
        Topmost = false;
        WindowStartupLocation = WindowStartupLocation.CenterScreen;
        Width = 540;
        SizeToContent = SizeToContent.Height;
        UseLayoutRounding = true;
        Background = Brushes.Transparent;

        bool highContrast = SystemParameters.HighContrast;
        Brush ink = highContrast ? SystemColors.WindowTextBrush : palette.Ink;
        Brush muted = highContrast
            ? SystemColors.WindowTextBrush
            : Tint(dark ? 186 : 166, dark ? 232 : 24, dark ? 236 : 30, dark ? 244 : 42);
        Brush cardFill = highContrast
            ? SystemColors.WindowBrush
            : Tint(dark ? 24 : 196, 255, 255, 255);
        Brush cardEdge = highContrast
            ? SystemColors.WindowTextBrush
            : EdgeBrush(dark);

        var root = new NativeSmoothBorder
        {
            CornerRadius = new(0),
            Padding = new(24, 20, 24, 20),
            Background = palette.MaterialBackground(prefs.Translucency),
            BorderBrush = Brushes.Transparent,
            BorderThickness = new(0)
        };
        this.root = root;
        Content = root;

        var layout = new StackPanel();
        this.layout = layout;
        root.Child = layout;

        // Header (draggable)
        var header = new DockPanel { Background = Brushes.Transparent, Margin = new(0, 0, 0, 14) };
        header.MouseLeftButtonDown += (_, e) =>
        {
            if (e.ButtonState == MouseButtonState.Pressed)
            {
                try { DragMove(); } catch { }
            }
        };

        var closeBtn = new Button
        {
            Content = "×",
            Width = 30,
            Height = 30,
            Padding = new(0),
            FontSize = 18,
            Foreground = muted,
            Background = Brushes.Transparent,
            BorderThickness = new(0),
            Cursor = Cursors.Hand,
            VerticalAlignment = VerticalAlignment.Top,
            ToolTip = "关闭 (Esc)"
        };
        AutomationProperties.SetName(closeBtn, "关闭");
        closeBtn.Click += (_, _) => Close();
        DockPanel.SetDock(closeBtn, Dock.Right);
        header.Children.Add(closeBtn);

        var titleStack = new StackPanel();
        var badge = new NativeSmoothBorder
        {
            CornerRadius = new(9),
            Padding = new(9, 3, 9, 3),
            HorizontalAlignment = HorizontalAlignment.Left,
            Margin = new(0, 0, 0, 8),
            Background = highContrast ? SystemColors.HighlightBrush : Tint(dark ? 42 : 28, 70, 148, 255)
        };
        badge.Child = new TextBlock
        {
            Text = $"v{AppController.Version} 更新亮点",
            FontSize = 11.5,
            FontWeight = FontWeights.Medium,
            Foreground = highContrast ? SystemColors.HighlightTextBrush : (dark ? Tint(255, 148, 202, 255) : Tint(255, 22, 92, 186))
        };
        titleStack.Children.Add(badge);

        titleStack.Children.Add(new TextBlock
        {
            Text = "新增功能与快捷设置",
            FontSize = 20,
            FontWeight = FontWeights.SemiBold,
            Foreground = ink
        });
        header.Children.Add(titleStack);
        layout.Children.Add(header);

        // Feature cards
        var items = new (string Icon, string Title, string Detail, string ActionLabel, string Page)[]
        {
            ("sliders-horizontal", "闲置应用软冷冻（EcoQoS + 低内存优先级）", "最小化且空闲的第三方应用整理工作集并启用 Win11 能效模式与低内存优先级，切回前台、关闭开关或退出时立即恢复", "去省电", "省电"),
            ("zap", "常用应用感知预加载", "启动 45 秒后低 I/O 优先级预热最常用的最多 5 个应用（总量 ≤ 96 MiB），全屏、节电或内存占用 ≥ 70% 自动跳过", "去省电", "省电"),
            ("palette", "全屏游戏免打扰 & 顶栏自适应融合", "全屏自动暂停后台采样并禁用浮窗热键；最大化窗口顶栏全宽无缝融合", "去桌面", "桌面"),
            ("search", "统一命令浮窗、剪贴板 & QuickLook", "Alt+Space 快速启动与实时感知新装应用，Alt+V 剪贴板历史，Space 空格秒开预览", "去桌面", "桌面")
        };

        foreach (var item in items)
        {
            var card = new NativeSmoothBorder
            {
                CornerRadius = new(12),
                Background = cardFill,
                BorderBrush = cardEdge,
                BorderThickness = new(1),
                Padding = new(14, 12, 14, 12),
                Margin = new(0, 0, 0, 9)
            };

            var row = new DockPanel();
            var icon = CommunityLucideIcon.Create(item.Icon, highContrast ? SystemColors.WindowTextBrush : palette.Accent);
            icon.Width = 18;
            icon.Height = 18;
            icon.Margin = new(0, 2, 12, 0);
            icon.VerticalAlignment = VerticalAlignment.Center;
            DockPanel.SetDock(icon, Dock.Left);
            row.Children.Add(icon);

            var navButton = new Button
            {
                Content = item.ActionLabel,
                MinWidth = 64,
                Height = 28,
                Padding = new(11, 0, 11, 0),
                FontSize = 12,
                Foreground = ink,
                Background = highContrast ? SystemColors.WindowBrush : Tint(dark ? 28 : 215, 255, 255, 255),
                BorderBrush = cardEdge,
                BorderThickness = new(1),
                VerticalAlignment = VerticalAlignment.Center,
                Margin = new(12, 0, 0, 0)
            };
            string targetPage = item.Page;
            MagicMotion.AttachPressScale(navButton, () => allowMotion, 0.95);
            navButton.Click += (_, _) =>
            {
                Close();
                openSettings(targetPage);
            };
            DockPanel.SetDock(navButton, Dock.Right);
            row.Children.Add(navButton);

            var textCol = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
            textCol.Children.Add(new TextBlock
            {
                Text = item.Title,
                FontSize = 13.5,
                FontWeight = FontWeights.SemiBold,
                Foreground = ink
            });
            textCol.Children.Add(new TextBlock
            {
                Text = item.Detail,
                FontSize = 12,
                Foreground = muted,
                TextWrapping = TextWrapping.Wrap,
                Margin = new(0, 3, 0, 0)
            });
            row.Children.Add(textCol);

            card.Child = row;
            layout.Children.Add(card);
        }

        // Footer
        var footer = new DockPanel { Margin = new(2, 8, 0, 0) };
        var okButton = new Button
        {
            Content = "我知道了",
            MinWidth = 92,
            Height = 32,
            Padding = new(18, 0, 18, 0),
            FontSize = 13,
            FontWeight = FontWeights.Medium,
            Foreground = highContrast ? SystemColors.HighlightTextBrush : Brushes.White,
            BorderThickness = new(0)
        };
        if (highContrast) okButton.Background = SystemColors.HighlightBrush;
        else okButton.SetResourceReference(Control.BackgroundProperty, NativeWpfTheme.AccentKey(dark));
        MagicMotion.AttachPressScale(okButton, () => allowMotion, 0.96);
        okButton.Click += (_, _) => Close();
        DockPanel.SetDock(okButton, Dock.Right);
        footer.Children.Add(okButton);

        footer.Children.Add(new TextBlock
        {
            Text = "可在 设置 → 关于 随时重新查看",
            FontSize = 11.5,
            Foreground = muted,
            VerticalAlignment = VerticalAlignment.Center
        });
        layout.Children.Add(footer);

        allowMotion = MagicMotion.Allowed(prefs);
        layout.Opacity = allowMotion ? 0 : 1;

        SourceInitialized += (_, _) =>
        {
            var handle = new WindowInteropHelper(this).Handle;
            if (handle != IntPtr.Zero)
            {
                var bg = NativeWindowMaterial.Background(this, palette, prefs.Translucency);
                root.Background = highContrast ? SystemColors.WindowBrush : bg;
            }
        };
        ContentRendered += (_, _) =>
            MagicMotion.EnterPanel(layout, allowMotion, offsetY: 8, startScale: 1.0, ms: MagicMotion.ModalEnterMs);
        PreviewKeyDown += (_, e) =>
        {
            if (e.Key == Key.Escape)
            {
                e.Handled = true;
                Close();
            }
        };
        Closed += (_, _) =>
        {
            if (ReferenceEquals(active, this)) active = null;
            MarkSeen(controller);
        };
    }

    protected override void OnClosing(System.ComponentModel.CancelEventArgs e)
    {
        base.OnClosing(e);
        if (e.Cancel || closeCompleted || !allowMotion || !IsVisible || Dispatcher.HasShutdownStarted) return;
        e.Cancel = true;
        if (exiting) return;
        exiting = true;
        MagicMotion.ExitPanel(layout, true, () =>
        {
            if (Dispatcher.HasShutdownStarted || !IsLoaded) return;
            closeCompleted = true;
            Close();
        }, offsetY: 5, endScale: 1.0, ms: MagicMotion.ModalExitMs);
    }

    private void MarkSeen(AppController target)
    {
        if (markedSeen || target.Store.ReadOnly) return;
        markedSeen = true;
        try
        {
            var latest = CommunityPreferences.Load(target.Root);
            if (string.Equals(latest.LastSeenWhatsNewVersion, CurrentReleaseId, StringComparison.Ordinal))
                return;
            latest.LastSeenWhatsNewVersion = CurrentReleaseId;
            latest.Save(target);
        }
        catch (Exception error)
        {
            target.Log("whats_new_mark_seen_failed", new { error = error.Message });
        }
    }

    private static Brush Tint(int a, int r, int g, int b)
    {
        var brush = new SolidColorBrush(Color.FromArgb((byte)a, (byte)r, (byte)g, (byte)b));
        brush.Freeze();
        return brush;
    }

    private static LinearGradientBrush EdgeBrush(bool darkMode)
    {
        var brush = new LinearGradientBrush(new GradientStopCollection
        {
            new(darkMode ? Color.FromArgb(41, 255, 255, 255) : Color.FromArgb(224, 255, 255, 255), 0),
            new(darkMode ? Color.FromArgb(15, 255, 255, 255) : Color.FromArgb(26, 20, 23, 28), 1)
        }, new Point(0, 0), new Point(0, 1));
        brush.Freeze();
        return brush;
    }
}
