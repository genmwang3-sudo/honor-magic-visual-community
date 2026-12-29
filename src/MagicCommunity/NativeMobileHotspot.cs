using System.IO;
using System.Text.Json;

namespace MagicCommunity;

// Only the native backend touches Windows. This model/client is exercised with
// an injected transport; it never substitutes the requested value for a readback.
internal sealed record NativeMobileHotspotState(string State = "unknown", string Capability = "unread",
    bool Busy = false, bool CanEnable = false, bool CanDisable = false, int OperationStatus = -1,
    int ErrorCode = 0, bool Confirming = false, bool RequestedEnabled = false, bool Reading = false, bool ConfirmationTimedOut = false)
{
    internal const string SettingsUri = "ms-settings:network-mobilehotspot";
    internal bool Active => State == "on";
    internal bool CanToggle => !Busy && !Confirming && (Active ? CanDisable : State == "off" && CanEnable);
    internal string Status => Reading ? "正在读取…" : Busy ? RequestedEnabled ? "正在开启…" : "正在关闭…" : ErrorCode != 0
        ? ErrorCode == unchecked((int)0x80070005) ? "权限不足，请打开系统设置" : "操作或读取失败，请刷新状态"
        : ConfirmationTimedOut ? "未确认切换，可重试或打开设置" : OperationStatus > 0 ? OperationStatus switch
        {
            2 => "移动网络设备已关闭", 3 => "Wi-Fi 已关闭", 4 => "运营商确认超时", 5 => "运营商不允许共享",
            6 => "系统正在处理，请刷新状态", 7 => "蓝牙设备已关闭", 8 => "上游网络连接受限", 9 => "热点已经开启",
            10 => "无线频段受限", 11 => "无线频段冲突", _ => "Windows 未完成操作，请刷新状态"
        } : Confirming ? "系统尚未确认，请刷新状态" : Active ? "已开启" : Capability switch
        {
            "unread" => "正在读取…", "enabled" when State == "off" => "已关闭",
            "policy" => "组织策略禁止共享", "hardware" => "硬件不支持共享", "permission" => "权限不足，请打开系统设置",
            "no-upstream" => "没有可共享的互联网连接", "operator" => "运营商不允许共享", "sku" => "系统或账户不支持共享",
            "dependency" => "缺少系统共享组件", "read-failed" => "读取失败，请刷新状态",
            "api-unavailable" => "系统接口不可用", _ => "状态未知，请打开系统设置"
        };

    internal static NativeMobileHotspotState Read(JsonElement value)
    {
        static bool Flag(JsonElement e, string name) => e.ValueKind == JsonValueKind.Object && e.TryGetProperty(name, out var p) && p.ValueKind == JsonValueKind.True;
        static string Text(JsonElement e, string name) => e.ValueKind == JsonValueKind.Object && e.TryGetProperty(name, out var p) && p.ValueKind == JsonValueKind.String ? p.GetString() ?? "" : "";
        static int Number(JsonElement e, string name, int fallback) => e.ValueKind == JsonValueKind.Object && e.TryGetProperty(name, out var p) && p.ValueKind == JsonValueKind.Number && p.TryGetInt32(out int n) ? n : fallback;
        string state = Text(value, "state"), capability = Text(value, "capability");
        if (state is not ("on" or "off" or "transition")) state = "unknown";
        bool busy = Flag(value, "busy") || state == "transition";
        return new(state, capability, busy,
            state == "off" && capability == "enabled" && Flag(value, "upstream") && Flag(value, "canEnable"),
            state == "on" && Flag(value, "canDisable"), Number(value, "operationStatus", -1), Number(value, "errorCode", 0),
            Flag(value, "confirming"), Flag(value, "requestedEnabled"), ConfirmationTimedOut: Flag(value, "confirmationTimedOut"));
    }
}

internal sealed class NativeMobileHotspot
{
    private readonly Func<string, object, CancellationToken, Task<JsonElement>> request;
    private readonly Func<TimeSpan, CancellationToken, Task> delay;
    private readonly SemaphoreSlim gate = new(1, 1);
    private NativeMobileHotspotState state = new();
    internal NativeMobileHotspotState State => Volatile.Read(ref state);
    internal NativeMobileHotspot(Func<string, object, CancellationToken, Task<JsonElement>> request,
        Func<TimeSpan, CancellationToken, Task>? delay = null)
    {
        this.request = request;
        this.delay = delay ?? ((time, cancellation) => Task.Delay(time, cancellation));
    }

    internal Task Refresh(CancellationToken cancellation, Func<Task> publish) => Run(null, cancellation, publish);
    internal Task Set(bool enabled, CancellationToken cancellation, Func<Task> publish) => Run(enabled, cancellation, publish);
    internal Task Invoke(string action, CancellationToken cancellation, Func<Task> publish) => action switch
    {
        "refresh" => Refresh(cancellation, publish),
        "stop" => State.Active && State.CanToggle ? Set(false, cancellation, publish) : Refresh(cancellation, publish),
        "" => !State.Active && State.CanToggle ? Set(true, cancellation, publish) : Refresh(cancellation, publish),
        _ => throw new InvalidDataException("未知热点操作。")
    };
    private async Task Run(bool? enabled, CancellationToken cancellation, Func<Task> publish)
    {
        // Coalesce event reads and repeated clicks; no timer/subscription while idle.
        if (!await gate.WaitAsync(0, cancellation)) return;
        try
        {
            if (enabled is not null && (!State.CanToggle || enabled.Value == State.Active)) return;
            Volatile.Write(ref state, State with { Busy = true, RequestedEnabled = enabled ?? State.Active, Reading = enabled is null });
            await publish();
            var read = await request(enabled is null ? "wifi-hotspot-read" : "wifi-hotspot-set",
                enabled is null ? new { } : new { enabled = enabled.Value }, cancellation);
            Volatile.Write(ref state, NativeMobileHotspotState.Read(read));
            await publish();
            // A bounded follow-up exists only after the user's command. Native
            // Start/Stop returns immediately and is never automatically replayed.
            for (int i = 0; enabled is not null && (State.Busy || State.Confirming) && i < 16; i++)
            {
                await delay(TimeSpan.FromMilliseconds(500), cancellation);
                read = await request("wifi-hotspot-read", new { }, cancellation);
                Volatile.Write(ref state, NativeMobileHotspotState.Read(read));
                await publish();
            }
        }
        catch (OperationCanceledException) when (cancellation.IsCancellationRequested) { throw; }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            Volatile.Write(ref state, new(Capability: "read-failed"));
            await publish();
        }
        finally { gate.Release(); }
    }
}
