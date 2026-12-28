using System.Globalization;
using System.IO;
using System.Text.Json;

namespace MagicCommunity;

// Counts user-perceived characters, including combining marks and emoji ZWJ
// sequences. Original titles/lyrics remain intact; only the toolbar projection
// and its preview use this limit.
internal static class NativeToolbarMusicWidth
{
    internal static readonly int[] Stops = [8, 12, 16, 20, 24, 32, 40, 60];
    internal const int DefaultLimit = 20;
    internal const int MaximumInputUnits = 1024;
    internal static bool ValidLimit(int value) => System.Array.IndexOf(Stops, value) >= 0;
    internal static bool ValidCustom(string? text)
    {
        if (text is null || text.Length > MaximumInputUnits || text.Any(char.IsControl)) return false;
        for (int i = 0; i < text.Length; ++i) {
            if (char.IsHighSurrogate(text[i])) { if (++i >= text.Length || !char.IsLowSurrogate(text[i])) return false; }
            else if (char.IsLowSurrogate(text[i])) return false;
        }
        return StringInfo.ParseCombiningCharacters(text).Length <= 60;
    }
    internal static string Display(string text, int limit)
    {
        if (!ValidLimit(limit)) limit = DefaultLimit;
        int[] starts = StringInfo.ParseCombiningCharacters(text);
        return starts.Length > limit ? text[..starts[limit]] + "…" : text;
    }
    internal static (int? Limit, bool? Auto) ReadOptions(JsonElement result)
    {
        int? limit = null; bool? auto = null;
        if (result.TryGetProperty("textLimit", out var value)) {
            if (value.ValueKind != JsonValueKind.Number || !value.TryGetInt32(out int count) || !ValidLimit(count)) throw new InvalidDataException("请选择有效的文字上限档位。");
            limit = count;
        }
        if (result.TryGetProperty("autoWidth", out value)) {
            if (value.ValueKind is not (JsonValueKind.True or JsonValueKind.False)) throw new InvalidDataException("文字宽度选项无效。");
            auto = value.GetBoolean();
        }
        return (limit, auto);
    }
}
