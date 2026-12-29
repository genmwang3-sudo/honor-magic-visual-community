using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal static class NativeDockPin
{
    internal const string DisplaysPreference = "dockPinnedDisplays";

    // Multiple physical targets can share one logical Windows desktop in clone
    // mode. Only distinct desktop origins can reserve independent work areas.
    internal static JsonElement[] Targets(IEnumerable<JsonElement> screens) => screens
        .Where(screen => Text(screen, "dockPinKey").Length > 0)
        .Where(screen =>
        {
            var rect = Object(screen, "rect");
            return Number(rect, "right") > Number(rect, "left") && Number(rect, "bottom") > Number(rect, "top");
        })
        .OrderByDescending(screen => Flag(screen, "primary"))
        .ThenBy(screen => Number(Object(screen, "rect"), "left"))
        .ThenBy(screen => Number(Object(screen, "rect"), "top"))
        .DistinctBy(screen =>
        {
            var rect = Object(screen, "rect");
            return (Number(rect, "left"), Number(rect, "top"));
        })
        .DistinctBy(screen => Text(screen, "dockPinKey"), StringComparer.OrdinalIgnoreCase)
        .ToArray();

    internal static HashSet<string> Read(JsonElement preferences, IReadOnlyList<JsonElement> targets)
    {
        if (preferences.ValueKind == JsonValueKind.Object && preferences.TryGetProperty(DisplaysPreference, out var keys)
            && keys.ValueKind == JsonValueKind.Array)
            return keys.EnumerateArray().Select(value => value.GetString()!).ToHashSet(StringComparer.OrdinalIgnoreCase);

        // An older global pin carries over to the primary logical screen only.
        var saved = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        if (Flag(preferences, NativeSystemBarDefaults.DockPinnedPreference) && targets.Count > 0)
            saved.Add(Text(targets[0], "dockPinKey"));
        return saved;
    }

    internal static bool Change(HashSet<string> saved, IEnumerable<string> targetKeys, bool? requested)
    {
        var keys = targetKeys.ToArray();
        bool pin = requested ?? !keys.All(saved.Contains);
        foreach (string key in keys)
            if (pin) saved.Add(key);
            else saved.Remove(key);
        return pin;
    }

    internal static JsonArray Write(HashSet<string> keys) =>
        new(keys.Order(StringComparer.OrdinalIgnoreCase).Select(key => (JsonNode?)JsonValue.Create(key)).ToArray());
}
