using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Threading;
using Microsoft.Win32;

namespace MagicCommunity;

public sealed partial class CommunitySettingsWindow
{
    private Task OpenHiShare()
    {
        var dialog = new Window { Title = "华为分享", Owner = this, Width = 560, Height = 580, MinWidth = 440, MinHeight = 430,
            WindowStartupLocation = WindowStartupLocation.CenterOwner, ShowInTaskbar = false, Background = back, Foreground = ink };
        NativeWindowMaterial.Attach(dialog,controller.Root);
        var files = new HiShareFiles(controller.Root, (path, text) => StateStore.AtomicWrite(path, text, null));
        var transfer = InterconnectServiceHost.ForRoot(controller.Root).OpenSharing(files);
        using var life = new CancellationTokenSource();
        var body = new StackPanel { Margin = new(18) };
        var scroll = new ScrollViewer { Content = body, VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled };
        scroll.Resources.Add(typeof(ScrollBar), SettingsScrollBarStyle());
        dialog.Content = scroll;
        const string cliName = "HiShare-cli-1.8.6.exe";
        var tool = InterconnectCard("本机 HiShare", "link-2");
        var linkedName = InterconnectLine("", SettingsType.Body);
        tool.Children.Add(linkedName);
        var guide = Text("在 HiShare 解压目录中选择文件名含 -cli 的程序。首次关联后会记住位置。", SettingsType.Caption, muted);
        guide.Margin = new(0, 4, 0, 8);
        tool.Children.Add(guide);
        var toolActions = InterconnectActions(2); tool.Children.Add(toolActions);
        bool linking = false;
        Action? refreshActions = null;
        Action<string>? notice = null;
        var chose = ActionButton("选择命令行程序…", "cli", async () =>
        {
            var picker = new OpenFileDialog { Title = "选择 " + cliName,
                Filter = $"HiShare 命令行程序 ({cliName})|{cliName}|可执行文件 (*.exe)|*.exe",
                Multiselect = false, CheckFileExists = true };
            if (picker.ShowDialog(dialog) != true) return;
            await files.Link(picker.FileName, life.Token);
            transfer.Stop("已关联 HiShare 1.8.6，可查找附近设备或开启临时接收。");
        });
        var forget = ActionButton("解除关联", "forget", () =>
        {
            files.Forget(); transfer.Stop("已解除关联。"); return Task.CompletedTask;
        });
        toolActions.Children.Add(chose); toolActions.Children.Add(forget); body.Children.Add(InterconnectBox(tool));

        var outgoing = InterconnectCard("发送到附近设备", "monitor");
        var destinations = new ComboBox { MinHeight = 30, MaxDropDownHeight = 195, FontSize = SettingsType.Body };
        AutomationProperties.SetName(destinations, "附近接收设备"); AutomationProperties.SetAutomationId(destinations, "settings-hishare-peers");
        outgoing.Children.Add(destinations);
        var sendActions = InterconnectActions(2); outgoing.Children.Add(sendActions);
        var discover = ActionButton("查找附近设备", "discover", async () =>
        {
            var lan = transfer.CurrentLan();
            if (Confirm(lan.Confirmation(receiving: false))) await transfer.Discover(lan);
        });
        var send = ActionButton("选择文件并发送…", "send", async () =>
        {
            if (destinations.SelectedItem is not HiSharePeer peer || !peer.Accepts) return;
            var picker = new OpenFileDialog { Title = "选择要发送的普通文件", Filter = "所有文件|*.*", Multiselect = false, CheckFileExists = true };
            if (picker.ShowDialog(dialog) != true) return;
            var lan = transfer.CurrentLan();
            var link = lan.NetworkFor(peer.Address) ?? throw new HiShareProblem("目标无法唯一对应到已确认的网络，请重新查找。");
            if (Confirm($"将「{Path.GetFileName(picker.FileName)}」发送到「{peer.Name}」？\n{peer.Endpoint} · {link.Name}（{link.Address}）"))
                await transfer.Send(lan, peer, picker.FileName);
        });
        sendActions.Children.Add(discover); sendActions.Children.Add(send); body.Children.Add(InterconnectBox(outgoing));

        var incoming = InterconnectCard("接收手机文件", "smartphone");
        var receiveActions = InterconnectActions(2); incoming.Children.Add(receiveActions);
        var receive = ActionButton("临时接收 5 分钟", "receive", async () =>
        {
            var lan = transfer.CurrentLan();
            if (Confirm(lan.Confirmation(receiving: true)))
                await transfer.Receive(lan);
        });
        var save = ActionButton("保存收到的文件…", "save", async () =>
        {
            string[] waiting = files.Waiting();
            if (waiting.Length == 0) throw new HiShareProblem("暂存区尚无接收完成的普通文件。");
            string source = waiting[0];
            if (waiting.Length > 1)
            {
                var picker = new OpenFileDialog { Title = "选择暂存区中要保存的文件", InitialDirectory = files.Pending,
                    Filter = "已接收的文件|*.*", Multiselect = false, CheckFileExists = true };
                if (picker.ShowDialog(dialog) != true) return;
                source = picker.FileName;
            }
            var destination = new SaveFileDialog { Title = "保存收到的文件", FileName = Path.GetFileName(source),
                InitialDirectory = HiShareDownloads(), Filter = "所有文件|*.*", AddExtension = false };
            if (destination.ShowDialog(dialog) != true) return;
            bool removed = await files.Save(source, destination.FileName, life.Token);
            notice?.Invoke(removed ? "已保存文件。" : "文件已保存，暂存副本未能移除。");
        });
        receiveActions.Children.Add(receive); receiveActions.Children.Add(save); body.Children.Add(InterconnectBox(incoming));
        var status = InterconnectMessageSlot(body, "settings-hishare-status", 85);
        AutomationProperties.SetLiveSetting(status, AutomationLiveSetting.Polite);
        var stop = ActionButton("停止当前操作", "stop", () => { transfer.Stop(); return Task.CompletedTask; });
        body.Children.Add(stop);
        HiSharePeer[]? displayed = null;
        void Refresh()
        {
            if (life.IsCancellationRequested) return;
            var state = transfer.View;
            string? selected = files.Remembered();
            linkedName.Text = selected == null ? "请选择 " + cliName : "已关联 · " + Path.GetFileName(selected);
            guide.Visibility = selected == null ? Visibility.Visible : Visibility.Collapsed;
            linkedName.ToolTip = selected;
            chose.Content = selected == null ? "选择命令行程序…" : "重新选择程序…";
            AutomationProperties.SetName(chose, chose.Content.ToString()!);
            chose.IsEnabled = !state.Busy && !linking;
            forget.IsEnabled = chose.IsEnabled && selected != null;
            discover.IsEnabled = receive.IsEnabled = forget.IsEnabled;
            if (!ReferenceEquals(displayed, state.Peers))
            {
                displayed = state.Peers; destinations.ItemsSource = displayed; destinations.SelectedIndex = -1;
            }
            send.IsEnabled = discover.IsEnabled && destinations.SelectedItem is HiSharePeer { Accepts: true };
            stop.IsEnabled = state.Busy;
            try { save.IsEnabled = files.Waiting().Length > 0; }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or HiShareProblem)
            { save.IsEnabled = false; notice?.Invoke("暂存区不可读取，请检查本机目录权限。"); }
        }
        void Update()
        {
            if (life.IsCancellationRequested) return;
            SetInterconnectText(status, transfer.View.Status);
            Refresh();
        }
        void Changed()
        {
            if (life.IsCancellationRequested || Dispatcher.HasShutdownStarted) return;
            if (Dispatcher.CheckAccess()) Update();
            else _ = Dispatcher.BeginInvoke(DispatcherPriority.Background, new Action(Update));
        }

