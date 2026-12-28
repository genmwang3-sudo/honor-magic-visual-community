using System.ComponentModel;
using System.IO;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Magic.ToolbarExtension;
using Microsoft.Win32;

namespace MagicAiPlugin;

internal sealed class MainWindow : Window
{
    private const int MaxImages = 4;
    private const int MaxImageBytes = 4 * 1024 * 1024;
    private const int MaxImageDimension = 1600;

    private readonly AiConfig config;
    private readonly AiClient client = new();
    private readonly AiToolExecutor toolExecutor;
    private readonly List<ChatMessage> history = [];
    private readonly List<(ImageAttachment Attachment, BitmapSource Preview)> pendingImages = [];
    private readonly Action<ToolbarContent> publishToolbar;
    private readonly Action resetToolbar;
    private readonly Action exitPlugin;

    private readonly Border mountBadge;
    private readonly TextBlock mountText;
    private readonly Border settingsPanel;
    private readonly TextBox baseUrlBox;
    private readonly TextBox modelBox;
    private readonly PasswordBox apiKeyBox;
    private readonly TextBox systemPromptBox;
    private readonly CheckBox enableToolsBox;
    private readonly TextBlock settingsNotice;
    private readonly ScrollViewer chatScroll;
    private readonly StackPanel chatList;
    private readonly Border previewStrip;
    private readonly StackPanel previewList;
    private readonly TextBox inputBox;
    private readonly Button sendButton;

    private CancellationTokenSource? inflight;
    private bool mounted;
    private bool allowClose;
    private ToolbarContent? customBaseContent;

    private static Brush Hex(string hex) => (Brush)new BrushConverter().ConvertFromString(hex)!;
    private static readonly Brush BgWindow = Hex("#18191C");
    private static readonly Brush BgSurface = Hex("#22242A");
    private static readonly Brush BgInput = Hex("#2A2D35");
    private static readonly Brush BgAccent = Hex("#3B82F6");
    private static readonly Brush BgDanger = Hex("#DC2626");
    private static readonly Brush BgUser = Hex("#2563EB");
    private static readonly Brush BgAi = Hex("#262930");
    private static readonly Brush BgTrace = Hex("#1F2329");
    private static readonly Brush BorderSubtle = Hex("#343842");
    private static readonly Brush FgPrimary = Hex("#F2F4F8");
    private static readonly Brush FgMuted = Hex("#9CA3AF");
    private static readonly Brush StatusOk = Hex("#22C55E");
    private static readonly Brush StatusWait = Hex("#F59E0B");

