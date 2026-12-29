using System.IO;
using System.Text.Json;
namespace MagicCommunity;

// A community-only override. An absent value continues to inherit the Windows
// display preference in the renderer; this class never opens the registry.
internal sealed class NativeClockPreferences
{
    internal const string Key = "communityClockSeconds";
    private readonly object gate = new();
    private readonly string path;
    private readonly Action<string, string, string?> write;
    private bool? seconds;
    private bool future;
    internal NativeClockPreferences(string directory, Action<string, string, string?> write)
    {
        path = Path.Combine(directory, "clock-preferences.json"); this.write = write;
        try
        {
            if (!File.Exists(path)) return;
            if (new FileInfo(path).Length > 4096) { future = true; return; }
            using var doc = JsonDocument.Parse(File.ReadAllText(path));
            var root = doc.RootElement;
            if (root.ValueKind != JsonValueKind.Object || !root.TryGetProperty("schema", out var schema) ||
                schema.ValueKind != JsonValueKind.Number || !schema.TryGetInt32(out int version) || version != 1) { future = true; return; }
            if (root.TryGetProperty("showSeconds", out var value) && value.ValueKind is JsonValueKind.True or JsonValueKind.False)
                seconds = value.GetBoolean();
            else future = true;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) { future = true; }
    }
    internal bool? ShowSeconds { get { lock (gate) return seconds; } }
    internal void Set(bool value)
    {
        lock (gate)
        {
            if (future) throw new InvalidDataException("时钟偏好无法安全读取，原文件已保留。");
            if (seconds == value) return;
            write(path, JsonSerializer.Serialize(new { schema = 1, showSeconds = value }), path + ".bak");
            seconds = value;
        }
    }
}
