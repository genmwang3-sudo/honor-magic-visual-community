using System.Globalization;
using System.Text.Json;
using System.Windows.Media;

namespace MagicCommunity;

internal readonly record struct NativeStartStyleTarget(int Pid, ulong Created)
{
    internal bool Valid => Pid > 0 && Created > 0;
}

internal sealed record NativeStartStyleRequest(string Id, ulong Seq, string SessionEpoch, ulong DesiredRevision,
    string Operation, NativeStartStyleTarget Target, string Level, double BackgroundOpacity);

internal readonly record struct NativeStartStyleRestore(uint Attempted, uint Restored, uint Yielded, uint Pending, uint Failed)
{
    internal bool Complete => Attempted <= 2 && Pending == 0 && Failed == 0 && (ulong)Restored + Yielded == Attempted;
}

internal sealed record NativeStartStyleReply(string Id, ulong Seq, string SessionEpoch, ulong DesiredRevision,
    ulong AppliedRevision, string Phase, bool Applied, string Reason, int HResult, NativeStartStyleTarget Target,
    ulong RootGeneration, int MatchedCount, int VerifiedCount, JsonElement EffectiveBrushValues, NativeStartStyleRestore RestoreOutcome);

internal sealed record NativeStartStyleStatus(bool Enabled, string Phase, string Reason, int HResult = 0,
    ulong DesiredRevision = 0, ulong AppliedRevision = 0, NativeStartStyleTarget Target = default,
    ulong RootGeneration = 0, int MatchedCount = 0, int VerifiedCount = 0, NativeStartStyleRestore RestoreOutcome = default)
{
    internal static readonly NativeStartStyleStatus Disabled = new(false, "disabled", "not-enabled");
    internal bool Verified => Enabled && Phase == "applied" && HResult >= 0 && Target.Valid && RootGeneration > 0 &&
        DesiredRevision > 0 && AppliedRevision == DesiredRevision && MatchedCount is > 0 and <= 2 && VerifiedCount == MatchedCount;
    internal string Label => Verified ? "材质已应用并验证" : Phase switch {
        "disabled" => "材质实验未启用",
        "system-original" => "使用 Windows 原生外观",
        "pending" or "connecting" => "材质等待接入",
        "attached" or "waiting-target" or "no-target" or "attaching" or "applying" => "已接入，等待背景匹配",
        "clearing" or "restoring" or "stopping" => "正在恢复 Windows 外观",
        "cleared" or "stopped" => RestoreOutcome.Yielded > 0 ? "已释放社区材质，保留后续样式" : "已恢复 Windows 外观",
        "unsupported" => "当前 Windows 布局暂不支持",
        "unmatched" => "Windows 背景尚未匹配",
        "denied" => "Windows 拒绝材质接入",
        "restore-unconfirmed" => "Windows 外观恢复未确认",
        "unavailable" => "材质组件未就绪",
        _ => "材质未应用"
    };
    internal string Detail => string.Create(CultureInfo.InvariantCulture,
        $"{Reason} · HRESULT 0x{unchecked((uint)HResult):X8} · 版本 {AppliedRevision}/{DesiredRevision} · 匹配 {MatchedCount} / 验证 {VerifiedCount}");

    // An authenticated helper can still return an obsolete or internally
    // inconsistent reply. Never promote attach/open receipts to verification.
    internal static bool Matches(NativeStartStyleRequest request, NativeStartStyleReply reply, ulong minimumRoot)
    {
        if (request.Id != reply.Id || request.Seq != reply.Seq || request.SessionEpoch != reply.SessionEpoch ||
            (request.Operation != "query" && request.DesiredRevision != reply.DesiredRevision) || reply.RootGeneration < minimumRoot ||
            reply.MatchedCount is < 0 or > 2 || reply.VerifiedCount < 0 || reply.VerifiedCount > reply.MatchedCount ||
            reply.Reason.Length > 256) return false;
        if (request.Target.Valid && reply.Target != request.Target) return false;
        if (request.Operation switch {
            "apply" => reply.Phase is not ("no-target" or "attaching" or "attached" or "applying" or "applied" or "unsupported" or "failed"),
            "clear" => reply.Phase is not ("restoring" or "cleared" or "unsupported" or "failed"),
            "stop" => reply.Phase is not ("stopping" or "restoring" or "stopped" or "unsupported" or "failed"),
            "query" => false,
            _ => true }) return false;
        if (reply.Phase == "applied" && !reply.Applied) return false;
        ulong verifiedRevision = request.Operation == "query" ? reply.DesiredRevision : request.DesiredRevision;
        if (reply.Applied && (reply.Phase != "applied" || reply.HResult < 0 || verifiedRevision == 0 || reply.AppliedRevision != verifiedRevision ||
            !reply.Target.Valid || reply.RootGeneration == 0 || reply.MatchedCount == 0 || reply.VerifiedCount != reply.MatchedCount ||
            !VerifiedBrushes(request, reply))) return false;
        return true;
    }
    private static bool VerifiedBrushes(NativeStartStyleRequest request, NativeStartStyleReply reply)
    {
        if (reply.EffectiveBrushValues.ValueKind != JsonValueKind.Array || reply.EffectiveBrushValues.GetArrayLength() != reply.MatchedCount) return false;
        bool background = false, decoration = false;
        foreach (var slot in reply.EffectiveBrushValues.EnumerateArray())
        {
            if (slot.ValueKind != JsonValueKind.Object || !slot.TryGetProperty("owned", out var owned) || owned.ValueKind != JsonValueKind.True ||
                !slot.TryGetProperty("verified", out var verified) || verified.ValueKind != JsonValueKind.True ||
                !slot.TryGetProperty("effectiveOpacity", out var opacity) || opacity.ValueKind != JsonValueKind.Number || !opacity.TryGetDouble(out double value) ||
                !double.IsFinite(value) || value is < 0 or > 1 ||
                !slot.TryGetProperty("slot", out var name) || !slot.TryGetProperty("property", out var property) ||
                !slot.TryGetProperty("brushType", out var type)) return false;
            if (name.GetString() == "main-background" && !background && property.GetString() == "Background" && type.GetString() == "Windows.UI.Xaml.Media.AcrylicBrush")
            {
                background = true;
                if (request.Operation == "apply" && Math.Abs(value - request.BackgroundOpacity) > 0.000001) return false;
            }
            else if (name.GetString() == "background-overlay" && !decoration && property.GetString() == "Opacity" && type.GetString() == "decoration-element")
            { decoration = true; if (Math.Abs(value) > 0.000001) return false; }
            else return false;
        }
        return background;
    }
    internal static bool Restored(NativeStartStyleRequest request, NativeStartStyleReply reply, ulong minimumRoot = 0) =>
        request.Operation is "clear" or "stop" && Matches(request, reply, minimumRoot) && reply.HResult >= 0 && !reply.Applied &&
        reply.Phase == (request.Operation == "clear" ? "cleared" : "stopped") &&
        reply.RestoreOutcome.Complete;
}

internal readonly record struct NativeStartStyleProfile(string Level, double BackgroundOpacity, bool SystemOriginal = false)
{
    internal static NativeStartStyleProfile For(SurfaceTranslucency translucency, bool dark)
    {
        var material = (SolidColorBrush)new NativeWpfTheme(dark).MaterialBackground(translucency);
        return new(translucency == SurfaceTranslucency.High ? "high" : "medium", material.Color.A / 255d * material.Opacity,
            translucency == SurfaceTranslucency.Low);
    }
}

internal interface INativeWindowsStartStyleTransport : IAsyncDisposable
{
    string SessionEpoch { get; }
    event Action<NativeStartStyleReply>? StateChanged;
    event Action<Exception>? Faulted;
    Task<NativeStartStyleReply> Exchange(NativeStartStyleRequest request, CancellationToken cancellation);
}
