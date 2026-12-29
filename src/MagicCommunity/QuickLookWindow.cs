using System.Diagnostics;
using System.IO;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

// Lightweight frosted QuickLook preview lightbox (zero file lock, Space/Esc instant close).
internal sealed class QuickLookWindow : CommunityWindow
{
    private const int MaxTextBytes = 128 * 1024;
    private static readonly HashSet<string> ImageExts = new(StringComparer.OrdinalIgnoreCase)
    {
        ".png", ".jpg", ".jpeg", ".bmp", ".webp", ".gif", ".ico"
    };
    private static readonly HashSet<string> TextExts = new(StringComparer.OrdinalIgnoreCase)
    {
        ".txt", ".md", ".json", ".xml", ".yaml", ".yml", ".toml", ".ini", ".cfg", ".conf",
        ".log", ".csv", ".tsv", ".cs", ".cpp", ".cc", ".c", ".h", ".hpp", ".rs", ".go",
        ".py", ".js", ".mjs", ".ts", ".tsx", ".jsx", ".html", ".htm", ".css", ".scss",
        ".sql", ".sh", ".bat", ".cmd", ".ps1", ".psm1", ".iss", ".props", ".targets"
    };

    private static QuickLookWindow? active;

    private readonly string root;
    private readonly List<string> siblings;
    private int currentIndex;
    private readonly NativeWpfTheme theme;
    private readonly Brush ink, muted, cardFill, borderBrush, accent;

    private readonly NativeSmoothBorder frame = new();
    private readonly TextBlock titleText = new();
    private readonly TextBlock subtitleText = new();
    private readonly ContentControl contentHost = new();
    private readonly Button copyBtn = new();
    private readonly Button prevBtn = new();
    private readonly Button nextBtn = new();
    private string currentPath = "";
    private BitmapSource? currentBitmap;
    private string? currentTextContent;

    internal static bool IsImageExtension(string? ext) => !string.IsNullOrWhiteSpace(ext) && ImageExts.Contains(ext);
    internal static bool IsTextExtension(string? ext) => !string.IsNullOrWhiteSpace(ext) && TextExts.Contains(ext);

    internal static void ShowFor(string root, string targetPath, IReadOnlyList<string>? siblings = null)
    {
        if (PureNaturalNative.IsFullscreenBusy()) return;
        if (string.IsNullOrWhiteSpace(targetPath) || (!File.Exists(targetPath) && !Directory.Exists(targetPath)))
            return;

        var list = (siblings is { Count: > 0 } ? siblings : [targetPath])
            .Where(p => !string.IsNullOrWhiteSpace(p))
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .ToList();
        int idx = list.FindIndex(p => string.Equals(p, targetPath, StringComparison.OrdinalIgnoreCase));
        if (idx < 0) { list.Insert(0, targetPath); idx = 0; }

        if (active is { IsLoaded: true })
        {
            active.LoadItem(list, idx);
            active.Activate();
            return;
        }

        var win = new QuickLookWindow(root, list, idx);
        active = win;
        win.Show();
        win.Activate();
    }

