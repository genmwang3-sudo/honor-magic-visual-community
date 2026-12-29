using System.IO;
using System.Text.Json;
namespace MagicCommunity;

internal sealed record DesktopStartSearchIntent(string Query, double X, double Y);

// Query-only card intent. No layout, process, URL, history or index is owned here.
internal static class NativeDesktopStartSearch
{
    internal const string CardType = "system.start-search";
    internal const string TriggerId = "__desktop-search-card";
    internal static bool Supports(int columns, int rows) => columns is >= 3 and <= 6 && rows == 1;
    internal static string RequireQuery(string text) =>
        NativeAppsLayout.SearchQuery(text) ?? throw new InvalidDataException("请输入至多 1024 个字符的搜索内容。");

    internal static DesktopStartSearchIntent Read(JsonElement request, string type, int columns, int rows,
        bool boardVisible, bool onCurrentPage, bool preview)
    {
        if (preview) throw new InvalidOperationException("隔离预览不会打开真实开始搜索。");
        if (type != CardType || !Supports(columns, rows) || !boardVisible || !onCurrentPage)
            throw new InvalidDataException("搜索卡片当前不可见或已变化。");
        if (!request.TryGetProperty("query", out var value) || value.ValueKind != JsonValueKind.String)
            throw new InvalidDataException("搜索内容无效。");
        string query = RequireQuery(value.GetString() ?? "");
        static double Coordinate(JsonElement source, string key)
        {
            if (!source.TryGetProperty(key, out var item) || item.ValueKind != JsonValueKind.Number ||
                !item.TryGetDouble(out double n) || !double.IsFinite(n) || Math.Abs(n) > 65536)
                throw new InvalidDataException("搜索卡片位置已变化。");
            return n;
        }
        return new(query, Coordinate(request, "x"), Coordinate(request, "y"));
    }

    internal static string? InitialQuery(JsonElement trigger)
    {
        if (trigger.ValueKind != JsonValueKind.Object ||
            !trigger.TryGetProperty("id", out var id) || id.ValueKind != JsonValueKind.String ||
            id.GetString() != TriggerId) return null;
        if (!trigger.TryGetProperty("desktopSearchQuery", out var query) || query.ValueKind != JsonValueKind.String)
            throw new InvalidDataException("搜索入口缺少有效查询。");
        return RequireQuery(query.GetString() ?? "");
    }
}
