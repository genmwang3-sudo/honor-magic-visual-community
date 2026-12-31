using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

internal enum CommandPaletteMode { Launch, Clipboard }

internal sealed class CommandPaletteWindow : CommunityWindow
{
    private const int GridColumns = 9;
    private const int CollapsedGridLimit = 18;
    private const int ExpandedGridLimit = 90;
    private const int MaxClipThumbCache = 32;
    private const long DeactivateGraceMs = 220;
    private readonly Dictionary<string, ImageSource?> clipThumbCache = new(StringComparer.OrdinalIgnoreCase);
    private int clipRefreshGeneration;

    private readonly AppController controller;
    private readonly QuickLaunchService launcher;
    private readonly ClipboardHistoryService clipboard;
    private readonly Action<CommandPaletteMode>? onModeChanged;

    private readonly NativeSmoothBorder rootBorder;
    private readonly StackPanel shell = new();
    private readonly Border modeBadge = new();
    private readonly TextBox searchBox = new();
    private readonly TextBlock placeholder = new();
    private readonly Border rightHeaderBadge = new();

    private readonly StackPanel launchView = new();
    private readonly DockPanel launchSectionBar = new();
    private readonly TextBlock launchSectionTitle = new();
    private readonly TextBlock expandToggleText = new();
    private readonly ScrollViewer launchScroll = new();
    private readonly UniformGrid launchGrid = new() { Columns = GridColumns };
    private readonly ListBox launchListBox = new();

    private readonly StackPanel clipboardView = new();
    private readonly Grid tabHost = new();
    private readonly StackPanel tabRow = new();
    private readonly Border tabIndicator = new();
    private readonly ListBox clipListBox = new();
    private readonly Border clipRail = new();
    private readonly Button railPasteBtn = new();
    private readonly Button railCopyBtn = new();
    private readonly Button railOcrBtn = new();
    private readonly Button railPinBtn = new();
    private readonly Button railDeleteBtn = new();
    private CancellationTokenSource? ocrCancellation;
    private bool ocrBusy;

    private Brush ink, muted, accent, accentSoft, itemHover, divider, popupSurface, danger, cardEdge, clipChipBg;
    private bool dark;
    private CommandPaletteMode mode = CommandPaletteMode.Launch;
    private string clipCategory = "all";
    private string? lastPinnedClipId;
    private IntPtr previousForeground;
    private long openedAtTicks;
    private int visibilityGeneration;
    private bool isDismissing;
    private bool materialApplied;
    private bool refreshing;
    private bool gridModeActive;
    private bool gridExpanded;
    private int gridSelectedIndex;

    internal bool IsOpen => IsVisible && !isDismissing;
    private bool MotionAllowed() => MagicMotion.Allowed(controller.Root);

    private List<QuickLaunchEntry> currentApps = [];
    private List<Border> currentGridTiles = [];
    private List<ClipboardEntry> currentClips = [];

    internal CommandPaletteMode CurrentMode => mode;

