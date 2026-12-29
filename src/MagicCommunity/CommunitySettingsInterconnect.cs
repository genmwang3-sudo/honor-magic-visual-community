using System.IO;
using System.Net.Http;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace MagicCommunity;

public sealed partial class CommunitySettingsWindow
{
    private CancellationTokenSource? interconnectCheck;
    private InterconnectRelease? interconnectRelease;
    private string interconnectStatus = "尚未检查", interconnectUiError = "";
    private readonly InterconnectSettingsSession interconnect;
    private string? interconnectNameDraft;
    private (string Id, long Revision)? interconnectUnpair;
    private DispatcherTimer? interconnectExpiry;
    private DateTimeOffset? interconnectExpiresAt;
    private bool interconnectClosed;
    private byte[]? interconnectQrBytes;
    private BitmapSource? interconnectQrImage;

    private StackPanel? interconnectPage;
    private Brush? interconnectPageBrush;
    private readonly List<Action<InterconnectSettingsSnapshot>> interconnectBindings = [];
    private UIElement? interconnectRestoreFocus;

    private bool HasInterconnectPage => interconnectPage?.Parent == pane && interconnectPageBrush == surface;

    private void InterconnectChanged()
    {
        if (interconnectUnpair is { } confirm && confirm.Revision != interconnect.Snapshot.Revision) interconnectUnpair = null;
        if (!interconnectClosed && page == "互联" && IsVisible) UpdateInterconnectView();
    }
    private void UpdateInterconnectView()
    {
        if (!HasInterconnectPage || interconnectClosed || page != "互联") return;
        var before = Keyboard.FocusedElement as UIElement;
        bool wasInside = before != null && interconnectPage!.IsAncestorOf(before);
        foreach (var update in interconnectBindings) update(interconnect.Snapshot);
        // WPF may clear keyboard focus when it disables a pending command.
        if (wasInside && before is { IsEnabled: false }) interconnectRestoreFocus = before;
        if (interconnectRestoreFocus is { IsEnabled: true, IsVisible: true } restore)
        {
            interconnectRestoreFocus = null;
            if (IsActive && (Keyboard.FocusedElement is null || Keyboard.FocusedElement == this))
                Keyboard.Focus(restore);
        }
    }
    private void UpdateInterconnectVisibility()
    {
        if (!interconnectClosed && page == "互联" && IsVisible) interconnect.Activate();
        else
        {
            interconnect.Deactivate();
            SetInterconnectExpiry(null);
            interconnectCheck?.Cancel();
            interconnectUnpair = null;
            interconnectRestoreFocus = null;
            // Clear the mounted image, code and cache when the window is hidden, too.
            foreach (var update in interconnectBindings) update(interconnect.Snapshot);
            interconnectQrBytes = null; interconnectQrImage = null;
            if (page != "互联") { interconnectBindings.Clear(); interconnectPage = null; }
        }
    }
    private void DisposeInterconnect()
    {
        interconnectClosed = true; SetInterconnectExpiry(null); interconnectCheck?.Cancel();
        interconnectQrBytes = null; interconnectQrImage = null; interconnectRestoreFocus = null;
        interconnectBindings.Clear(); interconnectPage = null;
        interconnect.Changed -= InterconnectChanged; interconnect.Dispose();
    }

