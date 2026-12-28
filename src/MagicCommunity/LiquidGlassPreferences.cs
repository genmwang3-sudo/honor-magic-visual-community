using System.Text.Json;
using System.Text.Json.Serialization;

namespace MagicCommunity;

[JsonConverter(typeof(LiquidGlassPreferencesJsonConverter))]
public sealed class LiquidGlassPreferences
{
    // r8 keeps tuning values, but old preferences and new writes must stay off.
    // The renderer and permission dialog also guard stale inputs in liquid-glass-availability.h.
    internal static bool Available => false;
    private bool enabled;
    public bool Enabled { get => enabled; set => enabled = Available && value; }
    public int Refraction { get; set; } = 45;
    public double EdgeWidth { get; set; } = 18;
    public double Blur { get; set; } = 12;
    public int Highlight { get; set; } = 55;

    internal void Normalize()
    {
        Refraction = Math.Clamp(Refraction, 0, 100);
        EdgeWidth = double.IsFinite(EdgeWidth) ? Math.Clamp(EdgeWidth, 1, 40) : 18;
        Blur = double.IsFinite(Blur) ? Math.Clamp(Blur, 0, 40) : 12;
        Highlight = Math.Clamp(Highlight, 0, 100);
    }

    internal bool SameAs(LiquidGlassPreferences? other) => other is not null &&
        Enabled == other.Enabled && Refraction == other.Refraction &&
        EdgeWidth == other.EdgeWidth && Blur == other.Blur && Highlight == other.Highlight;

    internal LiquidGlassPreferences Snapshot()
    {
        var value = new LiquidGlassPreferences
        {
            Enabled = Enabled, Refraction = Refraction, EdgeWidth = EdgeWidth, Blur = Blur, Highlight = Highlight
        };
        value.Normalize();
        return value;
    }
}

// A malformed new block must not discard unrelated legacy appearance settings.
// Canonical field names are identical on disk and on the CamelCase native wire.
internal sealed class LiquidGlassPreferencesJsonConverter : JsonConverter<LiquidGlassPreferences>
{
    public LiquidGlassPreferencesJsonConverter() { }
    public override bool HandleNull => true;
    public override LiquidGlassPreferences Read(ref Utf8JsonReader reader, Type type, JsonSerializerOptions options)
    {
        using var document = JsonDocument.ParseValue(ref reader);
        var value = new LiquidGlassPreferences();
        if (document.RootElement.ValueKind != JsonValueKind.Object) return value;
        foreach (var property in document.RootElement.EnumerateObject())
        {
            var item = property.Value;
            if (property.Name.Equals("enabled", StringComparison.OrdinalIgnoreCase))
                value.Enabled = item.ValueKind is JsonValueKind.True;
            else if (property.Name.Equals("refraction", StringComparison.OrdinalIgnoreCase))
                value.Refraction = item.ValueKind == JsonValueKind.Number && item.TryGetInt32(out int refraction) ? refraction : 45;
            else if (property.Name.Equals("edgeWidth", StringComparison.OrdinalIgnoreCase))
                value.EdgeWidth = item.ValueKind == JsonValueKind.Number && item.TryGetDouble(out double edgeWidth) ? edgeWidth : 18;
            else if (property.Name.Equals("blur", StringComparison.OrdinalIgnoreCase))
                value.Blur = item.ValueKind == JsonValueKind.Number && item.TryGetDouble(out double blur) ? blur : 12;
            else if (property.Name.Equals("highlight", StringComparison.OrdinalIgnoreCase))
                value.Highlight = item.ValueKind == JsonValueKind.Number && item.TryGetInt32(out int highlight) ? highlight : 55;
        }
        value.Normalize();
        return value;
    }

    public override void Write(Utf8JsonWriter writer, LiquidGlassPreferences value, JsonSerializerOptions options)
    {
        var normalized = value?.Snapshot() ?? new();
        writer.WriteStartObject();
        writer.WriteBoolean("enabled", normalized.Enabled);
        writer.WriteNumber("refraction", normalized.Refraction);
        writer.WriteNumber("edgeWidth", normalized.EdgeWidth);
        writer.WriteNumber("blur", normalized.Blur);
        writer.WriteNumber("highlight", normalized.Highlight);
        writer.WriteEndObject();
    }
}
