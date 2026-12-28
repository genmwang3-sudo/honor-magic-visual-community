namespace MagicCommunity;

internal enum StartContextAction { Open = 10, PinDock, RunAs, OpenLocation, AppSettings, EditIcon, PinStart = 22, UnpinStart, CopyPath }

internal static class NativeAppsLayout
{
    // The main viewport fits up to 80 tiles and an expanded folder fits 24.
    // Bound the combined windows so headers and footer controls fit the popup budget.
    internal const int WindowCapacity = 96, FolderWindowCapacity = 64, OverscanBefore = 16;

    internal static string AdministratorTarget(StartApplication app)
    {
        if (app.Aumid.Contains('!')) return "";
        static bool CanElevate(string path) => WindowsStartSearch.IsLocalPath(path) &&
            (path.EndsWith(".exe", StringComparison.OrdinalIgnoreCase) || path.EndsWith(".lnk", StringComparison.OrdinalIgnoreCase));
        return CanElevate(app.Target) ? app.Target : CanElevate(app.Location) ? app.Location : "";
    }

    internal static string IconPath(StartApplication app) => app.Location.Length == 0 ? app.Target : app.Location;

    // Bare filenames with familiar extensions stay searchable. An explicit
    // HTTP(S) URL still works for domains such as example.md or example.zip.
    private static readonly HashSet<string> FileSuffixes = new(StringComparer.OrdinalIgnoreCase)
    {
        "bat", "cmd", "config", "cs", "css", "csv", "dll", "doc", "docx", "exe", "gif", "htm", "html", "ini", "jpeg", "jpg", "js", "json",
        "lnk", "log", "md", "msi", "pdf", "png", "ppt", "pptx", "py", "rar", "svg", "ts", "txt", "url", "webp", "xls", "xlsx", "xml", "zip"
    };

    internal static string? SearchQuery(string text)
    {
        var query = text.Trim();
        return query.Length is 0 or > 1024 || query.Any(char.IsControl) ? null : query;
    }

    internal static string? WindowsSearchUri(string text) =>
        SearchQuery(text) is { } query ? "search-ms:query=" + Uri.EscapeDataString(query) : null;

    internal static string? BrowserAddressUri(string text)
    {
        if (SearchQuery(text) is not { } query || query.Any(char.IsWhiteSpace) || query.Contains('\\')) return null;
        bool explicitAddress = query.StartsWith("https://", StringComparison.OrdinalIgnoreCase) ||
            query.StartsWith("http://", StringComparison.OrdinalIgnoreCase);
        int schemeMarker = query.IndexOf("://", StringComparison.Ordinal);
        if (!explicitAddress && (query.StartsWith('/') || schemeMarker >= 0 && query.IndexOfAny(['/', '?', '#']) == schemeMarker + 1))
            return null;
        if (!Uri.TryCreate(explicitAddress ? query : "https://" + query, UriKind.Absolute, out var uri) ||
            uri.UserInfo.Length != 0 || uri.HostNameType is not (UriHostNameType.Dns or UriHostNameType.IPv4 or UriHostNameType.IPv6))
            return null;
        if (explicitAddress) return uri.AbsoluteUri;
        if (uri.HostNameType != UriHostNameType.Dns) return null;

        string host;
        try { host = uri.IdnHost.TrimEnd('.'); }
        catch (UriFormatException) { return null; }
        var labels = host.Split('.');
        if (labels.Length < 2 ||
            labels.Any(label => label.Length is 0 or > 63 || label.StartsWith('-') || label.EndsWith('-') ||
                label.Any(c => c != '-' && !char.IsAsciiLetterOrDigit(c)))) return null;
        string suffix = labels[^1];
        return suffix.Length >= 2 && (suffix.All(char.IsAsciiLetter) || suffix.StartsWith("xn--", StringComparison.Ordinal)) &&
            !FileSuffixes.Contains(suffix) ? uri.AbsoluteUri : null;
    }

    internal static string? BrowserTargetUri(string text) =>
        BrowserAddressUri(text) ?? (SearchQuery(text) is { } query ? "https://www.bing.com/search?q=" + Uri.EscapeDataString(query) : null);

    internal static (int First, int Length) Window(int showing, int count, int capacity = WindowCapacity)
    {
        int length = Math.Min(count, capacity);
        int first = Math.Clamp(showing - OverscanBefore, 0, count - length);
        return (first, length);
    }
}