    private void RenderInterconnect()
    {
        interconnectBindings.Clear();
        interconnectPageBrush = surface;
        var body = interconnectPage = new StackPanel();
        pane.Children.Add(body);
        var intro = Text("连接移动设备，管理配对与互联功能。", SettingsType.Body, muted);
        intro.Margin = new(0, 2, 0, 16); body.Children.Add(intro);

        var summary = InterconnectCard("连接状态", "link-2");
        var title = InterconnectLine("", SettingsType.Title);
        title.FontWeight = FontWeights.SemiBold;
        summary.Children.Add(title);
        var status = InterconnectMessageSlot(summary, "settings-interconnect-status", 38);
        var actions = InterconnectActions(2);
        summary.Children.Add(actions);
        var refresh = InterconnectAction("刷新状态", "settings-interconnect-refresh", interconnect.Refresh);
        actions.Children.Add(refresh);
        foreach (var (action,label,id) in new[] {
            (InterconnectSettingsAction.StartService,"开启互联","start"), (InterconnectSettingsAction.StopService,"关闭互联","stop"),
            (InterconnectSettingsAction.OpenPanel,"打开网页面板 ↗","panel") })
            actions.Children.Add(InterconnectCommand(label, "settings-interconnect-" + id, action));
        summary.Children.Add(InterconnectSwitch("仅使用 USB 有线连接", "settings-interconnect-usb-only", InterconnectSettingsAction.UsbOnly, null, true));
        var usbHint = Text("", SettingsType.Caption, muted);
        usbHint.TextWrapping = TextWrapping.Wrap;
        summary.Children.Add(usbHint);
        interconnectBindings.Add(snapshot => SetInterconnectText(usbHint, snapshot.Integration.UsbOnly
            ? "开启互联，用数据线连接手机并打开 USB 网络共享。首次扫码配对，保持手机互联接收。重插后共享网络就绪时自动重连，拔线暂停。网络共享可能使用手机流量。"
            : "默认跟随当前局域网。有线模式需手机开启 USB 网络共享，仅充电或文件传输模式不可用。"));
        var feedback = InterconnectMessageSlot(summary, "settings-interconnect-message", 42);
        AutomationProperties.SetLiveSetting(feedback, AutomationLiveSetting.Polite);
        interconnectBindings.Add(snapshot => {
            string peers = string.Join("、", snapshot.Devices.Where(d => d.Connected).Take(2).Select(d => d.Name));
            string label = interconnect.ActiveAction switch {
                InterconnectSettingsAction.StartService => "正在开启互联",
                InterconnectSettingsAction.Connect => "正在连接",
                InterconnectSettingsAction.Disconnect => "正在断开连接",
                InterconnectSettingsAction.StopService => "正在关闭互联",
                _ when snapshot.Available && peers.Length > 0 => "已连接 · " + peers,
                _ => "未连接"
            };
            SetInterconnectText(title, label); SetInterconnectText(status, snapshot.Status);
            SetInterconnectText(feedback, interconnectUiError.Length > 0 ? interconnectUiError : interconnect.Message);
            refresh.IsEnabled = !interconnect.Busy;
        });
        body.Children.Add(InterconnectBox(summary));
        var devicesHeading = new DockPanel();
        var hiShare = InterconnectAction("华为分享…", "settings-interconnect-hishare", OpenHiShare, !gallery && !controller.Store.ReadOnly);
        DockPanel.SetDock(hiShare, Dock.Right); devicesHeading.Children.Add(hiShare);
        InterconnectHeading(devicesHeading, "设备与配对", "smartphone"); body.Children.Add(devicesHeading);
        var devices = new InterconnectSettingsColumns();
        devices.Children.Add(InterconnectBox(InterconnectLocal())); devices.Children.Add(InterconnectBox(InterconnectPair()));
        body.Children.Add(devices); body.Children.Add(InterconnectBox(InterconnectDevices()));
        InterconnectHeading(body, "系统集成与启动", "settings");
        var integration = new InterconnectSettingsColumns();
        var context = InterconnectCard("右键菜单", "mouse");
        context.Children.Add(Text("在社区版右键菜单中显示互联入口。", SettingsType.Caption, muted));
        context.Children.Add(InterconnectSwitch("注册互联右键入口", "settings-interconnect-context-menu", InterconnectSettingsAction.ContextMenu,null,true));
        context.Children.Add(InterconnectSwitch("Windows 右键入口", "settings-interconnect-windows-menu", InterconnectSettingsAction.WindowsMenu,null,true));
        var shellHint=Text("",SettingsType.Caption,muted);
        context.Children.Add(shellHint);
        interconnectBindings.Add(s=>SetInterconnectText(shellHint,s.Integration.WindowsMessage ??
            (s.Actions.Contains(InterconnectSettingsAction.WindowsMenu) ?
                (OperatingSystem.IsWindowsVersionAtLeast(10,0,22000)
                    ? "文件右键发送，空白处打开设置。若未显示互联，请查看“应用扩展”或“显示更多选项”。"
                    : "文件右键可发送到设备，空白处可打开互联设置。") :
                "请在安装版开启互联并注册社区版右键入口。")));
        integration.Children.Add(InterconnectBox(context));
        var startup = InterconnectCard("服务自启", "power");
        startup.Children.Add(Text("启动社区版时自动开启互联服务。", SettingsType.Caption, muted));
        startup.Children.Add(InterconnectSwitch("互联服务自动启动", "settings-interconnect-auto-start", InterconnectSettingsAction.AutoStart));
        integration.Children.Add(InterconnectBox(startup)); body.Children.Add(integration);

        InterconnectHeading(body, "启用的功能", "layout-grid");
        var features = new InterconnectSettingsColumns();
        AutomationProperties.SetAutomationId(features, "settings-interconnect-features");
        // The service contract keeps input and cast distinct. Clipboard belongs
        // to an individual pairing, never to the global feature flags.
        void AddFeatureSwitch(StackPanel card, string id, string title, bool labeled = false)
        {
            card.Children.Add(InterconnectSwitch(title, "settings-interconnect-feature-" + id, InterconnectSettingsAction.Feature, id, labeled));
            var reason = InterconnectMessageSlot(card, "settings-interconnect-reason-" + id, 32);
            interconnectBindings.Add(s => SetInterconnectText(reason, s.Features.FirstOrDefault(f => f.Id == id)?.Reason ?? ""));
        }
        foreach (var feature in InterconnectSettingsContract.Features)
        {
            if (feature.Id == "km-share") continue;
            bool cast = feature.Id == "screen-cast";
            if (cast) features.Children.Add(InterconnectBox(InterconnectDevices(clipboard: true)));
            var card = InterconnectCard(feature.Title, feature.Icon);
            card.Children.Add(Text(cast ? "仅查看画面时，可保持键鼠共享关闭" : feature.Description, SettingsType.Caption, muted));
            AddFeatureSwitch(card, feature.Id, cast ? "显示手机画面" : feature.Title, cast);
            if (cast)
            {
                AutomationProperties.SetAutomationId(card, "settings-interconnect-cast-card");
                AddFeatureSwitch(card, "km-share", "键鼠共享", true);
            }
            features.Children.Add(InterconnectBox(card));
        }
        body.Children.Add(features); InterconnectHeading(body, "客户端与版本更新", "smartphone");
        var clients = new InterconnectSettingsColumns();
        var android = InterconnectCard("互联 Android 版", "smartphone");
        var version = InterconnectLine("", SettingsType.Caption, muted);
        version.Margin = new(0, 0, 0, 9); android.Children.Add(version);
        android.Children.Add(InterconnectCommand("从本机下载 APK", "settings-interconnect-android-download", InterconnectSettingsAction.OpenPanel, "android-download"));
        var check = InterconnectAction("检查更新", "settings-interconnect-check", CheckInterconnect);
        android.Children.Add(check);
        interconnectBindings.Add(_ => { SetInterconnectText(version, interconnectStatus); check.IsEnabled = interconnectCheck is null; });
        android.Children.Add(InterconnectAction("GitHub 发布页 ↗", "settings-interconnect-releases", () =>
        { Open((interconnectRelease?.Page ?? GitHubInterconnectUpdates.ReleasesPage).AbsoluteUri); return Task.CompletedTask; }));
        clients.Children.Add(InterconnectBox(android));
        var harmony = InterconnectCard("互联 HarmonyOS 版", "smartphone"); harmony.Children.Add(Text("发布渠道尚未提供", SettingsType.Caption, muted));
        var noChannel = InterconnectAction("检查更新", "settings-interconnect-harmony-check", () => Task.CompletedTask, false);
        noChannel.ToolTip = "暂无已确认的 HarmonyOS 发布渠道"; harmony.Children.Add(noChannel); clients.Children.Add(InterconnectBox(harmony)); body.Children.Add(clients);
        UpdateInterconnectView();
    }
    private StackPanel InterconnectLocal()
    {
        var card = InterconnectCard("我的设备信息", "monitor");
        var caption = Text("设备名称", SettingsType.Caption, muted); caption.Margin = new(0, 6, 0, 4);
        card.Children.Add(caption);
        var field = new Grid { Height = 32 };
        var name = InterconnectLine("", SettingsType.Body);
        var edit = new TextBox { MaxLength = 64, Padding = new(7, 3, 7, 3), VerticalContentAlignment = VerticalAlignment.Center };
        AutomationProperties.SetName(edit, "互联设备名称"); AutomationProperties.SetAutomationId(edit, "settings-interconnect-name-input");
        edit.TextChanged += (_, _) => { if (interconnectNameDraft != null) interconnectNameDraft = edit.Text; };
        field.Children.Add(name); field.Children.Add(edit); card.Children.Add(field);
        var buttons = new Grid { Height = 39 };
        var start = InterconnectAction("编辑名称", "settings-interconnect-name-edit", () => {
            interconnectNameDraft = interconnect.Snapshot.Local.Name;
            edit.Text = interconnectNameDraft; UpdateInterconnectView(); edit.Focus(); edit.SelectAll(); return Task.CompletedTask;
        });
        var editing = InterconnectActions(2);
        var save = InterconnectAction("保存名称", "settings-interconnect-name-save", async () => {
            string value = interconnectNameDraft?.Trim() ?? "";
            if (value.Length is 0 or > 64 || value.Any(char.IsControl))
            { interconnectUiError = "设备名称需为 1–64 个字符，且不能包含控制字符。"; return; }
            await interconnect.Execute(new(InterconnectSettingsAction.Rename, interconnect.Snapshot.Revision, Value: value));
            if (interconnect.Snapshot.Local.Name == value) interconnectNameDraft = null;
        });
        editing.Children.Add(save);
        editing.Children.Add(InterconnectAction("取消", "settings-interconnect-name-cancel", () =>
        { interconnectNameDraft = null; return Task.CompletedTask; }));
        buttons.Children.Add(start); buttons.Children.Add(editing); card.Children.Add(buttons);
        var id = InterconnectDetail(card, "设备标识"); var address = InterconnectDetail(card, "连接地址"); var os = InterconnectDetail(card, "系统环境");
        interconnectBindings.Add(s => {
            bool draft = interconnectNameDraft != null;
            if (draft && edit.Text != interconnectNameDraft) edit.Text = interconnectNameDraft!;
            SetInterconnectText(name, s.Local.Name);
            name.Visibility = start.Visibility = draft ? Visibility.Collapsed : Visibility.Visible;
            edit.Visibility = editing.Visibility = draft ? Visibility.Visible : Visibility.Collapsed;
            start.IsEnabled = save.IsEnabled = InterconnectCan(s, InterconnectSettingsAction.Rename);
            SetInterconnectText(id, s.Local.Id ?? "尚未生成"); SetInterconnectText(address, s.Local.Address ?? "服务可用后显示");
            SetInterconnectText(os, s.Local.Environment);
        });
        return card;
    }

