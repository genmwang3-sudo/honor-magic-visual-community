using System.IO;
using System.Reflection;
using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace MagicCommunity;

// Invoked only by tools/review/interconnect-settings on its unswitched desktop.
internal static class InterconnectSettingsTests
{
    internal static void Run(string fixture, Action<string, bool> check)
    {
        Directory.CreateDirectory(fixture);
        var previous = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());
        try
        {
            Contracts(check); Sessions(check); Windows(fixture, check);
            // Preserve the real Android update source tests, using the existing
            // in-memory HTTP handler. No external network is needed here.
            typeof(CommunityUpdateTests).GetMethod("CheckInterconnect", BindingFlags.Static | BindingFlags.NonPublic)!
                .Invoke(null, [new Action<bool, string>((pass, name) => check("Android regression: " + name, pass))]);
        }
        finally { SynchronizationContext.SetSynchronizationContext(previous); }
    }
    private static InterconnectSettingsSnapshot Ready(long revision = 10) => new(revision, true, "测试服务快照 · 仅私有桌面", new(
        "测试电脑 · 名称可编辑", "owned-device", "127.0.0.1 · 仅夹具地址", "Windows · 测试快照"),
        [new("owned-phone", "测试移动设备", "Android", false, "等待连接")], null, new(false, false),
        InterconnectSettingsContract.Features.Select(f => new InterconnectFeatureState(f.Id, false, true)).ToArray(), Enum.GetValues<InterconnectSettingsAction>());

    private static void Contracts(Action<string, bool> check)
    {
        var ready = Ready();
        var absent = UnavailableInterconnectSettingsBackend.Snapshot;
        check("absent service has no fabricated address, id, QR, devices or abilities", !absent.Available && absent.Local.Id is null &&
            absent.Local.Address is null && absent.Pairing is null && absent.Devices.Length == 0 && absent.Actions.Length == 0 && absent.Features.Length == 0);
        check("default local name is the actual machine name", absent.Local.Name == Environment.MachineName);
        foreach (var action in Enum.GetValues<InterconnectSettingsAction>())
            check("unavailable backend rejects " + action, !InterconnectSettingsContract.Allows(absent, new(action, 0, "owned-phone", "file-transfer", true)));
        var clipboard=ready with { Devices=[ready.Devices[0] with {Connected=true,ClipboardCapable=true}] };
        var allow=new InterconnectSettingsRequest(InterconnectSettingsAction.Clipboard,10,"owned-phone",Enabled:true);
        check("clipboard requires two explicit device and capability fields", InterconnectSettingsContract.Allows(clipboard,allow) &&
            !InterconnectSettingsContract.Allows(ready,allow) && !InterconnectSettingsContract.Allows(clipboard,allow with { DeviceId="other" }) &&
            !InterconnectSettingsContract.Allows(clipboard,allow with { Enabled=null }) && !InterconnectSettingsContract.Allows(clipboard,allow with { ExpectedRevision=9 }));
        check("offline previously opted device can revoke clipboard",InterconnectSettingsContract.Allows(
            ready with { Devices=[ready.Devices[0] with { ClipboardEnabled=true }] },allow with { Enabled=false }));
        check("valid rename accepted", InterconnectSettingsContract.Allows(ready, new(InterconnectSettingsAction.Rename, 10, Value: "新名称")));
        foreach (string name in new[] { "", " ", " name", "name ", "bad\nname", new string('a', 65) })
            check("invalid name rejected " + JsonSerializer.Serialize(name), !InterconnectSettingsContract.Allows(ready, new(InterconnectSettingsAction.Rename, 10, Value: name)));
        check("stale revision rejected", !InterconnectSettingsContract.Allows(ready, new(InterconnectSettingsAction.Connect, 9, "owned-phone")));
        check("foreign device rejected", !InterconnectSettingsContract.Allows(ready, new(InterconnectSettingsAction.Unpair, 10, "foreign")));
        check("already disconnected device cannot disconnect", !InterconnectSettingsContract.Allows(ready, new(InterconnectSettingsAction.Disconnect, 10, "owned-phone")));
        check("paired offline device can connect", InterconnectSettingsContract.Allows(ready, new(InterconnectSettingsAction.Connect, 10, "owned-phone")));
        check("unknown feature rejected", !InterconnectSettingsContract.Allows(ready, new(InterconnectSettingsAction.Feature, 10, Value: "foreign", Enabled: true)));
        check("feature requires explicit boolean", !InterconnectSettingsContract.Allows(ready, new(InterconnectSettingsAction.Feature, 10, Value: "file-transfer")));
        check("feature availability enforced", !InterconnectSettingsContract.Allows(ready with { Features = [new("file-transfer", false, false)] },
            new(InterconnectSettingsAction.Feature, 10, Value: "file-transfer", Enabled: true)));
        check("USB selection requires explicit opt-in", !ready.Integration.UsbOnly &&
            !InterconnectSettingsContract.Allows(ready, new(InterconnectSettingsAction.UsbOnly, 10)) &&
            InterconnectSettingsContract.Allows(ready, new(InterconnectSettingsAction.UsbOnly, 10, Enabled: true)));
        check("integration boolean required", !InterconnectSettingsContract.Allows(ready, new(InterconnectSettingsAction.ContextMenu, 10)));
        check("host action whitelist enforced", !InterconnectSettingsContract.Allows(ready with { Actions = [] }, new(InterconnectSettingsAction.Unpair, 10, "owned-phone")));
        foreach (var (name, invalid) in new (string, InterconnectSettingsSnapshot)[]
        {
            ("duplicate device identity", ready with { Devices = [ready.Devices[0], ready.Devices[0]] }),
            ("empty device identity", ready with { Devices = [ready.Devices[0] with { Id = "" }] }),
            ("device count bound", ready with { Devices = Enumerable.Range(0, 65).Select(i => ready.Devices[0] with { Id = i.ToString() }).ToArray() }),
            ("unknown feature snapshot", ready with { Features = [new("unknown", true, true)] }),
            ("duplicate feature snapshot", ready with { Features = [ready.Features[0], ready.Features[0]] }),
            ("unknown action snapshot", ready with { Actions = [(InterconnectSettingsAction)999] }),
            ("oversized status", ready with { Status = new string('a', 257) }),
            ("negative revision", ready with { Revision = -1 }),
            ("oversized QR", ready with { Pairing = new("owned", new byte[262145], DateTimeOffset.UtcNow) })
        })
        {
            bool rejected = false;
            try { InterconnectSettingsContract.Validate(invalid); } catch (InvalidDataException) { rejected = true; }
            check("reject " + name, rejected);
        }
        var frozen = InterconnectSettingsContract.Validate(ready);
        ready.Devices[0] = ready.Devices[0] with { Id = "mutated" };
        check("snapshot owns device collection", frozen.Devices[0].Id == "owned-phone");
    }
    private static void Sessions(Action<string, bool> check)
    {
        var backend = new Backend();
        using var session = new InterconnectSettingsSession(backend, Dispatcher.CurrentDispatcher);
        check("no service work before activation", backend.Reads == 0 && backend.Subscribers == 0);
        session.Activate(); Until(() => !session.Busy);
        check("visible page subscribes once and reads once", backend.Reads == 1 && backend.Subscribers == 1 && session.Snapshot.Revision == 10);
        session.Activate(); check("activation is idempotent", backend.Reads == 1 && backend.Subscribers == 1);
        int reads = backend.Reads;
        Task.Run(() => { for (int i = 0; i < 1000; ++i) backend.Raise(); }).GetAwaiter().GetResult(); Pump();
        check("background events coalesce without polling", backend.Reads == reads + 1);
        Pump(); check("idle causes no repeated reads", backend.Reads == reads + 1);
        int operations = backend.Requests.Count;
        Wait(session.Execute(new(InterconnectSettingsAction.Connect, 9, "owned-phone")));
        Wait(session.Execute(new(InterconnectSettingsAction.Connect, 10, "foreign")));
        check("stale and foreign requests never reach backend", backend.Requests.Count == operations);
        backend.Apply = (r, _) => Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Applied, "incorrect success"));
        Wait(session.Execute(new(InterconnectSettingsAction.ContextMenu, 10, Enabled: true)));
        check("success without confirmed snapshot cannot flip integration", !session.Snapshot.Integration.ContextMenu && !session.Message.Contains("incorrect success"));
        backend.Apply = (r, _) => Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Applied, "stale success", Ready(r.ExpectedRevision)));
        Wait(session.Execute(new(InterconnectSettingsAction.ContextMenu, 10, Enabled: true)));
        check("success at unchanged revision is rejected", session.Snapshot.Revision == 10 && !session.Message.Contains("stale success"));
        backend.Apply = (_, _) => Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Pending, "等待主机处理"));
        Wait(session.Execute(new(InterconnectSettingsAction.AutoStart, 10, Enabled: true)));
        check("pending remains explicit and does not optimistically change", !session.Snapshot.Integration.AutoStart && session.Message.StartsWith("请求待处理"));
        backend.Apply = (r, _) => Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Applied, "主机已确认", Ready(11) with { Integration = new(true, false) }));
        Wait(session.Execute(new(InterconnectSettingsAction.ContextMenu, 10, Enabled: true)));
        check("confirmed fresh snapshot applies", session.Snapshot.Revision == 11 && session.Snapshot.Integration.ContextMenu && session.Message == "主机已确认");

        var delayed = new TaskCompletionSource<InterconnectSettingsResult>(TaskCreationOptions.RunContinuationsAsynchronously);
        CancellationToken requested = default;
        backend.Apply = (_, token) => { requested = token; return delayed.Task; };
        var pending = session.Execute(new(InterconnectSettingsAction.Unpair, 11, "owned-phone"));
        Wait(session.Execute(new(InterconnectSettingsAction.Unpair, 11, "owned-phone")));
        check("only one request can be in flight", session.Busy && backend.Requests.Count == operations + 5);
        session.Deactivate(); delayed.SetResult(new(InterconnectSettingsOutcome.Applied, "late", Ready(12) with { Devices = [] })); Wait(pending);
        check("leave cancels and rejects late operation result", requested.IsCancellationRequested && backend.Subscribers == 0 && session.Snapshot.Revision == 11 && session.Snapshot.Devices.Length == 1);
        int offReads = backend.Reads; backend.Raise(); Pump(); check("hidden page receives no service refresh", backend.Reads == offReads);
        backend.State = Ready(12); session.Activate(); Until(() => !session.Busy);
        check("reentry reads fresh state with one subscription", backend.Reads == offReads + 1 && backend.Subscribers == 1 && session.Snapshot.Revision == 12);
        var lateRead = new TaskCompletionSource<InterconnectSettingsSnapshot>(TaskCreationOptions.RunContinuationsAsynchronously);
        backend.Reader = _ => lateRead.Task; var refresh = session.Refresh(); session.Deactivate(); lateRead.SetResult(Ready(100)); Wait(refresh);
        check("late read cannot replace a later page session", session.Snapshot.Revision == 12);
        session.Dispose(); check("dispose detaches service and leaves no request", backend.Subscribers == 0 && !session.Busy);

        var timeoutBackend = new Backend { Reader = _ => new TaskCompletionSource<InterconnectSettingsSnapshot>().Task };
        using var timeout = new InterconnectSettingsSession(timeoutBackend, Dispatcher.CurrentDispatcher) { Timeout = TimeSpan.FromMilliseconds(40) };
        timeout.Activate(); Until(() => !timeout.Busy);
        check("noncooperative provider is bounded by timeout", timeout.Message.Contains("超时") && !timeout.Snapshot.Available);
        var errorBackend = new Backend { Reader = _ => Task.FromException<InterconnectSettingsSnapshot>(new IOException("fixture")) };
        using var failed = new InterconnectSettingsSession(errorBackend, Dispatcher.CurrentDispatcher); failed.Activate(); Until(() => !failed.Busy);
        check("read errors stay unavailable without fabricated success", !failed.Snapshot.Available && failed.Message.Contains("稍后重试"));
        var goneBackend = new Backend();
        using var gone = new InterconnectSettingsSession(goneBackend, Dispatcher.CurrentDispatcher); gone.Activate(); Until(() => !gone.Busy);
        Wait(gone.Execute(new(InterconnectSettingsAction.ContextMenu, 10, Enabled: true)));
        check("unavailable operation without snapshot disables stale service state", !gone.Snapshot.Available && gone.Snapshot.Pairing is null && !gone.Snapshot.Integration.ContextMenu);
        var changedBackend=new Backend();
        using var changedSession=new InterconnectSettingsSession(changedBackend,Dispatcher.CurrentDispatcher);
        changedSession.Activate();Until(()=>!changedSession.Busy);int beforeRace=changedBackend.Reads;
        changedBackend.Raise();Wait(changedSession.Refresh());
        Until(()=>!changedSession.Busy);
        check("connection event survives a simultaneous explicit refresh",changedBackend.Reads==beforeRace+2);
    }
    private static void Windows(string fixture, Action<string, bool> check)
    {
        var controller = new AppController(Path.Combine(fixture, "owned-root"));
        string stateBefore = JsonSerializer.Serialize(controller.State);
        foreach (bool dark in new[] { false, true })
        {
            var backend = new Backend { State = UnavailableInterconnectSettingsBackend.Snapshot };
            var window = NewWindow(controller, dark, backend);
            check("construction on another page does not read service " + dark, backend.Reads == 0 && backend.Subscribers == 0);
            window.Navigate("互联"); check("hidden navigation remains on demand " + dark, backend.Reads == 0);
            window.Show(); Until(() => backend.Reads == 1); Pump();
            var body = (FrameworkElement)window.Content;
            check("default pairing is a non-QR placeholder " + dark, Element<Border>(body, "settings-interconnect-pairing-qr").Child is TextBlock);
            check("default actions and six abilities are unavailable " + dark, Descendants(body).OfType<ToggleButton>().Count(t => AutomationProperties.GetAutomationId(t).StartsWith("settings-interconnect-")) == 10 &&
                Descendants(body).OfType<ToggleButton>().Where(t => AutomationProperties.GetAutomationId(t).StartsWith("settings-interconnect-")).All(t => !t.IsEnabled && t.IsChecked == false));
            var hiShare = Element<Button>(body, "settings-interconnect-hishare");
            check("HiShare has a labeled and isolated gallery entry " + dark, hiShare.Content is "华为分享…" && !hiShare.IsEnabled);
            // Exercise the same click handler on this private, never activated desktop using only the fixture root.
            hiShare.IsEnabled = true;
            bool owned = false, initial = false, guided = false, sharedScroll = false;
            window.Dispatcher.BeginInvoke(DispatcherPriority.ContextIdle, new Action(() =>
            {
                var dialog = window.OwnedWindows.OfType<Window>().SingleOrDefault(w => w.Title == "华为分享");
                if (dialog == null) return;
                try
                {
                    owned = dialog.IsVisible && ReferenceEquals(dialog.Owner, window);
                    var modal = (FrameworkElement)dialog.Content;
                    guided = Descendants(modal).OfType<TextBlock>().Any(t => t.Text.Contains("HiShare-cli-1.8.6.exe"));
                    dialog.Height = dialog.MinHeight;
                    dialog.UpdateLayout();
                    if (modal is ScrollViewer scroll)
                    {
                        var vertical = Descendants(scroll).OfType<ScrollBar>().FirstOrDefault(b => b.Orientation == Orientation.Vertical && b.IsVisible);
                        sharedScroll = scroll.ScrollableHeight > 0 && scroll.ScrollableWidth < .5 && vertical is not null &&
                            vertical.Style is not null && vertical.Style == scroll.Resources[typeof(ScrollBar)] && vertical.ActualWidth > 0;
                        Save(scroll, Path.Combine(fixture, dark ? "hishare-dark.png" : "hishare-light.png"), 144, dialog.Background);
                    }
                    initial = Element<Button>(modal, "settings-hishare-cli").IsEnabled &&
                        new[] { "forget", "discover", "send", "receive", "save", "stop" }
                            .All(id => !Element<Button>(modal, "settings-hishare-" + id).IsEnabled);
                }
                finally { dialog.Close(); }
            }));
            Click(hiShare);
            hiShare.IsEnabled = false;
            check("HiShare identifies exact CLI file " + dark, guided);
            check("HiShare uses settings vertical scrollbar in compact window " + dark, sharedScroll);
            check("HiShare settings opens and closes with no associated CLI or active actions " + dark, owned && initial && window.OwnedWindows.Count == 0);
            check("Android real update entry stays enabled " + dark, Element<Button>(body, "settings-interconnect-check").IsEnabled);
            check("Harmony without confirmed channel stays disabled " + dark, !Element<Button>(body, "settings-interconnect-harmony-check").IsEnabled);
            string text = string.Join(" ", Descendants(body).OfType<TextBlock>().Select(t => t.Text));
            check("no prototype device, latency, versions or extra brand footer " + dark,
                new[] { "Mate 70", "192.168.1.108", "MagicBook-Pro-16", "4ms", "v2.3", "v1.6", "Magic Vision CE", "模拟断开" }.All(fake => !text.Contains(fake)));
            foreach (int width in new[] { 660, 880, 1120 })
            {
                window.Width = width; window.UpdateLayout(); Pump();
                var pane = (StackPanel)typeof(CommunitySettingsWindow).GetField("pane", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(window)!;
                var columns = Descendants(pane).OfType<InterconnectSettingsColumns>().ToArray();
                foreach (var panel in columns)
                {
                    var first = (FrameworkElement)panel.Children[0]; var second = (FrameworkElement)panel.Children[1];
                    check($"column reflow {dark}/{width}/{Array.IndexOf(columns, panel)}", width == 660 ? second.TranslatePoint(new(), panel).Y > first.TranslatePoint(new(), panel).Y :
                        Math.Abs(first.TranslatePoint(new(), panel).Y - second.TranslatePoint(new(), panel).Y) < 0.1 && second.TranslatePoint(new(), panel).X > first.ActualWidth);
                    check($"cards stay inside content {dark}/{width}/{Array.IndexOf(columns, panel)}", panel.Children.OfType<FrameworkElement>().All(c => c.ActualWidth > 100 &&
                        c.TranslatePoint(new(c.ActualWidth, 0), panel).X <= panel.ActualWidth + .5));
                }
                var scroll = Descendants(body).OfType<ScrollViewer>().First(s => ReferenceEquals(s.Content, pane));
                check($"no horizontal scrolling {dark}/{width}", scroll.ScrollableWidth < .5);
                foreach (int dpi in new[] { 96, 144, 192 })
                {
                    string stem = $"unavailable-{(dark ? "dark" : "light")}-{width}-{dpi}";
                    Save(body, Path.Combine(fixture, stem + "-window.png"), dpi);
                    Save(pane, Path.Combine(fixture, stem + "-page.png"), dpi, ((Panel)body).Background);
                    check("render " + stem, File.Exists(Path.Combine(fixture, stem + "-page.png")));
                }
            }
            window.Navigate("桌面"); check("navigation unsubscribes " + dark, backend.Subscribers == 0);
            window.Navigate("互联"); Pump(); check("navigation resumes without duplicate subscription " + dark, backend.Subscribers == 1 && backend.Reads == 2);
            window.Hide(); check("hide cancels and detaches " + dark, backend.Subscribers == 0);
            window.Close(); check("close leaves no backend subscription " + dark, backend.Subscribers == 0);
        }
        var live = new Backend(); var settings = NewWindow(controller, false, live); settings.Navigate("互联"); settings.Show(); Pump();
        FrameworkElement Root() => (FrameworkElement)settings.Content;
        Click(Element<Button>(Root(), "settings-interconnect-device-unpair-owned-phone"));
        check("unpair is inline and sends nothing before confirmation", live.Requests.Count == 0 && Element<Button>(Root(), "settings-interconnect-unpair-confirm").IsEnabled);
        Save(Root(), Path.Combine(fixture, "owned-unpair-confirm-window.png"), 144);
        Click(Element<Button>(Root(), "settings-interconnect-unpair-cancel"));
        check("cancel preserves pairing without backend request", live.Requests.Count == 0 && !Descendants(Root()).Any(x => AutomationProperties.GetAutomationId(x) == "settings-interconnect-unpair-confirm"));
        Click(Element<Button>(Root(), "settings-interconnect-device-unpair-owned-phone"));
        live.State = Ready(11); live.Raise(); Pump();
        check("snapshot changes invalidate old inline confirmation", !Descendants(Root()).Any(x => AutomationProperties.GetAutomationId(x) == "settings-interconnect-unpair-confirm"));
        Click(Element<Button>(Root(), "settings-interconnect-device-unpair-owned-phone"));
        live.Apply = (request, _) => Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Applied, "测试确认移除", Ready(12) with { Devices = [] }));
        Click(Element<Button>(Root(), "settings-interconnect-unpair-confirm")); Pump();
        check("confirmed unpair preserves captured identity and revision", live.Requests is [{ Action: InterconnectSettingsAction.Unpair, DeviceId: "owned-phone", ExpectedRevision: 11 }]);
        live.State = Ready(13); live.Raise(); Pump(); Click(Element<Button>(Root(), "settings-interconnect-name-edit"));
        var input = Element<TextBox>(Root(), "settings-interconnect-name-input"); input.Text = " ";
        int beforeInvalidName = live.Requests.Count; Click(Element<Button>(Root(), "settings-interconnect-name-save"));
        check("empty draft gives a specific inline error without a request", live.Requests.Count == beforeInvalidName && Element<TextBlock>(Root(), "settings-interconnect-message").Text.Contains("1–64"));
        input = Element<TextBox>(Root(), "settings-interconnect-name-input"); input.Text = "未保存的测试名称";
        settings.Width = 660; settings.UpdateLayout(); settings.Width = 880; settings.UpdateLayout();
        check("responsive layout preserves same name textbox and draft", ReferenceEquals(input, Element<TextBox>(Root(), "settings-interconnect-name-input")) && input.Text == "未保存的测试名称");
        live.Apply = (request, _) => Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Applied, "测试名称已确认", Ready(14) with { Local = Ready().Local with { Name = request.Value! } }));
        Click(Element<Button>(Root(), "settings-interconnect-name-save")); Pump();
        check("name uses backend request rather than desktop or OS rename", live.Requests.Last() is { Action: InterconnectSettingsAction.Rename, Value: "未保存的测试名称", ExpectedRevision: 13 } && Environment.MachineName != "未保存的测试名称");

        var pendingToggle = new TaskCompletionSource<InterconnectSettingsResult>(TaskCreationOptions.RunContinuationsAsynchronously);
        live.Apply = (_, _) => pendingToggle.Task;
        var toggle = Element<ToggleButton>(Root(), "settings-interconnect-context-menu"); toggle.IsChecked = true;
        toggle.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent)); Pump();
        var waitingToggle = Element<ToggleButton>(Root(), "settings-interconnect-context-menu");
        check("actual context toggle submits intent without an optimistic check", live.Requests.Last() is { Action: InterconnectSettingsAction.ContextMenu, ExpectedRevision: 14, Enabled: true } &&
            waitingToggle.IsChecked == false && !waitingToggle.IsEnabled);
        pendingToggle.SetResult(new(InterconnectSettingsOutcome.Pending, "测试等待")); Until(() => Element<ToggleButton>(Root(), "settings-interconnect-context-menu").IsEnabled);
        check("pending response leaves actual toggle off", Element<ToggleButton>(Root(), "settings-interconnect-context-menu").IsChecked == false);
        live.Apply = (request, _) => Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Applied, "测试功能确认", Ready(15) with
        { Features = Ready().Features.Select(f => f.Id == "file-transfer" ? f with { Enabled = true } : f).ToArray() }));
        var featureToggle = Element<ToggleButton>(Root(), "settings-interconnect-feature-file-transfer"); featureToggle.IsChecked = true;
        featureToggle.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent)); Pump();
        check("actual feature toggle reflects only confirmed snapshot", live.Requests.Last() is { Action: InterconnectSettingsAction.Feature, Value: "file-transfer", Enabled: true, ExpectedRevision: 14 } &&
            Element<ToggleButton>(Root(), "settings-interconnect-feature-file-transfer").IsChecked == true);
        live.Apply = (request, _) => Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Applied, "测试连接确认", Ready(16) with
        { Devices = [Ready().Devices[0] with { Connected = true, Status = "仅测试状态" }] }));
        Click(Element<Button>(Root(), "settings-interconnect-device-connection-owned-phone"));
        check("actual connect uses captured identity and confirmed connection", live.Requests.Last() is { Action: InterconnectSettingsAction.Connect, DeviceId: "owned-phone", ExpectedRevision: 15 } &&
            Element<Button>(Root(), "settings-interconnect-device-connection-owned-phone").Content is "断开连接");
        Save(Root(), Path.Combine(fixture, "owned-connected-window.png"), 144);

        live.State = Ready(17) with { Pairing = new("owned-code", [1, 2, 3], DateTimeOffset.UtcNow.AddMilliseconds(150)) }; live.Raise(); Pump();
        check("invalid QR bytes fall back without decoding unbounded data", Element<Border>(Root(), "settings-interconnect-pairing-qr").Child is TextBlock);
        int expiryReads = live.Reads;
        Until(() => string.Join(" ", Descendants(Root()).OfType<TextBlock>().Select(t => t.Text)).Contains("尚无配对信息"));
        check("pairing expiry hides credentials without a service refresh", live.Reads == expiryReads);

        var group = Element<InterconnectSettingsColumns>(Root(), "settings-interconnect-features");
        var clipboard = Element<StackPanel>(group, "settings-interconnect-clipboard-card");
        var cast = Element<StackPanel>(group, "settings-interconnect-cast-card");
        var castToggle = Element<ToggleButton>(cast, "settings-interconnect-feature-screen-cast");
        var inputToggle = Element<ToggleButton>(cast, "settings-interconnect-feature-km-share");
        check("clipboard and casting occupy last pair with two distinct permissions", group.Children.Count == 6 &&
            ((Border)group.Children[4]).Child == clipboard && ((Border)group.Children[5]).Child == cast && castToggle != inputToggle);
        const string clipId = "settings-interconnect-device-clipboard-owned-phone";
        var clipboardButton = Element<ToggleButton>(clipboard, clipId);
        check("old phone never enables clipboard", !clipboardButton.IsEnabled && clipboardButton.IsChecked == false);
        live.State = Ready(18) with { Devices = [Ready().Devices[0] with { Connected = true, ClipboardCapable = true }] };
        live.Raise(); Pump();
        check("capable paired phone exposes explicit opt-in in same row", clipboardButton.IsEnabled &&
            clipboardButton.IsChecked == false && ReferenceEquals(clipboardButton, Element<ToggleButton>(Root(), clipId)));
        live.State = Ready(19) with { Devices = [Ready().Devices[0] with { ClipboardEnabled = true }] };
        live.Raise(); Pump();
        check("offline consent remains revocable", clipboardButton.IsChecked == true && clipboardButton.IsEnabled);
        live.Apply = (_, _) => Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Applied, "测试关闭同步", Ready(20)));
        clipboardButton.IsChecked = false;
        clipboardButton.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent)); Pump();
        check("turning off targets only this previously selected phone", live.Requests.Last() is
            { Action: InterconnectSettingsAction.Clipboard, DeviceId: "owned-phone", Enabled: false, ExpectedRevision: 19 } &&
            clipboardButton.IsChecked == false);
        var requests = live.Requests.Count;
        live.Apply = (_, _) => Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Applied, "仅投屏", Ready(21) with {
            Features = Ready().Features.Select(f => f.Id == "screen-cast" ? f with { Enabled = true } : f).ToArray() }));
        castToggle.IsChecked = true; castToggle.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent)); Pump();
        check("casting does not grant input or clipboard", live.Requests.Count == requests + 1 &&
            live.Requests.Last() is { Action: InterconnectSettingsAction.Feature, Value: "screen-cast", Enabled: true } &&
            castToggle.IsChecked == true && inputToggle.IsChecked == false && clipboardButton.IsChecked == false);
        live.Apply = (_, _) => Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Applied, "键鼠已启用", Ready(22) with {
            Devices = [Ready().Devices[0] with { Connected = true, ClipboardCapable = true }],
            Features = Ready().Features.Select(f => f.Id switch {
                "screen-cast" => f with { Enabled = true, Reason = "等待手机确认屏幕共享" },
                "km-share" => f with { Enabled = true, Reason = "等待手机无障碍和屏幕共享授权" },
                _ => f }).ToArray() }));
        inputToggle.IsChecked = true; inputToggle.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent)); Pump();
        check("input and casting have separate requests and authorization hints", live.Requests.Count == requests + 2 &&
            live.Requests.Last() is { Action: InterconnectSettingsAction.Feature, Value: "km-share", Enabled: true } &&
            castToggle.IsChecked == true && inputToggle.IsChecked == true && clipboardButton.IsChecked == false &&
            Element<TextBlock>(cast, "settings-interconnect-reason-km-share").Text.Contains("无障碍") &&
            Element<TextBlock>(cast, "settings-interconnect-reason-screen-cast").Text.Contains("确认屏幕共享"));
        // Capture the settled state, not the 180 ms thumb transition.
        Wait(Task.Delay(NativeSettingsMotion.DurationMs + 120)); Pump();
        group.UpdateLayout();
        Save(group, Path.Combine(fixture, "features-paired.png"), 144, Brushes.White);
        live.State = Ready(23) with { Devices = [Ready().Devices[0] with { Id = "other", Connected = true, ClipboardCapable = true }] };
        live.Raise(); Pump();
        check("new device does not inherit the previous toggle", !Descendants(Root()).Any(e => AutomationProperties.GetAutomationId(e) == clipId) &&
            Element<ToggleButton>(clipboard, "settings-interconnect-device-clipboard-other").IsChecked == false);
        var explorer=Element<ToggleButton>(Root(),"settings-interconnect-windows-menu");
        check("Explorer opt-in requires Community menu", !explorer.IsEnabled && explorer.IsChecked==false);
        live.State=Ready(24) with {Integration=new(true,false)};
        live.Raise();Pump();
        check("Community menu alone never registers Explorer",explorer.IsEnabled&&explorer.IsChecked==false);
        live.Apply=(_,_)=>Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Applied,"测试 Windows 右键",Ready(25) with{Integration=new(true,false,true)}));
        explorer.IsChecked=true;explorer.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));Pump();
        check("Explorer toggle waits for confirmed opt-in",live.Requests.Last() is {Action:InterconnectSettingsAction.WindowsMenu,ExpectedRevision:24,Enabled:true}&&explorer.IsChecked==true);
        live.Apply = (request, _) => Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Applied, "测试有线连接", Ready(26) with { Integration = new(true, false, true, UsbOnly: true) }));
        var wired = Element<ToggleButton>(Root(), "settings-interconnect-usb-only");
        wired.IsChecked = true; wired.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent)); Pump();
        check("wired switch is confirmed by backend with transfer guidance",
            live.Requests.Last() is { Action: InterconnectSettingsAction.UsbOnly, ExpectedRevision: 25, Enabled: true } &&
            Element<ToggleButton>(Root(), "settings-interconnect-usb-only").IsChecked == true &&
            Descendants(Root()).OfType<TextBlock>().Any(t => t.Text.Contains("USB 网络共享") && t.Text.Contains("拔线暂停")));

        var actionFactory = typeof(CommunitySettingsWindow).GetMethod("InterconnectAction", BindingFlags.Instance | BindingFlags.NonPublic)!;
        var failedAction = (Button)actionFactory.Invoke(settings, ["测试无法启动的外部入口", "owned-failing-action", new Func<Task>(() => throw new IOException("owned action failure")), true])!;
        Click(failedAction);
        check("async action exceptions stay in an inline error boundary", Element<TextBlock>(Root(), "settings-interconnect-message").Text.Contains("暂时无法完成操作"));
        var decode = typeof(CommunitySettingsWindow).GetMethod("DecodeInterconnectQr", BindingFlags.Static | BindingFlags.NonPublic)!;
        foreach (byte[] bytes in new[] { Array.Empty<byte>(), new byte[262145], new byte[] { 1, 2, 3 } })
            check("invalid or oversized QR input stays unavailable " + bytes.Length, decode.Invoke(null, [bytes]) is null);
        var pixels = BitmapSource.Create(2, 2, 96, 96, PixelFormats.Bgra32, null, new byte[16], 8);
        var png = new PngBitmapEncoder(); png.Frames.Add(BitmapFrame.Create(pixels)); using var encoded = new MemoryStream(); png.Save(encoded);
        check("bounded PNG decoder accepts a valid in-memory image", decode.Invoke(null, [encoded.ToArray()]) is BitmapSource { PixelWidth: 2, PixelHeight: 2, IsFrozen: true });
        byte[] oversizedDimensions = encoded.ToArray(); System.Buffers.Binary.BinaryPrimitives.WriteUInt32BigEndian(oversizedDimensions.AsSpan(16, 4), 1025);
        check("PNG dimensions are bounded before decoding", decode.Invoke(null, [oversizedDimensions]) is null);
        settings.Close(); check("final close detaches event", live.Subscribers == 0);
        check("settings interactions do not mutate desktop layout", stateBefore == JsonSerializer.Serialize(controller.State));
        check("settings interactions do not write desktop appearance preferences", !File.Exists(Path.Combine(controller.Root, "data", "ui-preferences.json")));
    }
    private static CommunitySettingsWindow NewWindow(AppController controller, bool dark, Backend backend) => new(controller, dark, backend)
    { Left = -20000, Top = -20000, Width = 880, Height = 624, ShowActivated = false, ShowInTaskbar = false };
    private static IEnumerable<DependencyObject> Descendants(DependencyObject root)
    {
        yield return root;
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(root); ++i) foreach (var child in Descendants(VisualTreeHelper.GetChild(root, i))) yield return child;
    }
    private static T Element<T>(FrameworkElement root, string id) where T : DependencyObject => Descendants(root).OfType<T>().Single(e => AutomationProperties.GetAutomationId(e) == id);
    private static void Click(Button button) { if (!button.IsEnabled) throw new InvalidOperationException("Disabled test button"); button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent)); Pump(); }
    private static void Save(FrameworkElement surface, string path, int dpi, Brush? background = null)
    {
        surface.UpdateLayout();
        var bitmap = new RenderTargetBitmap((int)Math.Ceiling(surface.ActualWidth * dpi / 96), (int)Math.Ceiling(surface.ActualHeight * dpi / 96), dpi, dpi, PixelFormats.Pbgra32);
        var drawing = new DrawingVisual();
        using (var context = drawing.RenderOpen())
        {
            var bounds = new Rect(0, 0, surface.ActualWidth, surface.ActualHeight);
            if (background is not null) context.DrawRectangle(background, null, bounds);
            context.DrawRectangle(new VisualBrush(surface), null, bounds);
        }
        bitmap.Render(drawing); var encoder = new PngBitmapEncoder(); encoder.Frames.Add(BitmapFrame.Create(bitmap)); using var stream = File.Create(path); encoder.Save(stream);
    }
    private static void Pump()
    { var frame = new DispatcherFrame(); Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.ContextIdle, () => frame.Continue = false); Dispatcher.PushFrame(frame); }
    private static void Until(Func<bool> done)
    { long end = Environment.TickCount64 + 4000; while (!done()) { if (Environment.TickCount64 > end) throw new TimeoutException("Test dispatcher did not settle"); Pump(); Thread.Sleep(1); } }
    private static void Wait(Task task) { Until(() => task.IsCompleted); task.GetAwaiter().GetResult(); Pump(); }
    private sealed class Backend : IInterconnectSettingsBackend
    {
        private EventHandler? changed;
        internal int Subscribers, Reads;
        internal List<InterconnectSettingsRequest> Requests = [];
        internal InterconnectSettingsSnapshot State = Ready();
        internal Func<CancellationToken, Task<InterconnectSettingsSnapshot>>? Reader;
        internal Func<InterconnectSettingsRequest, CancellationToken, Task<InterconnectSettingsResult>>? Apply;
        public event EventHandler? Changed { add { changed += value; ++Subscribers; } remove { changed -= value; --Subscribers; } }
        internal void Raise() => changed?.Invoke(this, EventArgs.Empty);
        public Task<InterconnectSettingsSnapshot> Read(CancellationToken cancellation) { ++Reads; return Reader?.Invoke(cancellation) ?? Task.FromResult(State); }
        public Task<InterconnectSettingsResult> Execute(InterconnectSettingsRequest request, CancellationToken cancellation)
        { Requests.Add(request); return Apply?.Invoke(request, cancellation) ?? Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Unavailable, "fixture unavailable")); }
    }
}
