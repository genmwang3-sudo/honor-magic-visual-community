using System.IO;
using System.Text.Json;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private async Task AdjustToolbarVolumeWheel(JsonElement offered, JsonElement command)
    {
        double steps = Number(command, "steps", double.NaN);
        if (Text(offered, "nativeModule") != "magic.audio" || Text(offered, "nativeSurface") != "toolbar" ||
            Text(offered, "type") != "Plugin" || !Flag(offered, "enabled") || !Flag(offered, "actionAvailable") ||
            !double.IsFinite(steps) || steps == 0 || steps != Math.Truncate(steps) || Math.Abs(steps) > 274)
            throw new InvalidDataException("音量滚轮入口已变化，请重试。");

        // Read on this gesture, not from the potentially older presentation snapshot.
        // Commands are awaited by the existing single reader. No key injection or
        // extra OSD: audio-action owns the usual endpoint feedback context.
        var audio = await backend.Request("audio-read", new { }, stop.Token);
        string device = Text(audio, "defaultDeviceId");
        double current = Number(audio, "volume", double.NaN);
        if (!Flag(audio, "available") || device.Length == 0 || !double.IsFinite(current) || current is < 0 or > 1)
            throw new InvalidOperationException("音频设备暂不可用。");
        await SetRange(Backend("audio-action", new { action = "set-volume", deviceId = device }, "value"),
            Math.Clamp(current + steps * .02, 0, 1));
    }
}