        bool Confirm(string text) => MessageBox.Show(dialog, text, "华为分享", MessageBoxButton.YesNo,
            MessageBoxImage.Question, MessageBoxResult.No) == MessageBoxResult.Yes;
        Button ActionButton(string label, string id, Func<Task> action) =>
            InterconnectAction(label, "settings-hishare-" + id, async () =>
            {
                try
                {
                    if (id == "cli") { linking = true; refreshActions?.Invoke(); }
                    await action();
                }
                catch (OperationCanceledException) when (life.IsCancellationRequested) { }
                catch (HiShareProblem e) { notice?.Invoke(e.Message); }
                catch (Exception e) when (e is not OutOfMemoryException) { notice?.Invoke("无法访问本机文件或网络，请检查位置和权限后重试。"); }
                finally { if (id == "cli") linking = false; refreshActions?.Invoke(); }
            });
        refreshActions = Refresh;
        notice = value => { if (!life.IsCancellationRequested) SetInterconnectText(status, value); };
        destinations.SelectionChanged += (_, _) => Refresh();
        transfer.Changed += Changed;
        try { Update(); dialog.ShowDialog(); }
        finally
        {
            transfer.Changed -= Changed;
            life.Cancel();
            // Stop any running operation, especially the temporary listener.
            // An idle list is still available to the desktop until its original expiry.
            if (transfer.View.Busy) transfer.Stop();
        }
        return Task.CompletedTask;
    }

    [DllImport("shell32.dll", ExactSpelling = true)]
    private static extern int SHGetKnownFolderPath(ref Guid id, uint flags, nint token, out nint path);
    private static string HiShareDownloads()
    {
        var id = new Guid("374DE290-123F-4565-9164-39C4925E467B");
        if (SHGetKnownFolderPath(ref id, 0x4000, 0, out var path) < 0) return "";
        try { return Marshal.PtrToStringUni(path) ?? ""; }
        finally { Marshal.FreeCoTaskMem(path); }
    }
}
