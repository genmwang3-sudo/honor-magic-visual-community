using System.IO;
using System.Runtime.InteropServices;

namespace MagicCommunity;

// The settings surface owns no LAN listener, registry entries or startup task.
// An eventual interconnect host supplies snapshots and validates each expected
// revision and device identity again before applying a request.
internal interface IInterconnectSettingsBackend
{
    event EventHandler? Changed;
    Task<InterconnectSettingsSnapshot> Read(CancellationToken cancellation);
    Task<InterconnectSettingsResult> Execute(InterconnectSettingsRequest request, CancellationToken cancellation);
}

// Optional manual refresh hook. Automatic/visibility refreshes only Read.
internal interface IInterconnectRefreshBackend{void RequestRefresh();}

internal enum InterconnectSettingsAction { Rename, RefreshPairing, Connect, Disconnect, Unpair, ContextMenu, AutoStart, Feature, StartService, StopService, OpenPanel, Clipboard, WindowsMenu, UsbOnly }
internal enum InterconnectSettingsOutcome { Applied, Pending, Unavailable, Rejected, Failed }

internal sealed record InterconnectLocalDevice(string Name, string? Id, string? Address, string Environment);
internal sealed record InterconnectPairedDevice(string Id, string Name, string Platform, bool Connected, string Status, bool ClipboardCapable=false, bool ClipboardEnabled=false, bool ClipboardPhone=false);
internal sealed record InterconnectFeatureState(string Id, bool Enabled, bool Available, string? Reason = null);
internal sealed record InterconnectPairing(string Code, byte[]? QrPng, DateTimeOffset ExpiresAt);
internal interface IInterconnectExplorer { string? Apply(bool enabled,bool retry=false); }
internal sealed record InterconnectSystemIntegration(bool ContextMenu, bool AutoStart, bool WindowsMenu=false, bool UsbOnly=false)
{
    [System.Text.Json.Serialization.JsonIgnore] public string? WindowsMessage {get;init;}
}
internal sealed record InterconnectSettingsSnapshot(long Revision, bool Available, string Status,
    InterconnectLocalDevice Local, InterconnectPairedDevice[] Devices, InterconnectPairing? Pairing,
    InterconnectSystemIntegration Integration, InterconnectFeatureState[] Features,
    InterconnectSettingsAction[] Actions);
internal sealed record InterconnectSettingsRequest(InterconnectSettingsAction Action, long ExpectedRevision,
    string? DeviceId = null, string? Value = null, bool? Enabled = null);
internal sealed record InterconnectSettingsResult(InterconnectSettingsOutcome Outcome, string Message,
    InterconnectSettingsSnapshot? Snapshot = null);

internal static class InterconnectSettingsContract
{
    internal static Uri PanelEntry(string url, string? section)
    {
        var panel = new Uri(url, UriKind.Absolute);
        if (panel.Scheme != "http" || panel.Host != "127.0.0.1" || panel.UserInfo.Length != 0 ||
            panel.AbsolutePath != "/" || panel.Query.Length != 0 || panel.Fragment.Length != 0)
            throw new System.IO.InvalidDataException("互联面板地址无效。");
        return section switch {
            null => panel,
            "android-download" => new Uri(panel, "android"),
            _ => throw new System.IO.InvalidDataException("未知互联面板入口。")
        };
    }
    internal static readonly (string Id, string Title, string Description, string Icon)[] Features =
    [
        ("file-transfer", "文件互传", "在电脑与移动设备之间传送文件", "folder-input"),
        ("calendar-sync", "日程同步", "在已配对设备间同步日程", "calendar-days"),
        ("notifications-sync", "消息通知", "在电脑查看移动设备通知", "bell"),
        ("phone-call", "电话与短信提醒", "显示手机来电与短信通知", "phone"),
        ("km-share", "键鼠共享", "使用电脑键盘与鼠标操作设备", "keyboard"),
        ("screen-cast", "投屏", "在电脑显示移动设备画面", "monitor-play")
    ];

