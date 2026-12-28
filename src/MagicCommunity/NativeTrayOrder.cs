using System.IO;
using System.Text.Json;

namespace MagicCommunity;

internal static class NativeTrayView
{
    internal static bool Read(JsonElement preferences) =>
        preferences.ValueKind == JsonValueKind.Object && preferences.TryGetProperty("listView", out var mode) &&
        mode.ValueKind == JsonValueKind.True;

    internal static string Serialize(Dictionary<string, bool> promoted, List<string> order,
        Dictionary<string, bool> lowerMenu, bool listView) =>
        JsonSerializer.Serialize(new { promoted, order, lowerMenu, listView });
}

internal static class NativeTrayOrder
{
    // Destination is an offered icon, never an arbitrary persisted index. The
    // renderer says which side of it matches its fixed-slot insertion preview.
    internal static List<string> Move(IReadOnlyList<string> order, string source, string destination, bool after)
    {
        if (order.Count > 256 || order.Any(string.IsNullOrEmpty) || order.Distinct(StringComparer.Ordinal).Count() != order.Count ||
            !order.Contains(source, StringComparer.Ordinal) || !order.Contains(destination, StringComparer.Ordinal))
            throw new InvalidDataException("Tray reorder target expired.");
        var next = order.ToList();
        if (source == destination) return next;
        next.Remove(source);
        next.Insert(next.IndexOf(destination) + (after ? 1 : 0), source);
        return next;
    }
}