    private StackPanel InterconnectPair()
    {
        var card = InterconnectCard("扫码配对", "scan-line");
        var placeholder = Text("", SettingsType.Caption, muted); placeholder.TextAlignment = TextAlignment.Center;
        var image = new Image { Margin = new(6), Stretch = Stretch.Uniform };
        RenderOptions.SetBitmapScalingMode(image, BitmapScalingMode.NearestNeighbor);
        var qr = new NativeContourBorder { Width = 164, Height = 164, CornerRadius = new(8), Background = divider,
            HorizontalAlignment = HorizontalAlignment.Left, Margin = new(0, 2, 0, 10), Child = placeholder };
        AutomationProperties.SetName(qr, "互联配对二维码"); AutomationProperties.SetAutomationId(qr, "settings-interconnect-pairing-qr");
        card.Children.Add(qr);
        var code = InterconnectLine("", SettingsType.Body); card.Children.Add(code);
        var hint = InterconnectLine("", SettingsType.Caption, muted); hint.Margin = new(0, 5, 0, 8); card.Children.Add(hint);
        card.Children.Add(InterconnectCommand("刷新配对信息", "settings-interconnect-pairing-refresh", InterconnectSettingsAction.RefreshPairing));
        interconnectBindings.Add(s => {
            var pair = s.Available && s.Pairing is { } p && p.ExpiresAt > DateTimeOffset.UtcNow && IsVisible && page == "互联" ? p : null;
            if (pair?.QrPng is not { } bytes) { interconnectQrBytes = null; interconnectQrImage = null; }
            else if (interconnectQrBytes is null || !bytes.AsSpan().SequenceEqual(interconnectQrBytes))
            { interconnectQrBytes = bytes; interconnectQrImage = DecodeInterconnectQr(bytes); }
            image.Source = interconnectQrImage;
            SetInterconnectText(placeholder, pair is null ? "暂无配对二维码" : "二维码不可用\n可使用备用码");
            UIElement child = image.Source is null ? placeholder : image;
            if (!ReferenceEquals(qr.Child, child)) qr.Child = child;
            SetInterconnectText(code, pair is null ? "尚无配对信息" : pair.Code.StartsWith("指纹 ", StringComparison.Ordinal) ? pair.Code : "备用配对码：" + pair.Code);
            SetInterconnectText(hint, pair is null ? "互联服务可用后，使用移动客户端扫码。" : "有效期至 " + pair.ExpiresAt.ToLocalTime().ToString("HH:mm:ss"));
            SetInterconnectExpiry(pair?.ExpiresAt);
        });
        return card;
    }
    private void SetInterconnectExpiry(DateTimeOffset? expiry)
    {
        if (interconnectExpiresAt == expiry) return;
        interconnectExpiresAt = expiry; interconnectExpiry?.Stop();
        if (expiry is null) return;
        if (interconnectExpiry is null) {
            interconnectExpiry = new DispatcherTimer(DispatcherPriority.Background, Dispatcher);
            interconnectExpiry.Tick += (_, _) => { SetInterconnectExpiry(null); UpdateInterconnectView(); };
        }
        interconnectExpiry.Interval = TimeSpan.FromMilliseconds(Math.Clamp((expiry.Value - DateTimeOffset.UtcNow).TotalMilliseconds, 1, int.MaxValue));
        interconnectExpiry.Start();
    }
    private static BitmapSource? DecodeInterconnectQr(byte[] png)
    {
        try
        {
            // Only a bounded PNG from the host; no URL fetch or placeholder QR.
            if (png.Length is < 24 or > 262144 || !png.AsSpan(0, 8).SequenceEqual(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 })) return null;
            uint width = System.Buffers.Binary.BinaryPrimitives.ReadUInt32BigEndian(png.AsSpan(16, 4));
            uint height = System.Buffers.Binary.BinaryPrimitives.ReadUInt32BigEndian(png.AsSpan(20, 4)); if (width is 0 or > 1024 || height is 0 or > 1024) return null;
            using var stream = new MemoryStream(png, false);
            var frame = new PngBitmapDecoder(stream, BitmapCreateOptions.None, BitmapCacheOption.OnLoad).Frames[0]; frame.Freeze(); return frame;
        }
        catch (Exception error) when (error is not OutOfMemoryException) { return null; }
    }
    private StackPanel InterconnectDevices(bool clipboard = false)
    {
        var card = clipboard ? InterconnectCard("剪贴板同步", "clipboard-paste") : InterconnectCard("已配对设备", "smartphone");
        var heading = ((StackPanel)card.Children[0]).Children.OfType<TextBlock>().Single();
        if (clipboard)
        {
            AutomationProperties.SetAutomationId(card, "settings-interconnect-clipboard-card");
            card.Children.Add(Text("双向同步新复制的纯文本，手机端也需要开启", SettingsType.Caption, muted));
        }
        var content = new Grid();
        var empty = Text(clipboard ? "配对手机后可按设备开启" : "尚无已配对设备", SettingsType.Body, muted);
        empty.VerticalAlignment = VerticalAlignment.Top;
        if (clipboard) empty.Margin = new(0, 10, 0, 0);
        var list = new StackPanel();
        var scroll = new ScrollViewer { Content = list, VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled };
        ForwardInterconnectWheelAtEdge(scroll);
        content.Height = clipboard ? 92 : 117; content.Children.Add(empty); content.Children.Add(scroll); card.Children.Add(content);
        var rows = new Dictionary<string, (FrameworkElement View, Action<InterconnectPairedDevice> Update)>(StringComparer.Ordinal);
        interconnectBindings.Add(s => {
            if (!clipboard) SetInterconnectText(heading, "已配对设备 · " + s.Devices.Length);
            empty.Visibility = s.Devices.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
            scroll.Visibility = s.Devices.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
            foreach (string removed in rows.Keys.Where(id => !s.Devices.Any(d => d.Id == id)).ToArray())
            { list.Children.Remove(rows[removed].View); rows.Remove(removed); }
            for (int i = 0; i < s.Devices.Length; ++i) {
                var device = s.Devices[i];
                if (!rows.TryGetValue(device.Id, out var row)) rows[device.Id] = row =
                    clipboard ? InterconnectClipboardRow(device.Id) : InterconnectDeviceRow(device.Id);
                if (i >= list.Children.Count || list.Children[i] != row.View)
                { list.Children.Remove(row.View); list.Children.Insert(i, row.View); }
                row.Update(device);
            }
        });
        return card;
    }
    private (FrameworkElement View, Action<InterconnectPairedDevice> Update) InterconnectClipboardRow(string id)
    {
        var card = new StackPanel { Margin = new(0, 0, 0, 6) };
        var (row, name, toggle) = InterconnectSwitchRow("剪贴板同步", "settings-interconnect-device-clipboard-" + id);
        card.Children.Add(row);
        var status = InterconnectLine("", SettingsType.Caption, muted);
        status.Margin = new(0, 5, 0, 0);
        card.Children.Add(status);
        toggle.Click += async (_, _) =>
        {
            var snapshot = interconnect.Snapshot;
            var peer = snapshot.Devices.FirstOrDefault(d => d.Id == id);
            toggle.IsChecked = peer?.ClipboardEnabled == true;
            if (peer is null || interconnect.Busy) return;
            var request = new InterconnectSettingsRequest(InterconnectSettingsAction.Clipboard, snapshot.Revision, id, Enabled: !peer.ClipboardEnabled);
            if (!InterconnectSettingsContract.Allows(snapshot, request)) return;
            if (!peer.ClipboardEnabled && MessageBox.Show(this,
                "允许与「" + peer.Name + "」同步之后新复制的纯文本？手机也需单独开启。\n\n仅对信任的设备开启。未标记的密码、验证码也可能同步。",
                "配对剪贴板", MessageBoxButton.YesNo, MessageBoxImage.Question, MessageBoxResult.No) != MessageBoxResult.Yes) return;
            await interconnect.Execute(request);
        };
        void Update(InterconnectPairedDevice device)
        {
            var s = interconnect.Snapshot;
            string hint = !s.Available ? "服务未连接" : !device.Connected ? (device.ClipboardEnabled ? "手机离线，可关闭同步" : "连接手机后可开启") :
                !device.ClipboardCapable ? "请更新手机互联 App" :
                device.ClipboardEnabled ? (device.ClipboardPhone ? "已允许双向同步" : "等待手机开启同步") :
                device.ClipboardPhone ? "手机已开启，等待电脑开启" : "已关闭";
            SetInterconnectText(name, device.Name);
            SetInterconnectText(status, hint);
            toggle.IsChecked = device.ClipboardEnabled;
            toggle.IsEnabled = !interconnect.Busy && InterconnectSettingsContract.Allows(s,
                new(InterconnectSettingsAction.Clipboard, s.Revision, id, Enabled: !device.ClipboardEnabled));
            toggle.ToolTip = hint;
            AutomationProperties.SetName(toggle, device.Name + " · 剪贴板同步");
            AutomationProperties.SetHelpText(toggle, hint);
        }
        return (card, Update);
    }
    private (FrameworkElement View, Action<InterconnectPairedDevice> Update) InterconnectDeviceRow(string id)
    {
        var row = new StackPanel { Margin = new(0, 3, 0, 7) };
        var name = InterconnectLine("", SettingsType.Body); row.Children.Add(name);
        var metadata = InterconnectLine("", SettingsType.Caption, muted); metadata.Margin = new(0, 4, 0, 3); row.Children.Add(metadata);
        var slot = new Grid(); row.Children.Add(slot);
        var main = InterconnectActions(2); slot.Children.Add(main);
        var connect = InterconnectAction("连接", "settings-interconnect-device-connection-" + id, () => {
            var s = interconnect.Snapshot; var device = s.Devices.FirstOrDefault(d => d.Id == id);
            return device is null ? Task.CompletedTask : interconnect.Execute(new(
                device.Connected ? InterconnectSettingsAction.Disconnect : InterconnectSettingsAction.Connect, s.Revision, id));
        });
        var unpair = InterconnectAction("取消配对", "settings-interconnect-device-unpair-" + id, () =>
        { interconnectUnpair = (id, interconnect.Snapshot.Revision); return Task.CompletedTask; });
        connect.HorizontalAlignment = unpair.HorizontalAlignment = HorizontalAlignment.Stretch;
        main.Children.Add(connect); main.Children.Add(unpair);
        UniformGrid? confirmRow = null;
        void Update(InterconnectPairedDevice device)
        {
            var s = interconnect.Snapshot;
            bool confirm = interconnectUnpair == (id, s.Revision);
            SetInterconnectText(name, device.Name);
            string action = device.Connected ? "断开连接" : "连接";
            connect.Content = action; AutomationProperties.SetName(connect, action);
            connect.IsEnabled = InterconnectCan(s, device.Connected ? InterconnectSettingsAction.Disconnect : InterconnectSettingsAction.Connect);
            unpair.IsEnabled = InterconnectCan(s, InterconnectSettingsAction.Unpair);
            SetInterconnectText(metadata, confirm ? "确认取消配对？再次连接时需要重新配对。" :
                device.Platform + " · " + (device.Connected ? "已连接" : "未连接") + (device.Status.Length > 0 ? " · " + device.Status : ""));
            main.Visibility = confirm ? Visibility.Hidden : Visibility.Visible;
            if (confirm && confirmRow is null)
            {
                long revision = s.Revision;
                confirmRow = InterconnectActions(2);
                confirmRow.Children.Add(InterconnectAction("确认取消配对", "settings-interconnect-unpair-confirm", async () => {
                    if (interconnectUnpair != (id,revision)) return;
                    await interconnect.Execute(new(InterconnectSettingsAction.Unpair, revision, id)); interconnectUnpair = null;
                }));
                confirmRow.Children.Add(InterconnectAction("保留配对", "settings-interconnect-unpair-cancel", () =>
                { interconnectUnpair = null; return Task.CompletedTask; }));
                slot.Children.Add(confirmRow);
            }
            else if (!confirm && confirmRow != null) { slot.Children.Remove(confirmRow); confirmRow = null; }
            if (confirmRow != null) confirmRow.IsEnabled = !interconnect.Busy;
        }
        return (row, Update);
    }

    private bool InterconnectCan(InterconnectSettingsSnapshot snapshot, InterconnectSettingsAction action) =>
        snapshot.Available && snapshot.Actions.Contains(action) && !interconnect.Busy;
    private Button InterconnectCommand(string label, string id, InterconnectSettingsAction action, string? value = null)
    {
        var button = InterconnectAction(label, id, () => interconnect.Execute(new(action, interconnect.Snapshot.Revision, Value: value)));
        interconnectBindings.Add(s => button.IsEnabled = InterconnectCan(s, action));
        return button;
    }
    private (Grid Row, TextBlock Label, ToggleButton Toggle) InterconnectSwitchRow(string name, string id)
    {
        var row = new Grid { Margin = new(0, 10, 0, 0) };
        row.ColumnDefinitions.Add(new() { Width = new(1, GridUnitType.Star) }); row.ColumnDefinitions.Add(new() { Width = GridLength.Auto });
        var label = InterconnectLine("", SettingsType.Caption, muted); row.Children.Add(label);
        var toggle = NativeSettingsMotion.Toggle(false, muted, () => MotionAllowed);
        AutomationProperties.SetName(toggle, name); AutomationProperties.SetAutomationId(toggle, id); Grid.SetColumn(toggle, 1); row.Children.Add(toggle);
        return (row, label, toggle);
    }
    private FrameworkElement InterconnectSwitch(string name, string id, InterconnectSettingsAction action, string? feature = null, bool labeled = false)
    {
        var (row, label, toggle) = InterconnectSwitchRow(name, id);
        bool confirmed = false;
        interconnectBindings.Add(s => {
            var state = feature is null ? null : s.Features.FirstOrDefault(f => f.Id == feature);
            confirmed = action switch { InterconnectSettingsAction.WindowsMenu => s.Integration.WindowsMenu, InterconnectSettingsAction.ContextMenu => s.Integration.ContextMenu, InterconnectSettingsAction.AutoStart => s.Integration.AutoStart, InterconnectSettingsAction.UsbOnly => s.Integration.UsbOnly, _ => state?.Enabled == true };
            bool available = s.Available && s.Actions.Contains(action) && (feature is null || state?.Available == true);
            if(action==InterconnectSettingsAction.WindowsMenu)available &= confirmed||s.Integration.ContextMenu;
            if (toggle.IsChecked != confirmed) toggle.IsChecked = confirmed;
            toggle.IsEnabled = available && !interconnect.Busy;
            toggle.ToolTip = available ? name : "互联服务确认可用后才能设置";
            string status = available ? (confirmed ? "已启用" : "已关闭") : s.Available ? "此功能暂不可用" : "服务未连接";
            if(action==InterconnectSettingsAction.WindowsMenu&&confirmed&&s.Integration.WindowsMessage!=null)status="已暂停";
            SetInterconnectText(label, labeled ? name + " · " + status : status);
        });
        toggle.Click += async (_, _) => {
            bool selected = toggle.IsChecked == true; toggle.IsChecked = confirmed;
            await interconnect.Execute(new(action, interconnect.Snapshot.Revision, Value: feature, Enabled: selected));
        };
        return row;
    }
    private void InterconnectHeading(Panel parent, string title, string icon)
    { var heading = CommunitySettingsPresentation.Heading(title, icon, ink, false); heading.Margin = new(0, 8, 0, 10); parent.Children.Add(heading); }
    private StackPanel InterconnectCard(string title, string icon)
    { var card = new StackPanel(); InterconnectHeading(card, title, icon); return card; }
    private Border InterconnectBox(UIElement content) => new NativeContourBorder()
    { Background = surface, BorderBrush = divider, BorderThickness = new(1), CornerRadius = new(8), Padding = new(14), Margin = new(0, 0, 0, 12), Child = content };
    private static UniformGrid InterconnectActions(int columns) => new() { Columns = columns };
    private TextBlock InterconnectLine(string value, double size, Brush? color = null)
    {
        var text = Text(value, size, color); text.TextWrapping = TextWrapping.NoWrap; text.TextTrimming = TextTrimming.CharacterEllipsis;
        return text;
    }
    private static void SetInterconnectText(TextBlock text, string value)
    {
        if (text.Text == value) return;
        text.Text = value; text.ToolTip = value.Length == 0 ? null : value;
    }
    private TextBlock InterconnectMessageSlot(Panel parent, string id, double height)
    {
        var text = Text("", SettingsType.Body, muted); text.VerticalAlignment = VerticalAlignment.Top;
        AutomationProperties.SetAutomationId(text, id);
        var scroll = new ScrollViewer { Height = height, Content = text, Margin = new(0, 5, 0, 0),
            HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
        scroll.ScrollChanged += (_,_) => scroll.Focusable = scroll.ScrollableHeight > 0;
        scroll.Focusable = false; ForwardInterconnectWheelAtEdge(scroll); parent.Children.Add(scroll); return text;
    }
    private static void ForwardInterconnectWheelAtEdge(ScrollViewer view)
    {
        view.PreviewMouseWheel += (_, e) => {
            if (e.Delta == 0 || (e.Delta > 0 ? view.VerticalOffset > 0 : view.VerticalOffset < view.ScrollableHeight)) return;
            if (VisualTreeHelper.GetParent(view) is not UIElement parent) return;
            e.Handled = true;
            parent.RaiseEvent(new MouseWheelEventArgs(e.MouseDevice, e.Timestamp, e.Delta) { RoutedEvent = Mouse.MouseWheelEvent });
        };
    }
    private TextBlock InterconnectDetail(StackPanel card, string title)
    {
        var caption = Text(title, SettingsType.Caption, muted); caption.Margin = new(0, 6, 0, 4); card.Children.Add(caption);
        var body = InterconnectLine("", SettingsType.Body); body.Margin = new(0, 0, 0, 5); card.Children.Add(body); return body;
    }
    private Button InterconnectAction(string label, string id, Func<Task> action, bool enabled = true)
    {
        var button = new Button { Content = label, MinHeight = 30, Padding = new(9, 5, 9, 5), Margin = new(0, 3, 6, 3), Template = flatButton,
            Background = divider, Foreground = ink, BorderThickness = new(0), HorizontalAlignment = HorizontalAlignment.Left, IsEnabled = enabled, FontSize = SettingsType.Body };
        if (id == "settings-interconnect-check")
        { button.SetResourceReference(Control.BackgroundProperty, NativeWpfTheme.AccentKey(dark)); button.Foreground = Brushes.White; }
        AutomationProperties.SetName(button, label); AutomationProperties.SetAutomationId(button, id);
        bool executing = false;
        button.Click += async (_, _) => {
            if (executing || !button.IsEnabled || interconnectClosed) return;
            executing = true; interconnectUiError = "";
            try { await action(); }
            catch (Exception error) when (error is not OutOfMemoryException) { interconnectUiError = "暂时无法完成操作，请稍后重试。"; }
            finally { executing = false; UpdateInterconnectView(); }
        };
        return button;
    }
    private async Task CheckInterconnect()
    {
        if (interconnectCheck is not null) return;
        using var request = new CancellationTokenSource(); interconnectCheck = request; interconnectStatus = "正在检查更新…"; UpdateInterconnectView();
        try
        {
            var release = await GitHubInterconnectUpdates.Check(request.Token); if (request.IsCancellationRequested || interconnectClosed) return;
            interconnectRelease = release;
            interconnectStatus = release is not null ? release.Version + (release.Prerelease ? " · 预发布" : "") : "暂无已发布的版本";
        }
        catch (OperationCanceledException) when (request.IsCancellationRequested) { interconnectStatus = "检查已取消"; }
        catch (HttpRequestException) { interconnectStatus = "暂时无法检查，请稍后重试。"; }
        finally { interconnectCheck = null; if (!interconnectClosed && IsVisible && page == "互联") UpdateInterconnectView(); }
    }
}