    internal CommandPaletteWindow(
        AppController controller,
        QuickLaunchService launcher,
        ClipboardHistoryService clipboard,
        Action<CommandPaletteMode>? onModeChanged = null)
    {
        this.controller = controller;
        this.launcher = launcher;
        this.clipboard = clipboard;
        this.onModeChanged = onModeChanged;
        AppearanceRoot = controller.Root;

        var palette = new NativeWpfTheme();
        ApplyThemeBrushes(palette);
        palette.Apply(this);

        Title = "Magic 命令浮窗";
        WindowStyle = WindowStyle.None;
        ResizeMode = ResizeMode.NoResize;
        ShowInTaskbar = false;
        Topmost = true;
        AllowsTransparency = false;
        UseLayoutRounding = true;
        Width = 780;
        SizeToContent = SizeToContent.Height;
        MaxHeight = 560;
        Background = Brushes.Transparent;
        Foreground = ink;

        rootBorder = new NativeSmoothBorder
        {
            CornerRadius = new(0),
            Background = palette.MaterialBackground(CommunityPreferences.Load(controller.Root).Translucency),
            BorderBrush = Brushes.Transparent,
            BorderThickness = new(0)
        };
        Content = rootBorder;

        rootBorder.Child = shell;

        // 1. Unified single omni-search header (58 DIP)
        var header = new Grid { Height = 58, Margin = new(16, 2, 16, 0) };
        header.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        header.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        header.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

        // ZTools clipboard pill badge: [ 📋 剪贴板  clipboard × ]
        modeBadge.CornerRadius = new(16);
        modeBadge.Padding = new(4, 3, 10, 3);
        modeBadge.Margin = new(0, 0, 10, 0);
        modeBadge.VerticalAlignment = VerticalAlignment.Center;
        modeBadge.Background = clipChipBg;
        var badgeRow = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        var badgeIconWrap = new Border
        {
            Width = 24,
            Height = 24,
            CornerRadius = new(12),
            Background = accent,
            Margin = new(0, 0, 7, 0),
            Child = CenterIcon("clipboard-list", 13, Brushes.White)
        };
        badgeRow.Children.Add(badgeIconWrap);
        badgeRow.Children.Add(new TextBlock
        {
            Text = "剪贴板",
            FontSize = 14,
            FontWeight = FontWeights.SemiBold,
            Foreground = ink,
            VerticalAlignment = VerticalAlignment.Center
        });
        badgeRow.Children.Add(new TextBlock
        {
            Text = "  clipboard",
            FontSize = 12,
            Foreground = muted,
            VerticalAlignment = VerticalAlignment.Center
        });
        var badgeClose = new TextBlock
        {
            Text = "  ×",
            FontSize = 15,
            Foreground = muted,
            VerticalAlignment = VerticalAlignment.Center,
            Cursor = Cursors.Hand
        };
        badgeClose.MouseLeftButtonDown += (_, e) => { e.Handled = true; SwitchMode(CommandPaletteMode.Launch); };
        badgeRow.Children.Add(badgeClose);
        modeBadge.Child = badgeRow;
        Grid.SetColumn(modeBadge, 0);
        header.Children.Add(modeBadge);

        var inputLayer = new Grid { VerticalAlignment = VerticalAlignment.Center };
        placeholder.FontSize = 20;
        placeholder.Foreground = muted;
        placeholder.Opacity = 0.65;
        placeholder.VerticalAlignment = VerticalAlignment.Center;
        placeholder.IsHitTestVisible = false;
        placeholder.Margin = new(2, 0, 0, 0);
        inputLayer.Children.Add(placeholder);

        searchBox.FontSize = 20;
        searchBox.Foreground = ink;
        searchBox.CaretBrush = ink;
        searchBox.Background = Brushes.Transparent;
        searchBox.BorderThickness = new(0);
        searchBox.VerticalContentAlignment = VerticalAlignment.Center;
        searchBox.Padding = new(0, 4, 0, 4);
        searchBox.Template = TransparentTextBoxTemplate();
        searchBox.TextChanged += (_, _) => OnQueryChanged();
        searchBox.PreviewKeyDown += OnSearchKeyDown;
        inputLayer.Children.Add(searchBox);
        Grid.SetColumn(inputLayer, 1);
        header.Children.Add(inputLayer);

        rightHeaderBadge.Width = 34;
        rightHeaderBadge.Height = 34;
        rightHeaderBadge.CornerRadius = new(17);
        rightHeaderBadge.Margin = new(10, 0, 0, 0);
        rightHeaderBadge.VerticalAlignment = VerticalAlignment.Center;
        rightHeaderBadge.Cursor = Cursors.Hand;
        rightHeaderBadge.MouseLeftButtonUp += (_, _) =>
        {
            if (mode == CommandPaletteMode.Launch)
            {
                Dismiss();
                controller.OpenSettingsPage?.Invoke(null);
            }
            else
            {
                SwitchMode(CommandPaletteMode.Launch);
            }
        };
        Grid.SetColumn(rightHeaderBadge, 2);
        header.Children.Add(rightHeaderBadge);
        shell.Children.Add(header);

        // 2. Launch view (Figure 2: compact 9-column icon grid + expand toggle)
        launchSectionBar.Margin = new(18, 2, 18, 6);
        expandToggleText.FontSize = 12;
        expandToggleText.Foreground = muted;
        expandToggleText.Cursor = Cursors.Hand;
        expandToggleText.VerticalAlignment = VerticalAlignment.Center;
        expandToggleText.MouseLeftButtonUp += (_, _) =>
        {
            gridExpanded = !gridExpanded;
            RefreshResults();
            MagicMotion.PulseStatus(launchGrid, MotionAllowed());
            searchBox.Focus();
        };
        DockPanel.SetDock(expandToggleText, Dock.Right);
        launchSectionBar.Children.Add(expandToggleText);

        launchSectionTitle.Text = "最近使用";
        launchSectionTitle.FontSize = 13;
        launchSectionTitle.FontWeight = FontWeights.SemiBold;
        launchSectionTitle.Foreground = ink;
        launchSectionTitle.VerticalAlignment = VerticalAlignment.Center;
        launchSectionBar.Children.Add(launchSectionTitle);
        launchView.Children.Add(launchSectionBar);

        var scrollBarStyle = CommunitySettingsWindow.SettingsScrollBarStyle();
        launchScroll.VerticalScrollBarVisibility = ScrollBarVisibility.Auto;
        launchScroll.HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled;
        launchScroll.MaxHeight = 420;
        launchScroll.Padding = new(12, 0, 12, 12);
        launchScroll.Resources.Add(typeof(ScrollBar), scrollBarStyle);

        var launchHost = new StackPanel();
        launchHost.Children.Add(launchGrid);

        launchListBox.Background = Brushes.Transparent;
        launchListBox.BorderThickness = new(0);
        launchListBox.HorizontalContentAlignment = HorizontalAlignment.Stretch;
        launchListBox.Template = BorderlessListBoxTemplate();
        launchListBox.ItemContainerStyle = BuildAppListItemStyle();
        launchListBox.MouseDoubleClick += (_, _) => ActivateSelected(runAsAdmin: false);
        launchListBox.PreviewKeyDown += OnListKeyDown;
        launchHost.Children.Add(launchListBox);
        launchScroll.Content = launchHost;
        launchView.Children.Add(launchScroll);
        shell.Children.Add(launchView);

        // 3. Clipboard view (Figure 3: underline icon tabs with shared sliding indicator + right rail)
        tabRow.Orientation = Orientation.Horizontal;
        tabRow.Height = 38;
        foreach (var (id, icon, label) in new[]
        {
            ("all", "clipboard-list", "全部"),
            ("text", "file", "文本"),
            ("image", "image", "图像"),
            ("files", "folder", "文件"),
            ("pinned", "pin", "收藏")
        })
        {
            var tab = BuildUnderlineTab(id, icon, label);
            tabRow.Children.Add(tab);
        }
        tabHost.Margin = new(14, 0, 14, 0);
        tabHost.Height = 38;
        tabHost.Children.Add(tabRow);
        tabIndicator.Height = 2;
        tabIndicator.CornerRadius = new(1);
        tabIndicator.HorizontalAlignment = HorizontalAlignment.Left;
        tabIndicator.VerticalAlignment = VerticalAlignment.Bottom;
        tabIndicator.IsHitTestVisible = false;
        tabIndicator.Background = accent;
        tabHost.Children.Add(tabIndicator);
        tabHost.SizeChanged += (_, _) => PositionTabIndicator(false);
        tabHost.Loaded += (_, _) => PositionTabIndicator(false);
        clipboardView.Children.Add(tabHost);
        clipboardView.Children.Add(new Border { Height = 1, Background = divider });

        var clipBody = new Grid { Height = 446 };
        clipBody.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        clipBody.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(46) });

        clipListBox.Background = Brushes.Transparent;
        clipListBox.BorderThickness = new(0);
        clipListBox.Padding = new(8, 6, 8, 8);
        clipListBox.HorizontalContentAlignment = HorizontalAlignment.Stretch;
        clipListBox.Template = BorderlessListBoxTemplate();
        clipListBox.ItemContainerStyle = BuildClipItemStyle();
        clipListBox.SelectionChanged += (_, _) => UpdateRailState();
        clipListBox.MouseDoubleClick += (_, _) => ActivateSelected(false);
        clipListBox.PreviewKeyDown += OnListKeyDown;
        clipListBox.Resources.Add(typeof(ScrollBar), scrollBarStyle);
        Grid.SetColumn(clipListBox, 0);
        clipBody.Children.Add(clipListBox);

        // Narrow right vertical action rail (46 DIP)
        clipRail.BorderBrush = divider;
        clipRail.BorderThickness = new(1, 0, 0, 0);
        clipRail.Padding = new(0, 12, 0, 12);
        var railDock = new DockPanel();

        StyleRailButton(railDeleteBtn, "trash-2", "删除 (Del)", danger);
        railDeleteBtn.Click += (_, _) => DeleteSelectedClip();
        DockPanel.SetDock(railDeleteBtn, Dock.Bottom);
        railDock.Children.Add(railDeleteBtn);

        var railTop = new StackPanel { Orientation = Orientation.Vertical, HorizontalAlignment = HorizontalAlignment.Center };
        StyleRailButton(railPasteBtn, "clipboard-paste", "粘贴 (Enter)", null);
        railPasteBtn.Margin = new(0, 0, 0, 8);
        railPasteBtn.Click += (_, _) => ActivateSelected(false);
        StyleRailButton(railCopyBtn, "copy", "仅复制", null);
        railCopyBtn.Margin = new(0, 0, 0, 8);
        railCopyBtn.Click += (_, _) => CopySelectedOnly();
        StyleRailButton(railOcrBtn, "scan-line", "识别图片文字 (OCR)", null);
        railOcrBtn.Margin = new(0, 0, 0, 8);
        railOcrBtn.Visibility = Visibility.Collapsed;
        railOcrBtn.Click += (_, _) => _ = OcrSelectedImageAsync();
        StyleRailButton(railPinBtn, "pin", "收藏 (Ctrl+P)", null);
        railPinBtn.Click += (_, _) => TogglePinSelected();
        railTop.Children.Add(railPasteBtn);
        railTop.Children.Add(railCopyBtn);
        railTop.Children.Add(railOcrBtn);
        railTop.Children.Add(railPinBtn);
        railDock.Children.Add(railTop);
        clipRail.Child = railDock;

        Grid.SetColumn(clipRail, 1);
        clipBody.Children.Add(clipRail);
        clipboardView.Children.Add(clipBody);
        shell.Children.Add(clipboardView);

        SourceInitialized += (_, _) =>
        {
            ApplyMaterial();
            NativeWindowMaterial.WatchPreference(this, controller.Root, ApplyMaterial);
        };
        Deactivated += (_, _) =>
        {
            if (Environment.TickCount64 - openedAtTicks < DeactivateGraceMs) return;
            Dismiss();
        };
        PreviewKeyDown += (_, e) =>
        {
            if (e.Key == Key.Escape) { e.Handled = true; Dismiss(); }
        };
        clipboard.Changed += () =>
        {
            if (IsVisible && mode == CommandPaletteMode.Clipboard)
                Dispatcher.BeginInvoke(RefreshResults);
        };
        launcher.AppsUpdated += () =>
        {
            if (IsOpen && mode == CommandPaletteMode.Launch)
                Dispatcher.BeginInvoke(RefreshResults);
        };
    }

    private void ApplyMaterial()
    {
        var palette = new NativeWpfTheme();
        bool themeChanged = palette.Dark != dark;
        ApplyThemeBrushes(palette);
        if (themeChanged)
        {
            palette.Apply(this);
            Foreground = ink;
            searchBox.Foreground = ink;
            searchBox.CaretBrush = ink;
            placeholder.Foreground = muted;
            launchSectionTitle.Foreground = ink;
            expandToggleText.Foreground = muted;
            rootBorder.BorderBrush = cardEdge;
            clipRail.BorderBrush = divider;
            modeBadge.Background = clipChipBg;
        }
        var prefs = CommunityPreferences.Load(controller.Root);
        var bg = NativeWindowMaterial.Background(this, palette, prefs.Translucency);
        rootBorder.Background = SystemParameters.HighContrast ? SystemColors.WindowBrush : bg;
        materialApplied = true;
        UpdateModeVisuals();
        UpdateTabVisuals();
        UpdateRightHeaderBadge();
    }

    [System.Diagnostics.CodeAnalysis.MemberNotNull(nameof(ink), nameof(muted), nameof(accent), nameof(accentSoft), nameof(itemHover), nameof(divider), nameof(popupSurface), nameof(danger), nameof(cardEdge), nameof(clipChipBg))]
    private void ApplyThemeBrushes(NativeWpfTheme palette)
    {
        dark = palette.Dark;
        if (SystemParameters.HighContrast)
        {
            ink = muted = divider = cardEdge = SystemColors.WindowTextBrush;
            accent = SystemColors.HighlightBrush;
            accentSoft = itemHover = clipChipBg = SystemColors.HighlightBrush;
            popupSurface = SystemColors.WindowBrush;
            danger = SystemColors.HighlightBrush;
            return;
        }
        ink = palette.Ink;
        muted = dark ? Tint(176, 232, 236, 244) : Tint(160, 28, 34, 46);
        accent = dark ? Tint(255, 56, 189, 136) : Tint(255, 16, 148, 96);
        accentSoft = dark ? Tint(40, 56, 189, 136) : Tint(26, 16, 148, 96);
        itemHover = dark ? Tint(34, 255, 255, 255) : Tint(20, 16, 24, 42);
        divider = dark ? Tint(24, 255, 255, 255) : Tint(22, 20, 24, 34);
        clipChipBg = dark ? Tint(36, 255, 255, 255) : Tint(24, 20, 24, 34);
        popupSurface = dark ? Tint(244, 36, 38, 44) : Tint(248, 252, 253, 255);
        danger = dark ? Tint(235, 248, 113, 113) : Tint(255, 220, 38, 38);
        var edge = new LinearGradientBrush(new GradientStopCollection
        {
            new(dark ? Color.FromArgb(46, 255, 255, 255) : Color.FromArgb(228, 255, 255, 255), 0),
            new(dark ? Color.FromArgb(16, 255, 255, 255) : Color.FromArgb(28, 20, 23, 28), 1)
        }, new Point(0, 0), new Point(0, 1));
        edge.Freeze();
        cardEdge = edge;
    }

    private void UpdateRightHeaderBadge()
    {
        if (mode == CommandPaletteMode.Clipboard)
        {
            rightHeaderBadge.Background = accent;
            rightHeaderBadge.ToolTip = "返回启动";
            rightHeaderBadge.Child = CenterIcon("clipboard-list", 17, Brushes.White);
            return;
        }
        rightHeaderBadge.ToolTip = "打开设置";
        if (controller.AccountAvatar is { } avatar)
        {
            rightHeaderBadge.Background = new ImageBrush(avatar) { Stretch = Stretch.UniformToFill };
            rightHeaderBadge.Child = null;
        }
        else
        {
            rightHeaderBadge.Background = dark ? Tint(44, 255, 255, 255) : Tint(30, 16, 24, 42);
            rightHeaderBadge.Child = CenterIcon("settings", 17, ink);
        }
    }

    private Border BuildUnderlineTab(string id, string iconName, string label)
    {
        var host = new Grid { Margin = new(4, 0, 16, 0), Background = Brushes.Transparent, Cursor = Cursors.Hand, Tag = (id, iconName, label) };
        var row = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        var icon = CommunityLucideIcon.Create(iconName, muted);
        icon.Width = 14;
        icon.Height = 14;
        icon.Margin = new(0, 0, 6, 0);
        row.Children.Add(icon);
        row.Children.Add(new TextBlock { Text = label, FontSize = 13, Foreground = muted, VerticalAlignment = VerticalAlignment.Center });
        host.Children.Add(row);

        var underline = new Border
        {
            Height = 2,
            CornerRadius = new(1),
            VerticalAlignment = VerticalAlignment.Bottom,
            Background = accent,
            Visibility = Visibility.Collapsed
        };
        host.Children.Add(underline);

        var border = new Border { Background = Brushes.Transparent, Child = host, Tag = (id, icon, (TextBlock)row.Children[1], underline, label) };
        border.MouseLeftButtonUp += (_, _) => { clipCategory = id; UpdateTabVisuals(true); RefreshResults(); searchBox.Focus(); };
        return border;
    }

    private void UpdateTabVisuals(bool animateIndicator = false)
    {
        int pinnedCount = clipboard.CountPinned();
        foreach (var tab in tabRow.Children.OfType<Border>())
        {
            if (tab.Tag is not ValueTuple<string, Viewbox, TextBlock, Border, string> info) continue;
            var (id, iconWrap, label, underline, baseLabel) = info;
            bool active = id == clipCategory;
            label.Text = id == "pinned" && pinnedCount > 0 ? $"{baseLabel} ({pinnedCount})" : baseLabel;
            label.Foreground = active ? accent : muted;
            label.FontWeight = active ? FontWeights.SemiBold : FontWeights.Normal;
            if (iconWrap.Child is Canvas c && c.Children.Count > 0 && c.Children[0] is System.Windows.Shapes.Path p)
                p.Stroke = active ? accent : muted;
            underline.Visibility = Visibility.Collapsed;
        }
        tabIndicator.Background = accent;
        if (mode == CommandPaletteMode.Clipboard && IsVisible)
            PositionTabIndicator(animateIndicator);
    }

    private void PositionTabIndicator(bool animate)
    {
        if (!IsVisible || mode != CommandPaletteMode.Clipboard || !tabHost.IsLoaded || tabRow.ActualWidth <= 0)
            return;
        Border? activeTab = null;
        foreach (var tab in tabRow.Children.OfType<Border>())
        {
            if (tab.Tag is ValueTuple<string, Viewbox, TextBlock, Border, string> info && info.Item1 == clipCategory)
            {
                activeTab = tab;
                break;
            }
        }
        if (activeTab is null || activeTab.ActualWidth <= 0) return;
        double x = activeTab.TranslatePoint(new Point(4, 0), tabHost).X;
        double w = Math.Max(16, activeTab.ActualWidth - 20);
        MagicMotion.SlideIndicator(tabIndicator, x, w, animate && MotionAllowed(), MagicMotion.MicroMs);
    }

    private void StyleRailButton(Button btn, string iconName, string tooltip, Brush? customInk)
    {
        btn.Width = 34;
        btn.Height = 34;
        btn.Background = dark ? Tint(22, 255, 255, 255) : Tint(18, 16, 24, 42);
        btn.BorderBrush = divider;
        btn.BorderThickness = new(1);
        btn.ToolTip = tooltip;
        btn.Cursor = Cursors.Hand;
        btn.Content = CenterIcon(iconName, 16, customInk ?? ink);
        btn.Template = CircleButtonTemplate();
        MagicMotion.AttachPressScale(btn, () => MotionAllowed(), 0.91);
    }

    internal void Dismiss(bool immediate = false)
    {
        ocrCancellation?.Cancel();
        if (!IsVisible || isDismissing)
        {
            if (!IsVisible)
            {
                clipListBox.Items.Clear();
                launchListBox.Items.Clear();
                launchGrid.Children.Clear();
                currentGridTiles.Clear();
            }
            return;
        }
        isDismissing = true;
        int gen = ++visibilityGeneration;
        void Finish()
        {
            if (gen != visibilityGeneration) return;
            isDismissing = false;
            if (IsVisible) Hide();
            shell.Opacity = 1;
            clipListBox.Items.Clear();
            launchListBox.Items.Clear();
            launchGrid.Children.Clear();
            currentGridTiles.Clear();
            controller.NotifyPaletteClosed?.Invoke();
        }
        if (immediate || !MotionAllowed())
        {
            Finish();
            return;
        }
        MagicMotion.ExitPanel(shell, true, Finish, offsetY: -3, endScale: 1.0, ms: 75);
    }

    internal void Open(CommandPaletteMode targetMode, IntPtr foregroundWindow, long triggeredAt = 0, double ctorMs = 0)
    {
        var totalSw = Stopwatch.StartNew();
        double dispatchDelayMs = triggeredAt > 0
            ? Math.Round(Stopwatch.GetElapsedTime(triggeredAt).TotalMilliseconds, 1)
            : 0;
        isDismissing = false;
        ++visibilityGeneration;
        launcher.EnsureLoaded();
        previousForeground = foregroundWindow;
        openedAtTicks = Environment.TickCount64;
        gridExpanded = false;

        double materialMs = 0;
        var hwndPre = new WindowInteropHelper(this).Handle;
        if (hwndPre != IntPtr.Zero && (!materialApplied || (NativeWpfTheme.Personalization("AppsUseLightTheme", 1) == 0) != dark))
        {
            var matSw = Stopwatch.StartNew();
            ApplyMaterial();
            matSw.Stop();
            materialMs = Math.Round(matSw.Elapsed.TotalMilliseconds, 1);
        }

        PositionOnCursorMonitor();
        mode = targetMode;
        onModeChanged?.Invoke(mode);
        refreshing = true;
        searchBox.Clear();
        refreshing = false;
        UpdateModeVisuals();
        UpdateTabVisuals(false);
        UpdateRightHeaderBadge();

        var refreshSw = Stopwatch.StartNew();
        RefreshResults();
        refreshSw.Stop();

        int cachedIcons = 0;
        if (mode == CommandPaletteMode.Launch)
        {
            foreach (var app in currentApps)
            {
                if (app.Kind == "app" && launcher.TryGetCachedIcon(app.Target) is not null)
                    cachedIcons++;
            }
        }

        bool animate = MotionAllowed();
        shell.Opacity = animate ? 0 : 1;
        var showSw = Stopwatch.StartNew();
        Show();
        var hwnd = new WindowInteropHelper(this).Handle;
        ForceForeground(hwnd);
        Activate();
        MagicMotion.EnterPanel(shell, animate, offsetY: -6, startScale: 1.0, ms: MagicMotion.EnterMs);
        showSw.Stop();
        totalSw.Stop();

        controller.Log("command_palette_open_perf", new
        {
            mode = mode.ToString(),
            dispatchDelayMs,
            ctorMs,
            materialMs,
            refreshMs = Math.Round(refreshSw.Elapsed.TotalMilliseconds, 1),
            showMs = Math.Round(showSw.Elapsed.TotalMilliseconds, 1),
            totalMs = Math.Round(totalSw.Elapsed.TotalMilliseconds, 1),
            tiles = currentApps.Count,
            cachedIcons
        });

        Dispatcher.BeginInvoke(() =>
        {
            searchBox.Focus();
            Keyboard.Focus(searchBox);
        });
    }

    internal void SwitchMode(CommandPaletteMode next)
    {
        if (mode == next) return;
        mode = next;
        onModeChanged?.Invoke(mode);
        refreshing = true;
        searchBox.Clear();
        refreshing = false;
        UpdateModeVisuals();
        UpdateTabVisuals(false);
        UpdateRightHeaderBadge();
        RefreshResults();
        bool animate = MotionAllowed();
        if (mode == CommandPaletteMode.Clipboard)
        {
            MagicMotion.PopConfirm(modeBadge, animate, 0.88);
            MagicMotion.SwitchContent(clipboardView, animate, 6, MagicMotion.MicroMs);
        }
        else
        {
            MagicMotion.SwitchContent(launchView, animate, -6, MagicMotion.MicroMs);
        }
        searchBox.Focus();
    }

    private void UpdateModeVisuals()
    {
        bool isLaunch = mode == CommandPaletteMode.Launch;
        modeBadge.Visibility = isLaunch ? Visibility.Collapsed : Visibility.Visible;
        launchView.Visibility = isLaunch ? Visibility.Visible : Visibility.Collapsed;
        clipboardView.Visibility = !isLaunch ? Visibility.Visible : Visibility.Collapsed;
        placeholder.Text = isLaunch ? "搜索应用和指令 / 剪贴板" : "搜索剪贴板内容…";
        placeholder.FontSize = isLaunch ? 20 : 19;
        searchBox.FontSize = isLaunch ? 20 : 19;
        placeholder.Visibility = string.IsNullOrEmpty(searchBox.Text) ? Visibility.Visible : Visibility.Collapsed;
    }

    private void PositionOnCursorMonitor()
    {
        var work = SystemParameters.WorkArea;
        if (GetCursorPos(out var pt))
        {
            var monitor = MonitorFromPoint(pt, 2);
            var info = new MonitorInfo { Size = Marshal.SizeOf<MonitorInfo>() };
            if (monitor != IntPtr.Zero && GetMonitorInfo(monitor, ref info))
            {
                var dpi = VisualTreeHelper.GetDpi(this);
                double sx = dpi.DpiScaleX > 0 ? dpi.DpiScaleX : 1;
                double sy = dpi.DpiScaleY > 0 ? dpi.DpiScaleY : 1;
                work = new Rect(
                    info.Work.Left / sx,
                    info.Work.Top / sy,
                    (info.Work.Right - info.Work.Left) / sx,
                    (info.Work.Bottom - info.Work.Top) / sy);
            }
        }
        Left = work.Left + (work.Width - Width) / 2;
        Top = work.Top + Math.Max(68, work.Height * 0.16);
    }

    private void OnQueryChanged()
    {
        if (refreshing) return;
        string text = searchBox.Text;
        placeholder.Visibility = string.IsNullOrEmpty(text) ? Visibility.Visible : Visibility.Collapsed;
        if (mode == CommandPaletteMode.Launch && text.StartsWith("cb ", StringComparison.OrdinalIgnoreCase))
        {
            refreshing = true;
            searchBox.Text = text[3..];
            searchBox.CaretIndex = searchBox.Text.Length;
            refreshing = false;
            mode = CommandPaletteMode.Clipboard;
            onModeChanged?.Invoke(mode);
            UpdateModeVisuals();
            UpdateTabVisuals();
            UpdateRightHeaderBadge();
            RefreshResults();
            return;
        }
        RefreshResults();
    }

    private void OnSearchKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Tab)
        {
            e.Handled = true;
            SwitchMode(mode == CommandPaletteMode.Launch ? CommandPaletteMode.Clipboard : CommandPaletteMode.Launch);
            return;
        }
        if (e.Key == Key.Back && mode == CommandPaletteMode.Clipboard && string.IsNullOrEmpty(searchBox.Text))
        {
            e.Handled = true;
            SwitchMode(CommandPaletteMode.Launch);
            return;
        }
        if (e.Key == Key.P && (Keyboard.Modifiers & ModifierKeys.Control) != 0)
        {
            e.Handled = true;
            TogglePinSelected();
            return;
        }
        if (e.Key == Key.Enter)
        {
            e.Handled = true;
            bool admin = (Keyboard.Modifiers & (ModifierKeys.Control | ModifierKeys.Shift)) == (ModifierKeys.Control | ModifierKeys.Shift);
            ActivateSelected(admin);
            return;
        }
        if (e.Key == Key.Delete && mode == CommandPaletteMode.Clipboard && string.IsNullOrEmpty(searchBox.Text))
        {
            e.Handled = true;
            DeleteSelectedClip();
            return;
        }

        if (mode == CommandPaletteMode.Launch && gridModeActive && currentGridTiles.Count > 0)
        {
            int next = gridSelectedIndex;
            if (e.Key == Key.Right) next = Math.Min(currentGridTiles.Count - 1, gridSelectedIndex + 1);
            else if (e.Key == Key.Left) next = Math.Max(0, gridSelectedIndex - 1);
            else if (e.Key == Key.Down) next = Math.Min(currentGridTiles.Count - 1, gridSelectedIndex + GridColumns);
            else if (e.Key == Key.Up) next = Math.Max(0, gridSelectedIndex - GridColumns);
            if (next != gridSelectedIndex)
            {
                e.Handled = true;
                SelectGridTile(next);
            }
            return;
        }

        var activeList = mode == CommandPaletteMode.Launch ? launchListBox : clipListBox;
        if (e.Key == Key.Down && activeList.Items.Count > 0)
        {
            e.Handled = true;
            activeList.SelectedIndex = Math.Min(activeList.Items.Count - 1, activeList.SelectedIndex + 1);
            activeList.ScrollIntoView(activeList.SelectedItem);
        }
        else if (e.Key == Key.Up && activeList.Items.Count > 0)
        {
            e.Handled = true;
            activeList.SelectedIndex = Math.Max(0, activeList.SelectedIndex - 1);
            activeList.ScrollIntoView(activeList.SelectedItem);
        }
    }

    private void OnListKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Enter) { e.Handled = true; ActivateSelected(false); }
        else if (e.Key == Key.Delete && mode == CommandPaletteMode.Clipboard) { e.Handled = true; DeleteSelectedClip(); }
    }

    private void RefreshResults()
    {
        if (mode == CommandPaletteMode.Launch)
        {
            string q = searchBox.Text.Trim();
            gridModeActive = string.IsNullOrEmpty(q);
            if (gridModeActive)
            {
                int limit = gridExpanded ? ExpandedGridLimit : CollapsedGridLimit;
                currentApps = launcher.Search("", limit);
                launchSectionBar.Visibility = Visibility.Visible;
                int total = launcher.TotalAppCount;
                expandToggleText.Text = gridExpanded ? "收起" : $"展开 ({total})";
                expandToggleText.Visibility = total > CollapsedGridLimit ? Visibility.Visible : Visibility.Collapsed;
                launchGrid.Visibility = Visibility.Visible;
                launchListBox.Visibility = Visibility.Collapsed;
                BuildLaunchGrid();
            }
            else
            {
                currentApps = launcher.Search(q, 24);
                launchSectionBar.Visibility = Visibility.Collapsed;
                launchGrid.Visibility = Visibility.Collapsed;
                launchListBox.Visibility = Visibility.Visible;
                launchListBox.Items.Clear();
                foreach (var app in currentApps) launchListBox.Items.Add(BuildAppListRow(app));
                if (launchListBox.Items.Count > 0) launchListBox.SelectedIndex = 0;
            }
        }
        else
        {
            clipRefreshGeneration++;
            currentClips = clipboard.Query(searchBox.Text, clipCategory, 100);
            clipListBox.Items.Clear();
            foreach (var entry in currentClips) clipListBox.Items.Add(BuildClipRow(entry));
            if (clipListBox.Items.Count > 0) clipListBox.SelectedIndex = 0;
            UpdateTabVisuals();
            UpdateRailState();
        }
    }

    private void BuildLaunchGrid()
    {
        launchGrid.Children.Clear();
        currentGridTiles.Clear();
        for (int i = 0; i < currentApps.Count; i++)
        {
            var tile = BuildAppTile(currentApps[i], i);
            launchGrid.Children.Add(tile);
            currentGridTiles.Add(tile);
        }
        SelectGridTile(0);
    }

    private Border BuildAppTile(QuickLaunchEntry entry, int index)
    {
        var tile = new NativeSmoothBorder
        {
            Width = 80,
            Height = 86,
            Margin = new(1, 2, 1, 2),
            CornerRadius = new(10),
            Background = Brushes.Transparent,
            Cursor = Cursors.Hand
        };

        var root = new Grid();
        var stack = new StackPanel
        {
            HorizontalAlignment = HorizontalAlignment.Center,
            VerticalAlignment = VerticalAlignment.Top,
            Margin = new(0, 10, 0, 0)
        };

        var iconHost = BuildAppIcon(entry, 38);
        iconHost.HorizontalAlignment = HorizontalAlignment.Center;
        stack.Children.Add(iconHost);

        stack.Children.Add(new TextBlock
        {
            Text = entry.Name,
            Foreground = ink,
            FontSize = 11.5,
            Margin = new(3, 7, 3, 0),
            MaxWidth = 72,
            MaxHeight = 32,
            TextWrapping = TextWrapping.Wrap,
            TextTrimming = TextTrimming.CharacterEllipsis,
            TextAlignment = TextAlignment.Center,
            LineHeight = 15,
            LineStackingStrategy = LineStackingStrategy.BlockLineHeight
        });
        root.Children.Add(stack);

        if (entry.Pinned)
        {
            root.Children.Add(new Border
            {
                Width = 6,
                Height = 6,
                CornerRadius = new(3),
                Background = accent,
                HorizontalAlignment = HorizontalAlignment.Right,
                VerticalAlignment = VerticalAlignment.Top,
                Margin = new(0, 7, 7, 0)
            });
        }

        tile.Child = root;
        MagicMotion.AttachPressScale(tile, () => MotionAllowed(), 0.945);
        tile.MouseEnter += (_, _) => SelectGridTile(index);
        tile.MouseLeftButtonUp += (_, _) => { SelectGridTile(index); ActivateSelected(false); };
        if (entry.Kind == "app")
            tile.PreviewMouseRightButtonDown += (_, _) => { if (tile.ContextMenu is null) tile.ContextMenu = BuildAppContextMenu(entry); };
        return tile;
    }

    private FrameworkElement BuildAppIcon(QuickLaunchEntry entry, double size)
    {
        if (entry.Kind == "builtin")
        {
            var (iconName, bg) = entry.Target switch
            {
                "clipboard" => ("clipboard-list", Tint(255, 66, 114, 245)),
                "clean-memory" => ("gauge", Tint(255, 22, 163, 116)),
                "toggle-theme" => ("sun", Tint(255, 217, 119, 6)),
                "appearance" => ("palette", Tint(255, 124, 58, 237)),
                "power" => ("battery-charging", Tint(255, 14, 165, 233)),
                "focus-timer" => ("clock", Tint(255, 249, 115, 22)),
                _ => ("settings", Tint(255, 34, 37, 44))
            };
            return new Border
            {
                Width = size,
                Height = size,
                CornerRadius = new(size * 0.5),
                Background = bg,
                Child = CenterIcon(iconName, size * 0.52, Brushes.White)
            };
        }
        if (entry.Kind == "app")
        {
            var cached = launcher.TryGetCachedIcon(entry.Target);
            if (cached is not null)
            {
                return new Image
                {
                    Source = cached,
                    Width = size,
                    Height = size,
                    Stretch = Stretch.Uniform
                };
            }

            var host = new Grid { Width = size, Height = size };
            var fallback = new Border
            {
                Width = size,
                Height = size,
                CornerRadius = new(size * 0.26),
                Background = accentSoft,
                Child = new TextBlock
                {
                    Text = entry.Name.Length > 0 ? entry.Name[..1] : "◆",
                    Foreground = accent,
                    FontSize = size * 0.45,
                    FontWeight = FontWeights.SemiBold,
                    HorizontalAlignment = HorizontalAlignment.Center,
                    VerticalAlignment = VerticalAlignment.Center
                }
            };
            var asyncImg = new Image
            {
                Width = size,
                Height = size,
                Stretch = Stretch.Uniform,
                Visibility = Visibility.Collapsed
            };
            host.Children.Add(fallback);
            host.Children.Add(asyncImg);
            launcher.RequestIcon(entry.Target, icon =>
            {
                if (icon is null) return;
                Dispatcher.BeginInvoke(() =>
                {
                    if (!IsOpen || !asyncImg.IsLoaded) return;
                    asyncImg.Source = icon;
                    asyncImg.Visibility = Visibility.Visible;
                    fallback.Visibility = Visibility.Collapsed;
                });
            });
            return host;
        }
        if (entry.Kind is "web" or "everything" or "file")
        {
            var (iconName, bg) = entry.Kind switch
            {
                "web" => ("search", Tint(255, 37, 99, 235)),
                "everything" => ("search", Tint(255, 14, 116, 144)),
                _ => (Directory.Exists(entry.Target) ? "folder" : "file", Tint(255, 71, 85, 105))
            };
            return new Border
            {
                Width = size,
                Height = size,
                CornerRadius = new(size * 0.28),
                Background = bg,
                Child = CenterIcon(iconName, size * 0.52, Brushes.White)
            };
        }
        return new Border
        {
            Width = size,
            Height = size,
            CornerRadius = new(size * 0.26),
            Background = accentSoft,
            Child = new TextBlock
            {
                Text = entry.Kind == "calc" ? "=" : entry.Kind == "url" ? "↗" : (entry.Name.Length > 0 ? entry.Name[..1] : "◆"),
                Foreground = accent,
                FontSize = size * 0.45,
                FontWeight = FontWeights.SemiBold,
                HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center
            }
        };
    }

    private void SelectGridTile(int index)
    {
        if (currentGridTiles.Count == 0) return;
        gridSelectedIndex = Math.Clamp(index, 0, currentGridTiles.Count - 1);
        for (int i = 0; i < currentGridTiles.Count; i++)
            currentGridTiles[i].Background = i == gridSelectedIndex ? itemHover : Brushes.Transparent;
        currentGridTiles[gridSelectedIndex].BringIntoView();
    }

    private FrameworkElement BuildAppListRow(QuickLaunchEntry entry)
    {
        var grid = new Grid { Height = 44, Background = Brushes.Transparent };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(38) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

        var icon = BuildAppIcon(entry, 28);
        icon.HorizontalAlignment = HorizontalAlignment.Center;
        icon.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(icon, 0);
        grid.Children.Add(icon);

        var text = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new(6, 0, 10, 0) };
        text.Children.Add(new TextBlock { Text = entry.Name, Foreground = ink, FontSize = 14, FontWeight = FontWeights.Medium, TextTrimming = TextTrimming.CharacterEllipsis });
        text.Children.Add(new TextBlock { Text = entry.Subtitle, Foreground = muted, FontSize = 11.5, TextTrimming = TextTrimming.CharacterEllipsis });
        Grid.SetColumn(text, 1);
        grid.Children.Add(text);

        string badgeText = entry.Pinned ? "已固定"
            : entry.Kind == "calc" ? "Enter 复制"
            : entry.Kind == "builtin" ? "内置"
            : entry.Kind == "web" ? "网页搜索"
            : entry.Kind == "everything" ? "Everything"
            : entry.Kind == "file" ? "本地文件"
            : "";
        if (!string.IsNullOrEmpty(badgeText))
        {
            var pill = new Border
            {
                CornerRadius = new(5),
                Background = accentSoft,
                Padding = new(7, 2, 7, 2),
                VerticalAlignment = VerticalAlignment.Center,
                Child = new TextBlock { Text = badgeText, Foreground = accent, FontSize = 11 }
            };
            Grid.SetColumn(pill, 2);
            grid.Children.Add(pill);
        }

        if (entry.Kind == "app")
            grid.PreviewMouseRightButtonDown += (_, _) => { if (grid.ContextMenu is null) grid.ContextMenu = BuildAppContextMenu(entry); };
        return grid;
    }

    private ContextMenu? BuildAppContextMenu(QuickLaunchEntry entry)
    {
        if (entry.Kind != "app") return null;
        var menu = new ContextMenu { Background = popupSurface, Foreground = ink };
        var run = new MenuItem { Header = "打开", Background = popupSurface, Foreground = ink };
        run.Click += (_, _) => { Dismiss(); launcher.Launch(entry, false); };
        var admin = new MenuItem { Header = "以管理员身份运行", Background = popupSurface, Foreground = ink };
        admin.Click += (_, _) => { Dismiss(); launcher.Launch(entry, true); };
        var pinItem = new MenuItem { Header = entry.Pinned ? "取消固定" : "固定到顶部", Background = popupSurface, Foreground = ink };
        pinItem.Click += (_, _) => { launcher.TogglePin(entry.Id); RefreshResults(); };
        var loc = new MenuItem { Header = "打开所在位置", Background = popupSurface, Foreground = ink };
        loc.Click += (_, _) => { Dismiss(); try { Process.Start(new ProcessStartInfo("explorer.exe", "/select,\"" + entry.Target + "\"") { UseShellExecute = true })?.Dispose(); } catch { } };
        menu.Items.Add(run);
        menu.Items.Add(admin);
        menu.Items.Add(pinItem);
        menu.Items.Add(loc);
        return menu;
    }

    private FrameworkElement BuildClipRow(ClipboardEntry entry)
    {
        var grid = new Grid { Background = Brushes.Transparent, MinHeight = 56 };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(30) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });

        // Compact pin/check indicator on left (matches Figure 3)
        var checkBox = new Border
        {
            Width = 15,
            Height = 15,
            CornerRadius = new(3),
            VerticalAlignment = VerticalAlignment.Center,
            HorizontalAlignment = HorizontalAlignment.Left,
            Margin = new(2, 0, 0, 0),
            Background = entry.Pinned ? accent : Brushes.Transparent,
            BorderBrush = entry.Pinned ? accent : (dark ? Tint(120, 255, 255, 255) : Tint(90, 20, 24, 34)),
            BorderThickness = new(1.2),
            Cursor = Cursors.Hand,
            ToolTip = entry.Pinned ? "取消收藏" : "收藏"
        };
        if (entry.Pinned) checkBox.Child = CenterIcon("check", 11, Brushes.White);
        if (entry.Pinned && string.Equals(lastPinnedClipId, entry.Id, StringComparison.Ordinal))
        {
            lastPinnedClipId = null;
            MagicMotion.PopConfirm(checkBox, MotionAllowed(), 0.52);
        }
        checkBox.MouseLeftButtonUp += (_, e) =>
        {
            e.Handled = true;
            if (!entry.Pinned) lastPinnedClipId = entry.Id;
            clipboard.TogglePin(entry.Id);
        };
        Grid.SetColumn(checkBox, 0);
        grid.Children.Add(checkBox);

        var body = new StackPanel();
        if (entry.Kind == "image" && File.Exists(entry.ImagePath))
        {
            string imgPath = entry.ImagePath;
            int gen = clipRefreshGeneration;
            var img = new Image
            {
                MaxHeight = 160,
                Stretch = Stretch.Uniform,
                HorizontalAlignment = HorizontalAlignment.Center
            };
            var frame = new Border
            {
                CornerRadius = new(6),
                Background = dark ? Tint(18, 255, 255, 255) : Tint(12, 16, 24, 42),
                ClipToBounds = true,
                Margin = new(0, 2, 0, 8),
                HorizontalAlignment = HorizontalAlignment.Center,
                Child = img
            };
            if (clipThumbCache.TryGetValue(imgPath, out var cached))
            {
                if (cached is not null)
                {
                    img.Source = cached;
                    body.Children.Add(frame);
                }
            }
            else
            {
                frame.MinWidth = 160;
                frame.MinHeight = 88;
                body.Children.Add(frame);
                _ = Task.Run(() =>
                {
                    ImageSource? decoded = null;
                    try { decoded = ClipboardHistoryService.LoadImageForDisplay(imgPath, 256); } catch { }
                    Dispatcher.BeginInvoke(() =>
                    {
                        if (clipThumbCache.Count >= MaxClipThumbCache && !clipThumbCache.ContainsKey(imgPath))
                            clipThumbCache.Clear();
                        clipThumbCache[imgPath] = decoded;
                        if (!IsOpen || gen != clipRefreshGeneration || !frame.IsLoaded) return;
                        frame.MinWidth = 0;
                        frame.MinHeight = 0;
                        if (decoded is not null) img.Source = decoded;
                        else frame.Visibility = Visibility.Collapsed;
                    });
                });
            }
        }
        else if (entry.Kind == "files" && entry.Files.Count > 0)
        {
            body.Children.Add(new TextBlock
            {
                Text = entry.Text,
                Foreground = ink,
                FontSize = 13.5,
                FontWeight = FontWeights.Medium,
                TextTrimming = TextTrimming.CharacterEllipsis
            });
            body.Children.Add(new TextBlock
            {
                Text = entry.Files[0],
                Foreground = muted,
                FontSize = 11.5,
                TextTrimming = TextTrimming.CharacterEllipsis,
                Margin = new(0, 2, 0, 0)
            });
        }
        else
        {
            string preview = entry.Text.Replace("\r\n", " ").Replace("\n", " ").Trim();
            body.Children.Add(new TextBlock
            {
                Text = preview,
                Foreground = ink,
                FontSize = 13.5,
                TextWrapping = TextWrapping.Wrap,
                MaxHeight = 42,
                TextTrimming = TextTrimming.CharacterEllipsis
            });
        }

        // Metadata footer: left = relative time, right = source app pill + size/chars
        var meta = new DockPanel { Margin = new(0, 6, 0, 0) };
        var rightMeta = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        if (!string.IsNullOrWhiteSpace(entry.SourceApp))
        {
            rightMeta.Children.Add(new Border
            {
                CornerRadius = new(4),
                Background = accentSoft,
                Padding = new(6, 1.5, 6, 1.5),
                Margin = new(0, 0, 8, 0),
                Child = new TextBlock { Text = entry.SourceApp, Foreground = accent, FontSize = 11 }
            });
        }
        string stat = entry.Kind == "image" && entry.ImageWidth > 0
            ? $"{entry.ImageWidth} * {entry.ImageHeight}"
            : entry.Kind == "files"
                ? $"{entry.Files.Count} 个文件"
                : $"{entry.Text.Length} 字符";
        rightMeta.Children.Add(new TextBlock { Text = stat, Foreground = muted, FontSize = 11.5, VerticalAlignment = VerticalAlignment.Center });
        DockPanel.SetDock(rightMeta, Dock.Right);
        meta.Children.Add(rightMeta);

        meta.Children.Add(new TextBlock
        {
            Text = FormatRelativeTime(entry.CreatedUnix),
            Foreground = muted,
            FontSize = 11.5,
            VerticalAlignment = VerticalAlignment.Center
        });
        body.Children.Add(meta);

        Grid.SetColumn(body, 1);
        grid.Children.Add(body);
        return grid;
    }

    private void UpdateRailState()
    {
        bool has = clipListBox.SelectedIndex >= 0 && clipListBox.SelectedIndex < currentClips.Count;
        railPasteBtn.IsEnabled = has;
        railCopyBtn.IsEnabled = has;
        railPinBtn.IsEnabled = has;
        railDeleteBtn.IsEnabled = has;
        bool isImage = has && currentClips[clipListBox.SelectedIndex] is { Kind: "image" } img && File.Exists(img.ImagePath);
        railOcrBtn.Visibility = isImage ? Visibility.Visible : Visibility.Collapsed;
        railOcrBtn.IsEnabled = isImage && !ocrBusy;
    }

    private async Task OcrSelectedImageAsync()
    {
        if (ocrBusy || mode != CommandPaletteMode.Clipboard) return;
        int idx = clipListBox.SelectedIndex;
        if (idx < 0 || idx >= currentClips.Count) return;
        var entry = currentClips[idx];
        if (entry.Kind != "image" || string.IsNullOrWhiteSpace(entry.ImagePath) || !File.Exists(entry.ImagePath))
            return;

        ocrBusy = true;
        UpdateRailState();
        ocrCancellation?.Cancel();
        ocrCancellation?.Dispose();
        var cts = new CancellationTokenSource();
        ocrCancellation = cts;
        try
        {
            controller.SetStatus("正在识别图片文字…");
            BitmapImage? image = await Task.Run(() =>
            {
                var bmp = new BitmapImage();
                bmp.BeginInit();
                bmp.CacheOption = BitmapCacheOption.OnLoad;
                bmp.UriSource = new Uri(entry.ImagePath, UriKind.Absolute);
                bmp.EndInit();
                bmp.Freeze();
                return bmp;
            }, cts.Token).ConfigureAwait(true);

            var page = await NativeSnipOcr.Recognize(image, cts.Token).ConfigureAwait(true);
            string text = page.Text.Trim();
            if (text.Length == 0)
            {
                controller.SetStatus("未识别到文字内容。");
                return;
            }
            Clipboard.SetText(text);
            controller.SetStatus($"已识别并复制 {text.Length} 字");
        }
        catch (OperationCanceledException) { }
        catch (NativeSnipOcr.Problem problem)
        {
            controller.SetStatus(problem.Message);
        }
        catch (Exception error)
        {
            controller.SetStatus("文字识别失败：" + error.Message);
        }
        finally
        {
            if (ReferenceEquals(ocrCancellation, cts)) ocrCancellation = null;
            cts.Dispose();
            ocrBusy = false;
            UpdateRailState();
        }
    }

    private void ActivateSelected(bool runAsAdmin)
    {
        if (mode == CommandPaletteMode.Launch)
        {
            int idx = gridModeActive ? gridSelectedIndex : launchListBox.SelectedIndex;
            if (idx < 0 || idx >= currentApps.Count) return;
            var entry = currentApps[idx];
            if (entry.Kind == "builtin")
            {
                switch (entry.Target)
                {
                    case "clipboard":
                        SwitchMode(CommandPaletteMode.Clipboard);
                        break;
                    case "appearance":
                        Dismiss();
                        controller.OpenSettingsPage?.Invoke("外观");
                        break;
                    case "power":
                        Dismiss();
                        controller.OpenSettingsPage?.Invoke("省电");
                        break;
                    case "toggle-theme":
                        Dismiss();
                        bool isDarkNow = NativeWpfTheme.Personalization("AppsUseLightTheme", 1) == 0;
                        NativeAppearanceSettings.SetDark(!isDarkNow);
                        break;
                    case "clean-memory":
                        Dismiss();
                        _ = Task.Run(() =>
                        {
                            var outcome = PureNaturalScheduler.CleanNow((n, v) => controller.Log(n, v));
                            controller.SetStatus(outcome?.Summary ?? "内存清理已完成。");
                        });
                        break;
                    case "focus-timer":
                        Dismiss();
                        controller.DynamicPillFocus?.Invoke("toggle", 25);
                        controller.SetStatus("已切换灵动岛 25 分钟番茄专注。");
                        break;
                    default:
                        Dismiss();
                        controller.OpenSettingsPage?.Invoke(null);
                        break;
                }
                return;
            }
            Dismiss();
            _ = Task.Run(() =>
            {
                try { launcher.Launch(entry, runAsAdmin); }
                catch (Exception error) { controller.Log("quick_launch_failed", new { entry.Id, error = error.Message }); }
            });
        }
        else
        {
            int idx = clipListBox.SelectedIndex;
            if (idx < 0 || idx >= currentClips.Count) return;
            var entry = currentClips[idx];
            bool autoPaste = CommunityPreferences.Load(controller.Root).ClipboardAutoPaste;
            Dismiss();
            clipboard.ApplyAndPaste(entry, previousForeground, autoPaste);
        }
    }

    private void CopySelectedOnly()
    {
        int idx = clipListBox.SelectedIndex;
        if (mode != CommandPaletteMode.Clipboard || idx < 0 || idx >= currentClips.Count) return;
        clipboard.CopyOnly(currentClips[idx]);
        Dismiss();
    }

    private void TogglePinSelected()
    {
        if (mode == CommandPaletteMode.Launch)
        {
            int idx = gridModeActive ? gridSelectedIndex : launchListBox.SelectedIndex;
            if (idx < 0 || idx >= currentApps.Count) return;
            launcher.TogglePin(currentApps[idx].Id);
            RefreshResults();
        }
        else
        {
            int idx = clipListBox.SelectedIndex;
            if (idx < 0 || idx >= currentClips.Count) return;
            clipboard.TogglePin(currentClips[idx].Id);
        }
    }

    private void DeleteSelectedClip()
    {
        int idx = clipListBox.SelectedIndex;
        if (mode == CommandPaletteMode.Clipboard && idx >= 0 && idx < currentClips.Count)
            clipboard.Delete(currentClips[idx].Id);
    }

    private Style BuildAppListItemStyle()
    {
        var style = new Style(typeof(ListBoxItem));
        style.Setters.Add(new Setter(PaddingProperty, new Thickness(10, 6, 10, 6)));
        style.Setters.Add(new Setter(MarginProperty, new Thickness(0, 1, 0, 1)));
        style.Setters.Add(new Setter(BackgroundProperty, Brushes.Transparent));
        style.Setters.Add(new Setter(BorderThicknessProperty, new Thickness(0)));
        var tpl = new ControlTemplate(typeof(ListBoxItem));
        var bd = new FrameworkElementFactory(typeof(Border), "Bd");
        bd.SetValue(Border.CornerRadiusProperty, new CornerRadius(8));
        bd.SetValue(Border.BackgroundProperty, new TemplateBindingExtension(BackgroundProperty));
        bd.SetValue(Border.PaddingProperty, new TemplateBindingExtension(PaddingProperty));
        var cp = new FrameworkElementFactory(typeof(ContentPresenter));
        cp.SetValue(HorizontalAlignmentProperty, HorizontalAlignment.Stretch);
        bd.AppendChild(cp);
        tpl.VisualTree = bd;

        var selected = new Trigger { Property = ListBoxItem.IsSelectedProperty, Value = true };
        selected.Setters.Add(new Setter(Border.BackgroundProperty, itemHover, "Bd"));
        tpl.Triggers.Add(selected);
        var hovered = new Trigger { Property = IsMouseOverProperty, Value = true };
        hovered.Setters.Add(new Setter(Border.BackgroundProperty, itemHover, "Bd"));
        tpl.Triggers.Add(hovered);
        style.Setters.Add(new Setter(TemplateProperty, tpl));
        return style;
    }

    private Style BuildClipItemStyle()
    {
        var style = new Style(typeof(ListBoxItem));
        style.Setters.Add(new Setter(PaddingProperty, new Thickness(10, 10, 12, 8)));
        style.Setters.Add(new Setter(MarginProperty, new Thickness(0, 1, 0, 2)));
        style.Setters.Add(new Setter(BackgroundProperty, Brushes.Transparent));
        style.Setters.Add(new Setter(BorderThicknessProperty, new Thickness(1)));
        style.Setters.Add(new Setter(BorderBrushProperty, Brushes.Transparent));
        var tpl = new ControlTemplate(typeof(ListBoxItem));
        var bd = new FrameworkElementFactory(typeof(Border), "Bd");
        bd.SetValue(Border.CornerRadiusProperty, new CornerRadius(8));
        bd.SetValue(Border.BackgroundProperty, new TemplateBindingExtension(BackgroundProperty));
        bd.SetValue(Border.BorderBrushProperty, new TemplateBindingExtension(BorderBrushProperty));
        bd.SetValue(Border.BorderThicknessProperty, new TemplateBindingExtension(BorderThicknessProperty));
        bd.SetValue(Border.PaddingProperty, new TemplateBindingExtension(PaddingProperty));
        var cp = new FrameworkElementFactory(typeof(ContentPresenter));
        cp.SetValue(HorizontalAlignmentProperty, HorizontalAlignment.Stretch);
        bd.AppendChild(cp);
        tpl.VisualTree = bd;

        var hovered = new Trigger { Property = IsMouseOverProperty, Value = true };
        hovered.Setters.Add(new Setter(Border.BackgroundProperty, itemHover, "Bd"));
        tpl.Triggers.Add(hovered);

        var selected = new Trigger { Property = ListBoxItem.IsSelectedProperty, Value = true };
        selected.Setters.Add(new Setter(Border.BackgroundProperty, accentSoft, "Bd"));
        selected.Setters.Add(new Setter(Border.BorderBrushProperty, accent, "Bd"));
        selected.Setters.Add(new Setter(Border.BorderThicknessProperty, new Thickness(1.5), "Bd"));
        tpl.Triggers.Add(selected);

        style.Setters.Add(new Setter(TemplateProperty, tpl));
        return style;
    }

    private static ControlTemplate BorderlessListBoxTemplate()
    {
        var tpl = new ControlTemplate(typeof(ListBox));
        var scroll = new FrameworkElementFactory(typeof(ScrollViewer));
        scroll.SetValue(ScrollViewer.CanContentScrollProperty, false);
        scroll.SetValue(ScrollViewer.HorizontalScrollBarVisibilityProperty, ScrollBarVisibility.Disabled);
        scroll.SetValue(ScrollViewer.VerticalScrollBarVisibilityProperty, ScrollBarVisibility.Auto);
        scroll.SetValue(Control.PaddingProperty, new TemplateBindingExtension(PaddingProperty));
        scroll.AppendChild(new FrameworkElementFactory(typeof(ItemsPresenter)));
        tpl.VisualTree = scroll;
        return tpl;
    }

    private static ControlTemplate TransparentTextBoxTemplate()
    {
        var tpl = new ControlTemplate(typeof(TextBox));
        var scroll = new FrameworkElementFactory(typeof(ScrollViewer), "PART_ContentHost");
        scroll.SetValue(FocusableProperty, false);
        scroll.SetValue(Control.BackgroundProperty, Brushes.Transparent);
        tpl.VisualTree = scroll;
        return tpl;
    }

    private static ControlTemplate CircleButtonTemplate()
    {
        var tpl = new ControlTemplate(typeof(Button));
        var bd = new FrameworkElementFactory(typeof(Border), "Bd");
        bd.SetValue(Border.CornerRadiusProperty, new CornerRadius(17));
        bd.SetValue(Border.BackgroundProperty, new TemplateBindingExtension(BackgroundProperty));
        bd.SetValue(Border.BorderBrushProperty, new TemplateBindingExtension(BorderBrushProperty));
        bd.SetValue(Border.BorderThicknessProperty, new TemplateBindingExtension(BorderThicknessProperty));
        var cp = new FrameworkElementFactory(typeof(ContentPresenter));
        cp.SetValue(HorizontalAlignmentProperty, HorizontalAlignment.Center);
        cp.SetValue(VerticalAlignmentProperty, VerticalAlignment.Center);
        bd.AppendChild(cp);
        tpl.VisualTree = bd;

        var disabled = new Trigger { Property = IsEnabledProperty, Value = false };
        disabled.Setters.Add(new Setter(OpacityProperty, 0.35));
        tpl.Triggers.Add(disabled);
        return tpl;
    }

    private static Viewbox CenterIcon(string name, double size, Brush stroke)
    {
        var icon = CommunityLucideIcon.Create(name, stroke);
        icon.Width = size;
        icon.Height = size;
        icon.HorizontalAlignment = HorizontalAlignment.Center;
        icon.VerticalAlignment = VerticalAlignment.Center;
        return icon;
    }

    private static string FormatRelativeTime(long unixSeconds)
    {
        var time = DateTimeOffset.FromUnixTimeSeconds(unixSeconds).ToLocalTime();
        var diff = DateTimeOffset.Now - time;
        if (diff.TotalSeconds < 60) return "刚刚";
        if (diff.TotalMinutes < 60) return $"{(int)diff.TotalMinutes} 分钟前";
        if (diff.TotalHours < 24 && time.Date == DateTime.Today) return $"{(int)diff.TotalHours} 小时前";
        return time.ToString("MM-dd HH:mm");
    }

    private static Brush Tint(int a, int r, int g, int b)
    {
        var brush = new SolidColorBrush(Color.FromArgb((byte)a, (byte)r, (byte)g, (byte)b));
        brush.Freeze();
        return brush;
    }

    private static void ForceForeground(IntPtr hwnd)
    {
        if (hwnd == IntPtr.Zero) return;
        SetWindowPos(hwnd, new IntPtr(-1), 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0040);
        BringWindowToTop(hwnd);
        SetForegroundWindow(hwnd);
    }

    [StructLayout(LayoutKind.Sequential)] private struct NativePoint { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] private struct NativeRect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] private struct MonitorInfo { public int Size; public NativeRect Monitor, Work; public uint Flags; }

    [DllImport("user32.dll")] private static extern bool GetCursorPos(out NativePoint pt);
    [DllImport("user32.dll")] private static extern IntPtr MonitorFromPoint(NativePoint pt, uint flags);
    [DllImport("user32.dll")] private static extern bool GetMonitorInfo(IntPtr monitor, ref MonitorInfo info);
    [DllImport("user32.dll")] private static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern bool BringWindowToTop(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern bool SetWindowPos(IntPtr hwnd, IntPtr insertAfter, int x, int y, int cx, int cy, uint flags);
}