    private QuickLookWindow(string root, List<string> siblings, int startIndex)
    {
        this.root = root;
        this.siblings = siblings;
        currentIndex = startIndex;
        AppearanceRoot = root;

        theme = new NativeWpfTheme();
        bool dark = theme.Dark;
        ink = theme.Ink;
        muted = theme.Muted;
        cardFill = Tint(dark ? 22 : 196, 255, 255, 255);
        borderBrush = Tint(dark ? 42 : 34, dark ? 255 : 20, dark ? 255 : 24, dark ? 255 : 34);
        accent = dark ? Tint(255, 76, 194, 255) : Tint(255, 0, 103, 192);

        Title = "QuickLook 预览";
        WindowStyle = WindowStyle.None;
        ResizeMode = ResizeMode.CanResize;
        ShowInTaskbar = false;
        Topmost = true;
        WindowStartupLocation = WindowStartupLocation.CenterScreen;
        Width = 820;
        Height = 580;
        MinWidth = 480;
        MinHeight = 360;
        Background = Brushes.Transparent;

        frame.CornerRadius = new(14);
        frame.BorderBrush = borderBrush;
        frame.BorderThickness = new(1);
        frame.Background = theme.MaterialBackground(CommunityPreferences.Load(root).Translucency);
        frame.Padding = new(18, 14, 18, 16);

        var layout = new DockPanel();

        // Top toolbar
        var header = new DockPanel { Margin = new(0, 0, 0, 12), Background = Brushes.Transparent };
        header.MouseLeftButtonDown += (_, e) =>
        {
            if (e.ButtonState == MouseButtonState.Pressed)
                try { DragMove(); } catch { }
        };

        var actions = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        StylePill(copyBtn, "复制", false);
        copyBtn.Margin = new(0, 0, 6, 0);
        copyBtn.Click += (_, _) => CopyCurrent();
        actions.Children.Add(copyBtn);

        var revealBtn = new Button();
        StylePill(revealBtn, "定位", false);
        revealBtn.Margin = new(0, 0, 6, 0);
        revealBtn.Click += (_, _) => RevealCurrent();
        actions.Children.Add(revealBtn);

        var openBtn = new Button();
        StylePill(openBtn, "打开", true);
        openBtn.Margin = new(0, 0, 8, 0);
        openBtn.Click += (_, _) => OpenCurrent();
        actions.Children.Add(openBtn);

        var closeBtn = new Button
        {
            Content = "×",
            Width = 28,
            Height = 28,
            FontSize = 16,
            Foreground = muted,
            Background = Brushes.Transparent,
            BorderThickness = new(0),
            Cursor = Cursors.Hand
        };
        closeBtn.Click += (_, _) => Close();
        actions.Children.Add(closeBtn);
        DockPanel.SetDock(actions, Dock.Right);
        header.Children.Add(actions);

        var titleCol = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
        titleText.FontSize = 15;
        titleText.FontWeight = FontWeights.SemiBold;
        titleText.Foreground = ink;
        titleText.TextTrimming = TextTrimming.CharacterEllipsis;
        subtitleText.FontSize = 11.5;
        subtitleText.Foreground = muted;
        subtitleText.Margin = new(0, 2, 0, 0);
        System.Windows.Documents.Typography.SetNumeralAlignment(subtitleText, FontNumeralAlignment.Tabular);
        titleCol.Children.Add(titleText);
        titleCol.Children.Add(subtitleText);
        header.Children.Add(titleCol);
        DockPanel.SetDock(header, Dock.Top);
        layout.Children.Add(header);

        // Footer navigation hint + prev/next
        var footer = new DockPanel { Margin = new(0, 10, 0, 0) };
        var navPanel = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        StylePill(prevBtn, "← 上一个", false);
        prevBtn.Margin = new(0, 0, 6, 0);
        prevBtn.Click += (_, _) => Step(-1);
        StylePill(nextBtn, "下一个 →", false);
        nextBtn.Click += (_, _) => Step(1);
        navPanel.Children.Add(prevBtn);
        navPanel.Children.Add(nextBtn);
        DockPanel.SetDock(navPanel, Dock.Right);
        footer.Children.Add(navPanel);

        footer.Children.Add(new TextBlock
        {
            Text = "Space / Esc 关闭 · ← / → 切换文件",
            FontSize = 11.5,
            Foreground = muted,
            VerticalAlignment = VerticalAlignment.Center
        });
        DockPanel.SetDock(footer, Dock.Bottom);
        layout.Children.Add(footer);

        // Content surface
        var bodyWrap = new Border
        {
            CornerRadius = new(10),
            Background = cardFill,
            BorderBrush = borderBrush,
            BorderThickness = new(1),
            Padding = new(12),
            Child = contentHost
        };
        layout.Children.Add(bodyWrap);

        frame.Child = layout;
        Content = frame;

        SourceInitialized += (_, _) =>
        {
            var handle = new WindowInteropHelper(this).Handle;
            if (handle != IntPtr.Zero)
                frame.Background = NativeWindowMaterial.Background(this, theme, CommunityPreferences.Load(root).Translucency);
        };
        PreviewKeyDown += (_, e) =>
        {
            if (e.Key is Key.Space or Key.Escape) { e.Handled = true; Close(); }
            else if (e.Key == Key.Left) { e.Handled = true; Step(-1); }
            else if (e.Key == Key.Right) { e.Handled = true; Step(1); }
            else if (e.Key == Key.Enter) { e.Handled = true; OpenCurrent(); }
        };
        Closed += (_, _) =>
        {
            currentBitmap = null;
            currentTextContent = null;
            contentHost.Content = null;
            if (ReferenceEquals(active, this)) active = null;
        };

        LoadItem(siblings, startIndex);
    }

