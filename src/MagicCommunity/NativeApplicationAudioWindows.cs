using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal static class NativeApplicationAudioWindows
{
    internal static JsonElement Find(NativeNotificationWindows history, NativeApplicationAudio.Identity app,
        JsonElement snapshot, Func<JsonElement, string>? windowAppId = null)
    {
        if (!NativeApplicationAudio.Valid(app)) throw new InvalidOperationException("应用音频身份已变化，请重新选择。");
        bool Matches(JsonElement window)
        {
            if (Text(window, "id").Length == 0 || !long.TryParse(Text(window, "hwnd"), NumberStyles.None, CultureInfo.InvariantCulture, out long hwnd) || hwnd <= 0) return false;
            if (app.PackageFamily.Length > 0) {
                string id = Text(window, "aumid");
                if (id.Length == 0 && windowAppId is not null) id = windowAppId(window);
                return app.Aumid.Equals(id, StringComparison.OrdinalIgnoreCase);
            }
            return NativeApplicationAudio.PathKey(Text(window, "executable")) == NativeApplicationAudio.PathKey(app.Executable) &&
                !ApplicationIconIdentity.DedicatedBrowserApp(app.Executable, Text(window, "aumid"));
        }
        // First restrict ownership, then reuse notification focus/MRU/minimized
        // ordering. A shared classic AUMID never overrides an executable mismatch.
        var rows = Array(snapshot, "windows").Take(512).Where(Matches).Select(w => {
            var row = JsonNode.Parse(w.GetRawText())!.AsObject();
            if (app.PackageFamily.Length > 0) row["aumid"] = app.Aumid; // Proven above, including the optional window property lookup.
            return (JsonNode?)row;
        }).ToArray();
        var filtered = JsonSerializer.SerializeToElement(new JsonObject { ["windows"] = new JsonArray(rows) });
        return history.Find(app.PackageFamily.Length > 0 ? app.Aumid : "", filtered, [app.Executable]);
    }
    internal static async Task Open(NativeNotificationWindows history, NativeApplicationAudio.Identity app,
        JsonElement snapshot, Func<JsonElement, Task> activate, Func<Task<bool>> restoreResident, Func<JsonElement, string>? windowAppId = null)
    {
        var window = Find(history, app, snapshot, windowAppId);
        if (window.ValueKind == JsonValueKind.Object) { await activate(window); return; }
        if (await restoreResident()) return;
        throw new InvalidOperationException("未找到此应用可用的已打开窗口，请先从应用或系统托盘打开已有窗口。");
    }
}