    internal static bool Allows(InterconnectSettingsSnapshot snapshot, InterconnectSettingsRequest request)
    {
        if (!snapshot.Available || snapshot.Revision != request.ExpectedRevision || !snapshot.Actions.Contains(request.Action)) return false;
        return request.Action switch
        {
            InterconnectSettingsAction.Rename => request.Value is { Length: > 0 and <= 64 } name &&
                name == name.Trim() && !name.Any(char.IsControl),
            InterconnectSettingsAction.Connect => snapshot.Devices.Any(d => d.Id == request.DeviceId && !d.Connected),
            InterconnectSettingsAction.Disconnect => snapshot.Devices.Any(d => d.Id == request.DeviceId && d.Connected),
            InterconnectSettingsAction.Clipboard => request.Enabled.HasValue && snapshot.Devices.Any(d => d.Id == request.DeviceId &&
                (request.Enabled.Value ? d.Connected && d.ClipboardCapable : d.ClipboardEnabled)),
            InterconnectSettingsAction.Unpair => snapshot.Devices.Any(d => d.Id == request.DeviceId),
            InterconnectSettingsAction.Feature => request.Enabled.HasValue && snapshot.Features.Any(f => f.Id == request.Value && f.Available) &&
                Features.Any(f => f.Id == request.Value),
            InterconnectSettingsAction.WindowsMenu => request.Enabled==false&&snapshot.Integration.WindowsMenu ||
                request.Enabled==true&&snapshot.Integration.ContextMenu&&snapshot.Actions.Contains(InterconnectSettingsAction.StopService),
            InterconnectSettingsAction.ContextMenu or InterconnectSettingsAction.AutoStart or InterconnectSettingsAction.UsbOnly => request.Enabled.HasValue,
            InterconnectSettingsAction.RefreshPairing => true,
            InterconnectSettingsAction.OpenPanel => request.Value is null or "android-download",
            InterconnectSettingsAction.StartService or InterconnectSettingsAction.StopService => true,
            _ => false
        };
    }

    internal static InterconnectSettingsSnapshot Validate(InterconnectSettingsSnapshot snapshot)
    {
        static bool Text(string? value, int max) => value is not null && value.Length <= max && !value.Any(c => char.IsControl(c) && c is not '\n' and not '\r');
        if (snapshot.Revision < 0 || snapshot.Local is null || snapshot.Integration is null ||
            !Text(snapshot.Status, 256) || !Text(snapshot.Local.Name, 128) || !Text(snapshot.Local.Environment, 256) ||
            snapshot.Local.Id?.Length > 128 || snapshot.Local.Address?.Length > 256 ||
            snapshot.Devices is null || snapshot.Devices.Length > 64 || snapshot.Features is null || snapshot.Features.Length > Features.Length ||
            snapshot.Actions is null || snapshot.Actions.Length > Enum.GetValues<InterconnectSettingsAction>().Length || snapshot.Actions.Any(a => !Enum.IsDefined(a)) ||
            snapshot.Devices.Any(d => d is null || string.IsNullOrWhiteSpace(d.Id) || !Text(d.Id, 128) ||
                !Text(d.Name, 128) || !Text(d.Platform, 64) || !Text(d.Status, 256)) ||
            snapshot.Devices.Select(d => d.Id).Distinct(StringComparer.Ordinal).Count() != snapshot.Devices.Length ||
            snapshot.Features.Any(f => f is null || !Features.Any(known => known.Id == f.Id) || f.Reason?.Length > 256) ||
            snapshot.Features.Select(f => f.Id).Distinct(StringComparer.Ordinal).Count() != snapshot.Features.Length ||
            snapshot.Pairing is { } pairing && (string.IsNullOrWhiteSpace(pairing.Code) || !Text(pairing.Code, 64) || pairing.QrPng?.Length > 256 * 1024))
            throw new InvalidDataException("互联服务返回的信息无效。");
        // Freeze collection ownership at the boundary; a backend event cannot
        // silently mutate the identity displayed by a pending confirmation.
        return snapshot with
        {
            Devices = snapshot.Devices.ToArray(), Features = snapshot.Features.ToArray(), Actions = snapshot.Actions.Distinct().ToArray(),
            Pairing = snapshot.Pairing is { } p ? p with { QrPng = p.QrPng?.ToArray() } : null
        };
    }
}

internal sealed class UnavailableInterconnectSettingsBackend : IInterconnectSettingsBackend
{
    internal static readonly UnavailableInterconnectSettingsBackend Instance = new();
    public event EventHandler? Changed { add { } remove { } }
    internal static InterconnectSettingsSnapshot Snapshot => new(0, false, "互联服务尚未接入", new(
        Environment.MachineName, null, null, RuntimeInformation.OSDescription), [], null, new(false, false), [], []);
    public Task<InterconnectSettingsSnapshot> Read(CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        return Task.FromResult(Snapshot);
    }
    public Task<InterconnectSettingsResult> Execute(InterconnectSettingsRequest request, CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        return Task.FromResult(new InterconnectSettingsResult(InterconnectSettingsOutcome.Unavailable, "互联服务尚未接入，设置未应用。"));
    }
}