    private void StylePill(Button btn, string text, bool primary)
    {
        btn.Content = text;
        btn.Height = 28;
        btn.Padding = new(11, 0, 11, 0);
        btn.FontSize = 12;
        btn.Foreground = primary ? Brushes.White : ink;
        btn.Background = primary ? accent : cardFill;
        btn.BorderBrush = primary ? Brushes.Transparent : borderBrush;
        btn.BorderThickness = new(1);
        btn.Cursor = Cursors.Hand;
    }

    private void Step(int delta)
    {
        if (siblings.Count <= 1) return;
        currentIndex = (currentIndex + delta + siblings.Count) % siblings.Count;
        RenderPath(siblings[currentIndex]);
    }

    private void LoadItem(List<string> list, int index)
    {
        siblings.Clear();
        siblings.AddRange(list);
        currentIndex = Math.Clamp(index, 0, Math.Max(0, siblings.Count - 1));
        RenderPath(siblings[currentIndex]);
    }

    private void RenderPath(string path)
    {
        currentPath = path;
        currentBitmap = null;
        currentTextContent = null;
        bool multi = siblings.Count > 1;
        prevBtn.Visibility = multi ? Visibility.Visible : Visibility.Collapsed;
        nextBtn.Visibility = multi ? Visibility.Visible : Visibility.Collapsed;

        string name = Path.GetFileName(path);
        titleText.Text = string.IsNullOrEmpty(name) ? path : name;

        if (Directory.Exists(path))
        {
            copyBtn.Visibility = Visibility.Collapsed;
            var di = new DirectoryInfo(path);
            subtitleText.Text = $"文件夹 · 修改于 {di.LastWriteTime:yyyy-MM-dd HH:mm}";
            var list = new StackPanel();
            try
            {
                var items = di.EnumerateFileSystemInfos().Take(60).ToList();
                foreach (var entry in items)
                {
                    bool isDir = entry is DirectoryInfo;
                    string sizeText = isDir ? "文件夹" : FormatBytes(((FileInfo)entry).Length);
                    var row = new DockPanel { Margin = new(0, 2, 0, 2) };
                    var right = new TextBlock { Text = sizeText, FontSize = 11.5, Foreground = muted, Margin = new(12, 0, 0, 0) };
                    System.Windows.Documents.Typography.SetNumeralAlignment(right, FontNumeralAlignment.Tabular);
                    DockPanel.SetDock(right, Dock.Right);
                    row.Children.Add(right);
                    row.Children.Add(new TextBlock
                    {
                        Text = (isDir ? "📁 " : "📄 ") + entry.Name,
                        FontSize = 12.5,
                        Foreground = ink,
                        TextTrimming = TextTrimming.CharacterEllipsis
                    });
                    list.Children.Add(row);
                }
                if (items.Count == 0)
                    list.Children.Add(new TextBlock { Text = "空文件夹", FontSize = 13, Foreground = muted, HorizontalAlignment = HorizontalAlignment.Center, Margin = new(0, 40, 0, 0) });
            }
            catch (Exception ex)
            {
                list.Children.Add(new TextBlock { Text = "无法读取目录内容：" + ex.Message, FontSize = 12.5, Foreground = muted });
            }
            contentHost.Content = new ScrollViewer { Content = list, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
            return;
        }

        if (!File.Exists(path))
        {
            copyBtn.Visibility = Visibility.Collapsed;
            subtitleText.Text = "文件已不存在";
            contentHost.Content = new TextBlock { Text = path, Foreground = muted, HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center };
            return;
        }

        var fi = new FileInfo(path);
        string ext = fi.Extension;
        subtitleText.Text = $"{FormatBytes(fi.Length)} · {fi.LastWriteTime:yyyy-MM-dd HH:mm}";

        if (IsImageExtension(ext))
        {
            try
            {
                using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                var bmp = new BitmapImage();
                bmp.BeginInit();
                bmp.CacheOption = BitmapCacheOption.OnLoad;
                bmp.StreamSource = fs;
                bmp.EndInit();
                bmp.Freeze();
                currentBitmap = bmp;
                subtitleText.Text = $"{bmp.PixelWidth} × {bmp.PixelHeight} · {FormatBytes(fi.Length)} · {fi.LastWriteTime:yyyy-MM-dd HH:mm}";
                copyBtn.Visibility = Visibility.Visible;
                copyBtn.Content = "复制图片";
                contentHost.Content = new Image
                {
                    Source = bmp,
                    Stretch = Stretch.Uniform,
                    HorizontalAlignment = HorizontalAlignment.Center,
                    VerticalAlignment = VerticalAlignment.Center
                };
                return;
            }
            catch { }
        }

        if (IsTextExtension(ext) && fi.Length <= 8 * 1024 * 1024)
        {
            try
            {
                using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                int toRead = (int)Math.Min(MaxTextBytes, fs.Length);
                byte[] buffer = new byte[toRead];
                int read = fs.Read(buffer, 0, toRead);
                string text = Encoding.UTF8.GetString(buffer, 0, read);
                if (fs.Length > MaxTextBytes) text += "\n\n…（文件较大，仅预览前 128 KiB）";
                currentTextContent = text;
                copyBtn.Visibility = Visibility.Visible;
                copyBtn.Content = "复制文本";
                contentHost.Content = new TextBox
                {
                    Text = text,
                    IsReadOnly = true,
                    Background = Brushes.Transparent,
                    BorderThickness = new(0),
                    Foreground = ink,
                    FontFamily = new FontFamily("Cascadia Mono, Consolas, Microsoft YaHei UI"),
                    FontSize = 12.5,
                    TextWrapping = TextWrapping.NoWrap,
                    VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
                    HorizontalScrollBarVisibility = ScrollBarVisibility.Auto
                };
                return;
            }
            catch { }
        }

        copyBtn.Visibility = Visibility.Collapsed;
        var meta = new StackPanel { VerticalAlignment = VerticalAlignment.Center, HorizontalAlignment = HorizontalAlignment.Center };
        meta.Children.Add(new TextBlock
        {
            Text = string.IsNullOrEmpty(ext) ? "FILE" : ext.TrimStart('.').ToUpperInvariant(),
            FontSize = 28,
            FontWeight = FontWeights.SemiBold,
            Foreground = accent,
            HorizontalAlignment = HorizontalAlignment.Center,
            Margin = new(0, 0, 0, 10)
        });
        meta.Children.Add(new TextBlock
        {
            Text = fi.Name,
            FontSize = 15,
            FontWeight = FontWeights.Medium,
            Foreground = ink,
            HorizontalAlignment = HorizontalAlignment.Center,
            TextWrapping = TextWrapping.Wrap,
            MaxWidth = 520,
            Margin = new(0, 0, 0, 6)
        });
        meta.Children.Add(new TextBlock
        {
            Text = fi.FullName,
            FontSize = 11.5,
            Foreground = muted,
            HorizontalAlignment = HorizontalAlignment.Center,
            TextWrapping = TextWrapping.Wrap,
            MaxWidth = 560
        });
        contentHost.Content = meta;
    }

    private void CopyCurrent()
    {
        try
        {
            if (currentBitmap is not null)
            {
                Clipboard.SetImage(currentBitmap);
                copyBtn.Content = "已复制";
            }
            else if (currentTextContent is not null)
            {
                Clipboard.SetText(currentTextContent);
                copyBtn.Content = "已复制";
            }
        }
        catch { }
    }

    private void OpenCurrent()
    {
        if (string.IsNullOrWhiteSpace(currentPath)) return;
        try { Process.Start(new ProcessStartInfo(currentPath) { UseShellExecute = true })?.Dispose(); } catch { }
        Close();
    }

    private void RevealCurrent()
    {
        if (string.IsNullOrWhiteSpace(currentPath)) return;
        try
        {
            var psi = new ProcessStartInfo(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe"))
            {
                UseShellExecute = false
            };
            psi.ArgumentList.Add("/select,");
            psi.ArgumentList.Add(currentPath);
            Process.Start(psi)?.Dispose();
        }
        catch { }
        Close();
    }

    private static string FormatBytes(long bytes)
    {
        if (bytes < 1024) return $"{bytes} B";
        if (bytes < 1024 * 1024) return $"{bytes / 1024.0:0.#} KB";
        if (bytes < 1024L * 1024 * 1024) return $"{bytes / (1024.0 * 1024):0.##} MB";
        return $"{bytes / (1024.0 * 1024 * 1024):0.##} GB";
    }

    private static Brush Tint(int a, int r, int g, int b)
    {
        var brush = new SolidColorBrush(Color.FromArgb((byte)a, (byte)r, (byte)g, (byte)b));
        brush.Freeze();
        return brush;
    }
}
