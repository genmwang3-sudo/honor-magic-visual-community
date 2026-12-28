using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace MagicCommunity;

internal static class NativeStartPopupBudget
{
    internal const int MaximumBytes = 196608, MaximumIcons = 18, MaximumPngBytes = 65536;
    internal readonly record struct Icon(string? Uri, string? Identity);
    private static int Bytes(JsonNode value) => Encoding.UTF8.GetByteCount(value.ToJsonString());

    internal static JsonElement Warm(JsonElement source, Func<string, Icon> cached)
    {
        if (System.Runtime.InteropServices.JsonMarshal.GetRawUtf8Value(source).Length > MaximumBytes)
            throw new InvalidDataException("Base Start popup exceeds its data limit.");
        var node = JsonObject.Create(source)!;
        if (node["rows"] is not JsonArray rows) return source.Clone();
        var first = rows.OfType<JsonObject>().Where(row => row["id"]?.GetValue<string>().StartsWith("app:", StringComparison.Ordinal) == true).Take(MaximumIcons).ToArray();
        foreach (var row in first) row.Remove("iconPng");
        int bytes = Bytes(node), pngBudget = MaximumPngBytes;
        // Canonical escaping may grow an otherwise valid original payload.
        // Keep that original usable rather than failing an optional warmup.
        if (bytes > MaximumBytes) return source.Clone();
        foreach (var row in first)
        {
            var icon = cached(row["id"]!.GetValue<string>());
            bool Try(string key, string value)
            {
                int before = Bytes(row);
                bool present = row.TryGetPropertyValue(key, out var previous);
                row[key] = value;
                int delta = Bytes(row) - before;
                if (bytes + delta <= MaximumBytes) { bytes += delta; return true; }
                if (present) row[key] = previous; else row.Remove(key);
                return false;
            }
            if (!string.IsNullOrEmpty(icon.Identity)) Try("iconExecutable", icon.Identity);
            if (icon.Uri is { } uri && uri.StartsWith("data:image/png;base64,", StringComparison.Ordinal))
            {
                string png = uri[22..];
                if (png.Length <= pngBudget && Try("iconPng", png)) pngBudget -= png.Length;
            }
        }
        var result = JsonSerializer.SerializeToElement(node);
        return System.Runtime.InteropServices.JsonMarshal.GetRawUtf8Value(result).Length <= MaximumBytes ? result : source.Clone();
    }
}