    internal MainWindow(AiConfig config, Action<ToolbarContent> publishToolbar, Action resetToolbar, Action exitPlugin)
    {
        this.config = config;
        this.publishToolbar = publishToolbar;
        this.resetToolbar = resetToolbar;
        this.exitPlugin = exitPlugin;

        toolExecutor = new AiToolExecutor(
            live => Dispatcher.BeginInvoke(() =>
            {
                customBaseContent = live;
                this.publishToolbar(live);
            }),
            () => Dispatcher.BeginInvoke(() =>
            {
                customBaseContent = null;
                this.resetToolbar();
            }));

        Title = "Magic AI 助手";
        Width = 560;
        Height = 720;
        MinWidth = 440;
        MinHeight = 480;
        WindowStartupLocation = WindowStartupLocation.CenterScreen;
        Background = BgWindow;
        Foreground = FgPrimary;
        FontFamily = new FontFamily("Microsoft YaHei UI, Segoe UI");
        FontSize = 13;

        var root = new DockPanel { Margin = new Thickness(14) };
        Content = root;

        // Top toolbar
        var header = new DockPanel { Margin = new Thickness(0, 0, 0, 10) };
        DockPanel.SetDock(header, Dock.Top);
        root.Children.Add(header);

        var leftHeader = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        DockPanel.SetDock(leftHeader, Dock.Left);
        leftHeader.Children.Add(new TextBlock
        {
            Text = "Magic AI 助手",
            FontSize = 16,
            FontWeight = FontWeights.SemiBold,
            Foreground = FgPrimary,
            VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(0, 0, 10, 0)
        });
        mountText = new TextBlock { Text = "等待启用", FontSize = 11, Foreground = StatusWait, VerticalAlignment = VerticalAlignment.Center };
        mountBadge = new Border
        {
            Background = BgSurface,
            BorderBrush = BorderSubtle,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(8, 2, 8, 2),
            Child = mountText,
            VerticalAlignment = VerticalAlignment.Center
        };
        leftHeader.Children.Add(mountBadge);
        header.Children.Add(leftHeader);

        var actions = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        var newChatBtn = MakeButton("新对话", false);
        newChatBtn.Click += (_, _) => ResetConversation();
        var settingsBtn = MakeButton("模型设置", false);
        settingsBtn.Margin = new Thickness(6, 0, 0, 0);
        settingsBtn.Click += (_, _) => ToggleSettings();
        var resetBtn = MakeButton("还原顶栏", false);
        resetBtn.Margin = new Thickness(6, 0, 0, 0);
        resetBtn.Click += (_, _) =>
        {
            customBaseContent = null;
            this.resetToolbar();
        };
        var exitBtn = MakeButton("退出", false);
        exitBtn.Margin = new Thickness(6, 0, 0, 0);
        exitBtn.Click += (_, _) => RequestExit();
        actions.Children.Add(newChatBtn);
        actions.Children.Add(settingsBtn);
        actions.Children.Add(resetBtn);
        actions.Children.Add(exitBtn);
        header.Children.Add(actions);

        // Collapsible settings panel
        baseUrlBox = MakeTextBox(config.BaseUrl);
        modelBox = MakeTextBox(config.Model);
        apiKeyBox = new PasswordBox
        {
            Password = config.ApiKey,
            Background = BgInput,
            Foreground = FgPrimary,
            BorderBrush = BorderSubtle,
            BorderThickness = new Thickness(1),
            Padding = new Thickness(8, 6, 8, 6),
            Margin = new Thickness(0, 3, 0, 8)
        };
        systemPromptBox = MakeTextBox(config.SystemPrompt, multiline: true);
        systemPromptBox.Height = 52;
        enableToolsBox = new CheckBox
        {
            Content = "启用工具调用（顶栏热更新 / 系统信息 / 导出插件）",
            IsChecked = config.EnableTools,
            Foreground = FgPrimary,
            Margin = new Thickness(0, 0, 0, 8)
        };
        settingsNotice = new TextBlock { FontSize = 11, Foreground = FgMuted, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(10, 0, 0, 0) };

        var settingsBody = new StackPanel();
        settingsBody.Children.Add(MakeLabel("Base URL（OpenAI 兼容，如 https://api.deepseek.com/v1 或 http://localhost:11434/v1）"));
        settingsBody.Children.Add(baseUrlBox);
        settingsBody.Children.Add(MakeLabel("Model"));
        settingsBody.Children.Add(modelBox);
        settingsBody.Children.Add(MakeLabel("API Key（留空时读取环境变量 MAGIC_AI_API_KEY / OPENAI_API_KEY）"));
        settingsBody.Children.Add(apiKeyBox);
        settingsBody.Children.Add(MakeLabel("附加系统提示词"));
        settingsBody.Children.Add(systemPromptBox);
        settingsBody.Children.Add(enableToolsBox);

        var saveRow = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 2, 0, 0) };
        var saveBtn = MakeButton("保存", true);
        saveBtn.Click += (_, _) => SaveSettings();
        saveRow.Children.Add(saveBtn);
        saveRow.Children.Add(settingsNotice);
        settingsBody.Children.Add(saveRow);

        settingsPanel = new Border
        {
            Background = BgSurface,
            BorderBrush = BorderSubtle,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(12),
            Margin = new Thickness(0, 0, 0, 10),
            Visibility = Visibility.Collapsed,
            Child = settingsBody
        };
        DockPanel.SetDock(settingsPanel, Dock.Top);
        root.Children.Add(settingsPanel);

        // Bottom container (image preview strip + input row)
        var bottomStack = new StackPanel { Margin = new Thickness(0, 10, 0, 0) };
        DockPanel.SetDock(bottomStack, Dock.Bottom);
        root.Children.Add(bottomStack);

        previewList = new StackPanel { Orientation = Orientation.Horizontal };
        previewStrip = new Border
        {
            Background = BgSurface,
            BorderBrush = BorderSubtle,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(8),
            Padding = new Thickness(6),
            Margin = new Thickness(0, 0, 0, 6),
            Visibility = Visibility.Collapsed,
            Child = new ScrollViewer { HorizontalScrollBarVisibility = ScrollBarVisibility.Auto, VerticalScrollBarVisibility = ScrollBarVisibility.Disabled, Content = previewList }
        };
        bottomStack.Children.Add(previewStrip);

        var inputDock = new DockPanel();
        bottomStack.Children.Add(inputDock);

        var uploadBtn = MakeButton("图片", false);
        uploadBtn.Width = 54;
        uploadBtn.Height = 56;
        uploadBtn.Margin = new Thickness(0, 0, 8, 0);
        uploadBtn.ToolTip = "上传图片（也支持 Ctrl+V 粘贴）";
        uploadBtn.Click += (_, _) => PickImages();
        DockPanel.SetDock(uploadBtn, Dock.Left);
        inputDock.Children.Add(uploadBtn);

        sendButton = MakeButton("发送", true);
        sendButton.Width = 76;
        sendButton.Height = 56;
        sendButton.Margin = new Thickness(8, 0, 0, 0);
        sendButton.Click += async (_, _) => await HandleSendOrStopAsync();
        DockPanel.SetDock(sendButton, Dock.Right);
        inputDock.Children.Add(sendButton);

        inputBox = new TextBox
        {
            AcceptsReturn = true,
            TextWrapping = TextWrapping.Wrap,
            VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            Height = 56,
            Background = BgInput,
            Foreground = FgPrimary,
            CaretBrush = FgPrimary,
            BorderBrush = BorderSubtle,
            BorderThickness = new Thickness(1),
            Padding = new Thickness(10, 8, 10, 8)
        };
        inputBox.PreviewKeyDown += async (_, e) =>
        {
            if (e.Key == Key.V && (Keyboard.Modifiers & ModifierKeys.Control) != 0)
            {
                if (TryPasteClipboardImage())
                    e.Handled = true;
                return;
            }
            if (e.Key == Key.Enter && (Keyboard.Modifiers & ModifierKeys.Shift) == 0)
            {
                e.Handled = true;
                if (inflight is null) await HandleSendOrStopAsync();
            }
        };
        DataObject.AddPastingHandler(inputBox, (_, e) =>
        {
            if (e.DataObject.GetDataPresent(DataFormats.Bitmap) ||
                (e.DataObject.GetDataPresent(DataFormats.FileDrop) &&
                 e.DataObject.GetData(DataFormats.FileDrop) is string[] files &&
                 files.Any(IsImagePath)))
            {
                if (TryPasteClipboardImage())
                    e.CancelCommand();
            }
        });
        inputDock.Children.Add(inputBox);

        // Chat list
        chatList = new StackPanel();
        chatScroll = new ScrollViewer
        {
            VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            Background = BgSurface,
            Padding = new Thickness(10),
            Content = chatList
        };
        var chatFrame = new Border
        {
            Background = BgSurface,
            BorderBrush = BorderSubtle,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            ClipToBounds = true,
            Child = chatScroll
        };
        root.Children.Add(chatFrame);

        LoadSavedConversation();

        PreviewKeyDown += (_, e) =>
        {
            if (e.Key == Key.Escape && inflight is not null)
            {
                e.Handled = true;
                inflight.Cancel();
            }
        };
        Closing += OnClosing;
        Closed += (_, _) =>
        {
            inflight?.Cancel();
            inflight?.Dispose();
            client.Dispose();
        };
    }

    private void LoadSavedConversation()
    {
        var saved = ChatHistoryStore.Load();
        if (saved.Count == 0)
        {
            AddAssistantBubble("已内置 Magic.ToolbarExtension/1 协议、上下文记忆、工具调用与图片多模态。可直接对话，或按 Ctrl+V 粘贴图片。", null);
            return;
        }
        history.AddRange(saved);
        foreach (var msg in saved)
        {
            if (msg.Role == "user")
                AddUserBubble(msg.Content, null, msg.ImageCount);
            else if (msg.Role == "assistant")
            {
                ToolbarPluginExtractor.TryExtract(msg.Content, out var extracted, out _);
                AddAssistantBubble(msg.Content, extracted);
            }
        }
    }

    private void ResetConversation()
    {
        if (inflight is not null)
            inflight.Cancel();
        history.Clear();
        ChatHistoryStore.Clear();
        pendingImages.Clear();
        RefreshPreviewStrip();
        chatList.Children.Clear();
        AddAssistantBubble("已开启新对话。", null);
    }

    internal void SetMounted(bool isMounted)
    {
        mounted = isMounted;
        mountText.Text = isMounted ? "顶栏已连接" : "等待在「设置 → 插件」启用";
        mountText.Foreground = isMounted ? StatusOk : StatusWait;
        if (!isMounted && !allowClose && !IsVisible)
            ShowAndActivate();
    }

    internal void ToggleVisibility()
    {
        if (IsVisible && IsActive) Hide();
        else ShowAndActivate();
    }

    internal void ShowSettings()
    {
        ShowAndActivate();
        settingsPanel.Visibility = Visibility.Visible;
    }

    internal void ClearOverlay()
    {
        if (customBaseContent is { } custom)
            publishToolbar(ToolbarPluginExtractor.BuildLiveContent(custom with { Overlay = null }));
        else
            resetToolbar();
    }

    internal void RequestExit()
    {
        allowClose = true;
        exitPlugin();
        Close();
    }

    private void OnClosing(object? sender, CancelEventArgs e)
    {
        if (!allowClose && mounted)
        {
            e.Cancel = true;
            Hide();
        }
    }

    private void ShowAndActivate()
    {
        if (!IsVisible) Show();
        if (WindowState == WindowState.Minimized) WindowState = WindowState.Normal;
        Activate();
    }

    private void ToggleSettings()
    {
        settingsPanel.Visibility = settingsPanel.Visibility == Visibility.Visible ? Visibility.Collapsed : Visibility.Visible;
    }

    private void SaveSettings()
    {
        config.BaseUrl = baseUrlBox.Text.Trim();
        config.Model = modelBox.Text.Trim();
        config.ApiKey = apiKeyBox.Password;
        config.SystemPrompt = systemPromptBox.Text.Trim();
        config.EnableTools = enableToolsBox.IsChecked == true;
        try
        {
            config.Save();
            settingsNotice.Text = "已保存";
            settingsNotice.Foreground = StatusOk;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            settingsNotice.Text = "保存失败：" + ex.Message;
            settingsNotice.Foreground = Hex("#EF4444");
        }
    }

    private void PickImages()
    {
        var dialog = new OpenFileDialog
        {
            Filter = "图片文件 (*.png;*.jpg;*.jpeg;*.webp;*.bmp)|*.png;*.jpg;*.jpeg;*.webp;*.bmp",
            Multiselect = true
        };
        if (dialog.ShowDialog(this) != true) return;
        foreach (string file in dialog.FileNames)
            TryAddImageFile(file);
    }

    private bool TryPasteClipboardImage()
    {
        try
        {
            if (Clipboard.ContainsImage())
            {
                var bitmap = Clipboard.GetImage();
                if (bitmap is not null)
                    return AddBitmapSource(bitmap, "clipboard.png");
            }
            if (Clipboard.ContainsFileDropList())
            {
                bool added = false;
                foreach (string? file in Clipboard.GetFileDropList())
                {
                    if (file is not null && IsImagePath(file) && TryAddImageFile(file))
                        added = true;
                }
                return added;
            }
        }
        catch (Exception ex) when (ex is not OutOfMemoryException)
        {
            AddTraceBubble("读取剪贴板图片失败：" + ex.Message);
        }
        return false;
    }

    private static bool IsImagePath(string path)
    {
        string ext = Path.GetExtension(path);
        return ext.Equals(".png", StringComparison.OrdinalIgnoreCase) ||
               ext.Equals(".jpg", StringComparison.OrdinalIgnoreCase) ||
               ext.Equals(".jpeg", StringComparison.OrdinalIgnoreCase) ||
               ext.Equals(".webp", StringComparison.OrdinalIgnoreCase) ||
               ext.Equals(".bmp", StringComparison.OrdinalIgnoreCase);
    }

    private bool TryAddImageFile(string path)
    {
        if (pendingImages.Count >= MaxImages)
        {
            AddTraceBubble($"最多附带 {MaxImages} 张图片。");
            return false;
        }
        try
        {
            var bmp = new BitmapImage();
            bmp.BeginInit();
            bmp.CacheOption = BitmapCacheOption.OnLoad;
            bmp.UriSource = new Uri(path);
            bmp.EndInit();
            bmp.Freeze();
            return AddBitmapSource(bmp, Path.GetFileName(path));
        }
        catch (Exception ex) when (ex is not OutOfMemoryException)
        {
            AddTraceBubble("加载图片失败：" + ex.Message);
            return false;
        }
    }

    private bool AddBitmapSource(BitmapSource source, string fileName)
    {
        if (pendingImages.Count >= MaxImages)
        {
            AddTraceBubble($"最多附带 {MaxImages} 张图片。");
            return false;
        }
        BitmapSource scaled = source;
        double maxSide = Math.Max(source.PixelWidth, source.PixelHeight);
        if (maxSide > MaxImageDimension)
        {
            double factor = MaxImageDimension / maxSide;
            var transformed = new TransformedBitmap(source, new ScaleTransform(factor, factor));
            transformed.Freeze();
            scaled = transformed;
        }
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(scaled));
        using var ms = new MemoryStream();
        encoder.Save(ms);
        byte[] bytes = ms.ToArray();
        if (bytes.Length > MaxImageBytes)
        {
            AddTraceBubble($"图片 {fileName} 编码后超过 4 MB，已跳过。");
            return false;
        }
        pendingImages.Add((new ImageAttachment(fileName, "image/png", Convert.ToBase64String(bytes)), scaled));
        RefreshPreviewStrip();
        return true;
    }

    private void RefreshPreviewStrip()
    {
        previewList.Children.Clear();
        if (pendingImages.Count == 0)
        {
            previewStrip.Visibility = Visibility.Collapsed;
            return;
        }
        previewStrip.Visibility = Visibility.Visible;
        for (int i = 0; i < pendingImages.Count; i++)
        {
            int index = i;
            var item = pendingImages[i];
            var grid = new Grid { Width = 54, Height = 54, Margin = new Thickness(0, 0, 6, 0) };
            grid.Children.Add(new Border
            {
                CornerRadius = new CornerRadius(6),
                BorderBrush = BorderSubtle,
                BorderThickness = new Thickness(1),
                ClipToBounds = true,
                Child = new Image { Source = item.Preview, Stretch = Stretch.UniformToFill }
            });
            var removeBtn = new Button
            {
                Content = "×",
                Width = 18,
                Height = 18,
                FontSize = 11,
                Padding = new Thickness(0),
                HorizontalAlignment = HorizontalAlignment.Right,
                VerticalAlignment = VerticalAlignment.Top,
                Background = BgDanger,
                Foreground = Brushes.White,
                BorderThickness = new Thickness(0),
                Cursor = Cursors.Hand
            };
            removeBtn.Click += (_, _) =>
            {
                if (index < pendingImages.Count)
                {
                    pendingImages.RemoveAt(index);
                    RefreshPreviewStrip();
                }
            };
            grid.Children.Add(removeBtn);
            previewList.Children.Add(grid);
        }
    }

    private async Task HandleSendOrStopAsync()
    {
        if (inflight is not null)
        {
            inflight.Cancel();
            return;
        }

        string prompt = inputBox.Text.Trim();
        if (prompt.Length == 0 && pendingImages.Count == 0) return;
        if (prompt.Length == 0) prompt = "请查看这张图片。";

        var attachments = pendingImages.Select(x => x.Attachment).ToList();
        var previews = pendingImages.Select(x => x.Preview).ToList();

        inputBox.Clear();
        pendingImages.Clear();
        RefreshPreviewStrip();

        AddUserBubble(prompt, previews, attachments.Count);
        history.Add(new ChatMessage("user", prompt, attachments.Count));
        ChatHistoryStore.Save(history);

        using var cts = new CancellationTokenSource();
        inflight = cts;
        SetSendingState(true);
        PublishBusy();

        try
        {
            string reply = await client.CompleteAsync(
                config,
                history,
                attachments,
                toolExecutor,
                trace => Dispatcher.BeginInvoke(() => AddTraceBubble(trace)),
                cts.Token);

            history.Add(new ChatMessage("assistant", reply));
            ChatHistoryStore.Save(history);

            ToolbarPluginExtractor.TryExtract(reply, out var extracted, out _);
            AddAssistantBubble(reply, extracted);

            if (!IsVisible)
                PublishReplyOverlay(reply);
            else
                RestoreIdleToolbar();
        }
        catch (OperationCanceledException)
        {
            AddAssistantBubble("已终止生成。", null);
            RestoreIdleToolbar();
        }
        catch (Exception ex) when (ex is not OutOfMemoryException)
        {
            AddAssistantBubble("请求失败：" + ex.Message, null);
            RestoreIdleToolbar();
        }
        finally
        {
            inflight = null;
            SetSendingState(false);
        }
    }

    private void SetSendingState(bool sending)
    {
        sendButton.Content = sending ? "终止" : "发送";
        sendButton.Background = sending ? BgDanger : BgAccent;
        sendButton.BorderBrush = sending ? BgDanger : BgAccent;
    }

    private void PublishBusy()
    {
        publishToolbar(new ToolbarContent(
            [new ToolbarSegment("status", [new ToolbarRun(config.ToolbarLabel, true), new ToolbarRun(" · 思考中")], new ToolbarIndicator("busy", 6), "open-chat", "open-settings")],
            MaxWidth: 260));
    }

    private void RestoreIdleToolbar()
    {
        if (customBaseContent is { } custom)
            publishToolbar(ToolbarPluginExtractor.BuildLiveContent(custom));
        else
            resetToolbar();
    }

    private void PublishReplyOverlay(string reply)
    {
        string summary = CleanOneLine(reply, 120);
        var overlay = new ToolbarOverlay("Magic AI", summary, 1, true, "open-chat", new ToolbarAction("dismiss-overlay", "收起"));
        var baseContent = customBaseContent ?? Program.DefaultToolbarContent(config.ToolbarLabel);
        publishToolbar(ToolbarPluginExtractor.BuildLiveContent(baseContent with { Overlay = overlay }));
    }

    private static string CleanOneLine(string text, int max)
    {
        var sb = new StringBuilder(Math.Min(text.Length, max + 1));
        bool lastSpace = false;
        foreach (char ch in text)
        {
            if (char.IsControl(ch) || char.IsWhiteSpace(ch))
            {
                if (!lastSpace && sb.Length > 0) { sb.Append(' '); lastSpace = true; }
                continue;
            }
            sb.Append(ch);
            lastSpace = false;
            if (sb.Length >= max) break;
        }
        string s = sb.ToString().Trim();
        return s.Length == 0 ? "回复已就绪" : s;
    }

    private void AddUserBubble(string text, IReadOnlyList<BitmapSource>? images, int imageCount)
    {
        var stack = new StackPanel();
        if (images is { Count: > 0 })
        {
            var row = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 0, 0, 6) };
            foreach (var bmp in images)
            {
                row.Children.Add(new Border
                {
                    Width = 72,
                    Height = 72,
                    Margin = new Thickness(0, 0, 6, 0),
                    CornerRadius = new CornerRadius(6),
                    ClipToBounds = true,
                    Child = new Image { Source = bmp, Stretch = Stretch.UniformToFill }
                });
            }
            stack.Children.Add(row);
        }
        else if (imageCount > 0)
        {
            stack.Children.Add(new TextBlock { Text = $"[已附带 {imageCount} 张图片]", FontSize = 11, Foreground = Hex("#DBEAFE"), Margin = new Thickness(0, 0, 0, 4) });
        }
        stack.Children.Add(new TextBlock { Text = text, Foreground = Brushes.White, TextWrapping = TextWrapping.Wrap });

        var bubble = new Border
        {
            Background = BgUser,
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(12, 8, 12, 8),
            Margin = new Thickness(64, 4, 0, 6),
            HorizontalAlignment = HorizontalAlignment.Right,
            Child = stack
        };
        chatList.Children.Add(bubble);
        chatScroll.ScrollToEnd();
    }

    private void AddTraceBubble(string trace)
    {
        var bubble = new Border
        {
            Background = BgTrace,
            BorderBrush = BorderSubtle,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(6),
            Padding = new Thickness(8, 4, 8, 4),
            Margin = new Thickness(0, 2, 48, 4),
            HorizontalAlignment = HorizontalAlignment.Left,
            Child = new TextBlock { Text = trace, FontSize = 11, Foreground = FgMuted, TextWrapping = TextWrapping.Wrap }
        };
        chatList.Children.Add(bubble);
        chatScroll.ScrollToEnd();
    }

    private void AddAssistantBubble(string text, ExtractedToolbarPlugin? extracted)
    {
        var stack = new StackPanel();
        stack.Children.Add(new TextBox
        {
            Text = text,
            IsReadOnly = true,
            BorderThickness = new Thickness(0),
            Background = Brushes.Transparent,
            Foreground = FgPrimary,
            TextWrapping = TextWrapping.Wrap,
            Padding = new Thickness(0)
        });

        if (extracted is not null)
        {
            var bar = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 8, 0, 0) };
            var applyBtn = MakeButton("应用到顶栏", true);
            applyBtn.Click += (_, _) =>
            {
                try
                {
                    var live = ToolbarPluginExtractor.BuildLiveContent(extracted.Content);
                    customBaseContent = extracted.Content;
                    publishToolbar(live);
                }
                catch (Exception ex) when (ex is not OutOfMemoryException)
                {
                    MessageBox.Show(this, ex.Message, "应用失败", MessageBoxButton.OK, MessageBoxImage.Warning);
                }
            };

            var exportBtn = MakeButton("导出 .magicplugin", false);
            exportBtn.Margin = new Thickness(8, 0, 0, 0);
            exportBtn.Click += (_, _) =>
            {
                try
                {
                    string json = ToolbarPluginExtractor.BuildLocalMagicPluginJson(extracted.IdSlug, extracted.DisplayName, extracted.Content);
                    var dialog = new SaveFileDialog
                    {
                        Filter = "Magic 插件 (*.magicplugin)|*.magicplugin",
                        DefaultExt = ".magicplugin",
                        FileName = extracted.IdSlug + ".magicplugin"
                    };
                    if (dialog.ShowDialog(this) == true)
                        File.WriteAllText(dialog.FileName, json, new UTF8Encoding(false));
                }
                catch (Exception ex) when (ex is not OutOfMemoryException)
                {
                    MessageBox.Show(this, ex.Message, "导出失败", MessageBoxButton.OK, MessageBoxImage.Warning);
                }
            };

            bar.Children.Add(applyBtn);
            bar.Children.Add(exportBtn);
            stack.Children.Add(bar);
        }

        var bubble = new Border
        {
            Background = BgAi,
            BorderBrush = BorderSubtle,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(12, 8, 12, 8),
            Margin = new Thickness(0, 4, 48, 6),
            HorizontalAlignment = HorizontalAlignment.Left,
            Child = stack
        };
        chatList.Children.Add(bubble);
        chatScroll.ScrollToEnd();
    }

    private static TextBlock MakeLabel(string text) => new()
    {
        Text = text,
        FontSize = 11,
        Foreground = FgMuted,
        Margin = new Thickness(0, 0, 0, 2)
    };

    private static TextBox MakeTextBox(string value, bool multiline = false) => new()
    {
        Text = value,
        AcceptsReturn = multiline,
        TextWrapping = multiline ? TextWrapping.Wrap : TextWrapping.NoWrap,
        VerticalScrollBarVisibility = multiline ? ScrollBarVisibility.Auto : ScrollBarVisibility.Hidden,
        Background = BgInput,
        Foreground = FgPrimary,
        CaretBrush = FgPrimary,
        BorderBrush = BorderSubtle,
        BorderThickness = new Thickness(1),
        Padding = new Thickness(8, 6, 8, 6),
        Margin = new Thickness(0, 0, 0, 8)
    };

    private static Button MakeButton(string text, bool primary) => new()
    {
        Content = text,
        Background = primary ? BgAccent : BgInput,
        Foreground = FgPrimary,
        BorderBrush = primary ? BgAccent : BorderSubtle,
        BorderThickness = new Thickness(1),
        Padding = new Thickness(10, 4, 10, 4),
        Cursor = Cursors.Hand
    };
}
