using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;

namespace MagicCommunity;

// Compact non-activating top-center pill that briefly previews a newly captured screenshot.
// Click opens the existing Alt+V clipboard history panel without duplicating clipboard storage.
internal sealed class ClipboardCapturePillWindow : CommunityWindow
{
    private const int GwlExStyle = -20;
    private const long WsExToolWindow = 0x00000080L;
    private const long WsExNoActivate = 0x08000000L;

    private readonly string root;
    private readonly Action onOpenClipboard;
    private readonly NativeSmoothBorder card;
    private readonly Border thumbFrame;
    private readonly Image thumb = new();
    private readonly Border kindBadge;
    private readonly TextBlock kindGlyph = new();
    private readonly TextBlock titleText = new();
    private readonly TextBlock detailText = new();
    private readonly Border sourcePill = new();
    private readonly TextBlock sourceText = new();
    internal static event Action<bool>? DynamicPillYieldChanged;
    private readonly DispatcherTimer lingerTimer = new();
    private bool isDismissing;
    private bool yieldActive;
    private string[]? currentDragFiles;
    private string? currentDownloadedFile;
    private Point dragStartPoint;
    private bool pointerDown;
    private bool dragInitiated;

    internal ClipboardCapturePillWindow(string root, Action onOpenClipboard)
    {
        this.root = root;
        this.onOpenClipboard = onOpenClipboard;
        AppearanceRoot = root;

        var palette = new NativeWpfTheme();
        bool dark = palette.Dark;
        Brush ink = palette.Ink;
        Brush muted = dark ? Tint(180, 232, 236, 244) : Tint(160, 28, 34, 46);
        Brush accent = dark ? Tint(255, 56, 189, 136) : Tint(255, 16, 148, 96);
        Brush accentSoft = dark ? Tint(44, 56, 189, 136) : Tint(26, 16, 148, 96);

        Title = "Magic 截图提示";
        WindowStyle = WindowStyle.None;
        ResizeMode = ResizeMode.NoResize;
        ShowInTaskbar = false;
        ShowActivated = false;
        Topmost = true;
        AllowsTransparency = false;
        SizeToContent = SizeToContent.WidthAndHeight;
        Background = Brushes.Transparent;
        Cursor = Cursors.Hand;

        card = new NativeSmoothBorder
        {
            CornerRadius = new(14),
            Background = palette.MaterialBackground(CommunityPreferences.Load(root).Translucency),
            BorderBrush = dark ? Tint(44, 255, 255, 255) : Tint(36, 20, 24, 34),
            BorderThickness = new(1),
            Padding = new(8, 7, 12, 7)
        };

        var row = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        thumbFrame = new Border
        {
            Width = 56,
            Height = 38,
            CornerRadius = new(6),
            Background = dark ? Tint(24, 255, 255, 255) : Tint(16, 16, 24, 42),
            ClipToBounds = true,
            Margin = new(0, 0, 10, 0),
            Child = thumb
        };
        thumb.Stretch = Stretch.UniformToFill;
        row.Children.Add(thumbFrame);

        kindGlyph.FontSize = 12;
        kindGlyph.FontWeight = FontWeights.SemiBold;
        kindGlyph.Foreground = accent;
        kindGlyph.HorizontalAlignment = HorizontalAlignment.Center;
        kindGlyph.VerticalAlignment = VerticalAlignment.Center;
        kindBadge = new Border
        {
            Width = 26,
            Height = 26,
            CornerRadius = new(13),
            Background = accentSoft,
            Margin = new(0, 0, 9, 0),
            Visibility = Visibility.Collapsed,
            Child = kindGlyph
        };
        row.Children.Add(kindBadge);

        var info = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
        var head = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        titleText.Text = "已截取图片";
        titleText.FontSize = 12.5;
        titleText.FontWeight = FontWeights.SemiBold;
        titleText.Foreground = ink;
        head.Children.Add(titleText);

        sourcePill.CornerRadius = new(4);
        sourcePill.Background = accentSoft;
        sourcePill.Padding = new(5, 1, 5, 1);
        sourcePill.Margin = new(6, 0, 0, 0);
        sourceText.FontSize = 10.5;
        sourceText.Foreground = accent;
        sourcePill.Child = sourceText;
        head.Children.Add(sourcePill);
        info.Children.Add(head);

        detailText.FontSize = 11;
        detailText.Foreground = muted;
        detailText.Margin = new(0, 2, 0, 0);
        info.Children.Add(detailText);
        row.Children.Add(info);

        card.Child = row;
        Content = card;

        lingerTimer.Tick += (_, _) =>
        {
            if (IsMouseOver) return;
            lingerTimer.Stop();
            Dismiss();
        };

        MouseEnter += (_, _) => lingerTimer.Stop();
        MouseLeave += (_, _) =>
        {
            if (!IsVisible || isDismissing) return;
            lingerTimer.Interval = TimeSpan.FromMilliseconds(800);
            lingerTimer.Start();
        };
        MouseLeftButtonDown += (_, e) =>
        {
            pointerDown = true;
            dragInitiated = false;
            dragStartPoint = e.GetPosition(this);
        };
        MouseMove += (_, e) =>
        {
            if (!pointerDown || dragInitiated || e.LeftButton != MouseButtonState.Pressed) return;
            if (currentDragFiles is not { Length: > 0 } files) return;
            Point current = e.GetPosition(this);
            if (Math.Abs(current.X - dragStartPoint.X) < SystemParameters.MinimumHorizontalDragDistance &&
                Math.Abs(current.Y - dragStartPoint.Y) < SystemParameters.MinimumVerticalDragDistance)
                return;
            dragInitiated = true;
            pointerDown = false;
            lingerTimer.Stop();
            try
            {
                var payload = new DataObject(DataFormats.FileDrop, files);
                DragDrop.DoDragDrop(this, payload, DragDropEffects.Copy);
            }
            catch { }
            Dismiss();
        };
        MouseLeftButtonUp += (_, _) =>
        {
            bool shouldClick = pointerDown && !dragInitiated;
            pointerDown = false;
            dragInitiated = false;
            if (!shouldClick) return;
            string? downloaded = currentDownloadedFile;
            Dismiss(immediate: true);
            if (!string.IsNullOrWhiteSpace(downloaded) && File.Exists(downloaded))
            {
                try
                {
                    var psi = new ProcessStartInfo(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe"))
                    {
                        UseShellExecute = false
                    };
                    psi.ArgumentList.Add("/select,");
                    psi.ArgumentList.Add(downloaded);
                    Process.Start(psi)?.Dispose();
                }
                catch { }
                return;
            }
            onOpenClipboard();
        };
        MouseRightButtonUp += (_, e) =>
        {
            e.Handled = true;
            Dismiss();
        };

        SourceInitialized += (_, _) =>
        {
            var hwnd = new WindowInteropHelper(this).Handle;
            if (hwnd != IntPtr.Zero)
            {
                long style = GetWindowLongPtr(hwnd, GwlExStyle).ToInt64();
                SetWindowLongPtr(hwnd, GwlExStyle, new IntPtr(style | WsExToolWindow | WsExNoActivate));
            }
            NativeWindowMaterial.Background(this, new NativeWpfTheme(), CommunityPreferences.Load(root).Translucency);
        };
        Closed += (_, _) => SetYield(false);
    }

    private void SetYield(bool active)
    {
        if (yieldActive == active) return;
        yieldActive = active;
        DynamicPillYieldChanged?.Invoke(active);
    }

    private void ApplyCapsuleRegion(bool capsule)
    {
        var hwnd = new WindowInteropHelper(this).Handle;
        if (hwnd == IntPtr.Zero) return;
        var dpi = VisualTreeHelper.GetDpi(this);
        double sx = dpi.DpiScaleX > 0 ? dpi.DpiScaleX : 1;
        double sy = dpi.DpiScaleY > 0 ? dpi.DpiScaleY : 1;
        double radiusDip = capsule ? Math.Max(14, ActualHeight * 0.5) : 14;
        card.CornerRadius = new(radiusDip);
        int pw = Math.Max(1, (int)Math.Ceiling(ActualWidth * sx));
        int ph = Math.Max(1, (int)Math.Ceiling(ActualHeight * sy));
        int diam = Math.Max(2, (int)Math.Round(radiusDip * 2.0 * sy));
        IntPtr rgn = CreateRoundRectRgn(0, 0, pw + 1, ph + 1, diam, diam);
        if (rgn != IntPtr.Zero && SetWindowRgn(hwnd, rgn, true) == 0)
            DeleteObject(rgn);
        SetWindowPos(hwnd, new IntPtr(-1), 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0010);
    }

    internal void ShowEntry(ClipboardEntry entry)
    {
        if (PureNaturalNative.IsFullscreenBusy())
        {
            Dismiss(immediate: true);
            return;
        }
        isDismissing = false;
        lingerTimer.Stop();

        var prefs = CommunityPreferences.Load(root);
        var palette = new NativeWpfTheme();
        card.Background = palette.MaterialBackground(prefs.Translucency);
        if (prefs.EffectiveDynamicCenterPill)
        {
            card.CornerRadius = new(22);
            card.Padding = new(8, 5, 14, 5);
        }
        else
        {
            card.CornerRadius = new(14);
            card.Padding = new(8, 7, 12, 7);
        }

        currentDownloadedFile = null;
        currentDragFiles = null;
        int lingerMs;
        switch (entry.Kind)
        {
            case "image":
                thumbFrame.Visibility = Visibility.Visible;
                kindBadge.Visibility = Visibility.Collapsed;
                thumb.Source = ClipboardHistoryService.LoadImageForDisplay(entry.ImagePath, 160);
                if (!string.IsNullOrWhiteSpace(entry.ImagePath) && File.Exists(entry.ImagePath))
                    currentDragFiles = [entry.ImagePath];
                titleText.Text = "已复制图片";
                detailText.Text = entry.ImageWidth > 0 && entry.ImageHeight > 0
                    ? (currentDragFiles is not null ? $"{entry.ImageWidth} × {entry.ImageHeight} · 拖出或点击查看" : $"{entry.ImageWidth} × {entry.ImageHeight} · 点击查看")
                    : (currentDragFiles is not null ? "拖出或点击查看" : "点击查看剪贴板");
                lingerMs = 2500;
                break;
            case "link":
                thumbFrame.Visibility = Visibility.Collapsed;
                thumb.Source = null;
                kindBadge.Visibility = Visibility.Visible;
                kindGlyph.Text = "链";
                titleText.Text = "已复制链接";
                detailText.Text = CompactPreview(entry.Text, 30);
                lingerMs = 1800;
                break;
            case "files":
                thumbFrame.Visibility = Visibility.Collapsed;
                thumb.Source = null;
                kindBadge.Visibility = Visibility.Visible;
                kindGlyph.Text = "件";
                var existing = entry.Files.Where(p => !string.IsNullOrWhiteSpace(p) && (File.Exists(p) || Directory.Exists(p))).ToArray();
                if (existing.Length > 0) currentDragFiles = existing;
                titleText.Text = "已复制文件";
                string filePreview = CompactPreview(entry.Text, 24);
                detailText.Text = currentDragFiles is not null ? $"{filePreview} · 可拖出" : filePreview;
                lingerMs = 2200;
                break;
            default:
                thumbFrame.Visibility = Visibility.Collapsed;
                thumb.Source = null;
                kindBadge.Visibility = Visibility.Visible;
                kindGlyph.Text = "文";
                titleText.Text = "已复制文本";
                detailText.Text = CompactPreview(entry.Text, 28);
                lingerMs = 1800;
                break;
        }

        if (!string.IsNullOrWhiteSpace(entry.SourceApp))
        {
            sourceText.Text = entry.SourceApp;
            sourcePill.Visibility = Visibility.Visible;
        }
        else
        {
            sourcePill.Visibility = Visibility.Collapsed;
        }

        UpdateLayout();
        PositionTopCenter();

        SetYield(prefs.EffectiveDynamicCenterPill);
        bool animate = MagicMotion.Allowed(root);
        card.Opacity = animate ? 0 : 1;
        Show();
        ApplyCapsuleRegion(prefs.EffectiveDynamicCenterPill);
        MagicMotion.EnterPanel(card, animate, offsetY: -8, startScale: 0.96, ms: MagicMotion.EnterMs);

        lingerTimer.Interval = TimeSpan.FromMilliseconds(lingerMs);
        lingerTimer.Start();
    }

    internal void ShowDownloadedFile(string fullPath)
    {
        if (PureNaturalNative.IsFullscreenBusy() || string.IsNullOrWhiteSpace(fullPath) || !File.Exists(fullPath))
        {
            Dismiss(immediate: true);
            return;
        }
        isDismissing = false;
        lingerTimer.Stop();

        var prefs = CommunityPreferences.Load(root);
        var palette = new NativeWpfTheme();
        card.Background = palette.MaterialBackground(prefs.Translucency);
        if (prefs.EffectiveDynamicCenterPill)
        {
            card.CornerRadius = new(22);
            card.Padding = new(8, 5, 14, 5);
        }
        else
        {
            card.CornerRadius = new(14);
            card.Padding = new(8, 7, 12, 7);
        }

        currentDownloadedFile = fullPath;
        currentDragFiles = [fullPath];
        string ext = Path.GetExtension(fullPath);
        bool isImage = ext.Equals(".png", StringComparison.OrdinalIgnoreCase)
            || ext.Equals(".jpg", StringComparison.OrdinalIgnoreCase)
            || ext.Equals(".jpeg", StringComparison.OrdinalIgnoreCase)
            || ext.Equals(".webp", StringComparison.OrdinalIgnoreCase)
            || ext.Equals(".bmp", StringComparison.OrdinalIgnoreCase);

        var preview = isImage ? ClipboardHistoryService.LoadImageForDisplay(fullPath, 160) : null;
        if (preview is not null)
        {
            thumbFrame.Visibility = Visibility.Visible;
            kindBadge.Visibility = Visibility.Collapsed;
            thumb.Source = preview;
        }
        else
        {
            thumbFrame.Visibility = Visibility.Collapsed;
            thumb.Source = null;
            kindBadge.Visibility = Visibility.Visible;
            kindGlyph.Text = "下";
        }

        titleText.Text = "下载完成";
        sourceText.Text = "下载";
        sourcePill.Visibility = Visibility.Visible;
        detailText.Text = $"{CompactPreview(Path.GetFileName(fullPath), 22)} · 拖出或点击定位";

        UpdateLayout();
        PositionTopCenter();

        SetYield(prefs.EffectiveDynamicCenterPill);
        bool animate = MagicMotion.Allowed(root);
        card.Opacity = animate ? 0 : 1;
        Show();
        ApplyCapsuleRegion(prefs.EffectiveDynamicCenterPill);
        MagicMotion.EnterPanel(card, animate, offsetY: -8, startScale: 0.96, ms: MagicMotion.EnterMs);

        lingerTimer.Interval = TimeSpan.FromMilliseconds(3500);
        lingerTimer.Start();
    }

    private static string CompactPreview(string text, int maxChars)
    {
        if (string.IsNullOrWhiteSpace(text)) return "点击查看剪贴板";
        string cleaned = text.Replace('\r', ' ').Replace('\n', ' ').Replace('\t', ' ').Trim();
        while (cleaned.Contains("  ", StringComparison.Ordinal))
            cleaned = cleaned.Replace("  ", " ", StringComparison.Ordinal);
        return cleaned.Length > maxChars ? cleaned[..maxChars] + "…" : cleaned;
    }

    internal void Dismiss(bool immediate = false)
    {
        lingerTimer.Stop();
        if (!IsVisible || isDismissing)
        {
            thumb.Source = null;
            return;
        }
        isDismissing = true;
        void Finish()
        {
            isDismissing = false;
            if (IsVisible) Hide();
            card.Opacity = 1;
            thumb.Source = null;
            SetYield(false);
        }
        if (immediate || !MagicMotion.Allowed(root))
        {
            Finish();
            return;
        }
        MagicMotion.ExitPanel(card, true, Finish, offsetY: -6, endScale: 0.97, ms: 90);
    }

    private void PositionTopCenter()
    {
        var work = SystemParameters.WorkArea;
        double monitorTop = 0;
        if (GetCursorPos(out var pt))
        {
            var monitor = MonitorFromPoint(pt, 2);
            var info = new MonitorInfo { Size = Marshal.SizeOf<MonitorInfo>() };
            if (monitor != IntPtr.Zero && GetMonitorInfo(monitor, ref info))
            {
                var dpi = VisualTreeHelper.GetDpi(this);
                double sx = dpi.DpiScaleX > 0 ? dpi.DpiScaleX : 1;
                double sy = dpi.DpiScaleY > 0 ? dpi.DpiScaleY : 1;
                monitorTop = info.Monitor.Top / sy;
                work = new Rect(
                    info.Work.Left / sx,
                    info.Work.Top / sy,
                    (info.Work.Right - info.Work.Left) / sx,
                    (info.Work.Bottom - info.Work.Top) / sy);
            }
        }
        double w = ActualWidth > 0 ? ActualWidth : 210;
        var prefs = CommunityPreferences.Load(root);
        Left = work.Left + (work.Width - w) / 2;
        Top = prefs.EffectiveDynamicCenterPill
            ? (prefs.ToolbarFloatingIslands ? monitorTop + 2 : work.Top + 6)
            : work.Top + 10;
    }

    private static Brush Tint(int a, int r, int g, int b)
    {
        var brush = new SolidColorBrush(Color.FromArgb((byte)a, (byte)r, (byte)g, (byte)b));
        brush.Freeze();
        return brush;
    }

    [StructLayout(LayoutKind.Sequential)] private struct NativePoint { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] private struct NativeRect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] private struct MonitorInfo { public int Size; public NativeRect Monitor, Work; public uint Flags; }

    [DllImport("user32.dll")] private static extern bool GetCursorPos(out NativePoint pt);
    [DllImport("user32.dll")] private static extern IntPtr MonitorFromPoint(NativePoint pt, uint flags);
    [DllImport("user32.dll")] private static extern bool GetMonitorInfo(IntPtr monitor, ref MonitorInfo info);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")] private static extern IntPtr GetWindowLongPtr(IntPtr hWnd, int nIndex);
    [DllImport("user32.dll")] private static extern int SetWindowRgn(IntPtr hWnd, IntPtr hRgn, bool bRedraw);
    [DllImport("user32.dll")] private static extern bool SetWindowPos(IntPtr hWnd, IntPtr hWndInsertAfter, int X, int Y, int cx, int cy, uint uFlags);
    [DllImport("gdi32.dll")] private static extern IntPtr CreateRoundRectRgn(int x1, int y1, int x2, int y2, int cx, int cy);
    [DllImport("gdi32.dll")] private static extern bool DeleteObject(IntPtr hObject);
    [DllImport("user32.dll", EntryPoint = "SetWindowLongPtrW")] private static extern IntPtr SetWindowLongPtr(IntPtr hWnd, int nIndex, IntPtr dwNewLong);
}
