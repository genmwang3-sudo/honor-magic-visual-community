using System.Globalization;
using System.IO;
using System.Text.Json;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

// Register metadata only. The existing bounded DesktopIcons STA does extraction
// on demand; the shell/UI thread never enumerates packages or reads the logo.
internal static class NotificationHintIcon
{
    internal static string Register(JsonElement data, IDictionary<string, ApplicationIconSource> assets)
    {
        string appId = Text(Object(data, "notification"), "appId");
        string origin = NotificationOrigin(Object(data, "notification"));
        if (appId.Length > 512 || appId.Any(char.IsControl) || (appId.Length == 0 && origin.Length == 0)) return "";
        foreach (var pair in assets)
        {
            var source = pair.Value;
            if (!source.Application) continue;
            if (origin.Length != 0)
            {
                if (source.Umid.Length != 0 && !appId.Equals(source.Umid, StringComparison.OrdinalIgnoreCase)) continue;
                if (origin.Equals(source.Executable, StringComparison.OrdinalIgnoreCase) ||
                    origin.Equals(source.Path, StringComparison.OrdinalIgnoreCase)) return pair.Key;
                continue; // An executable name alone cannot distinguish two installations.
            }
            if (appId.Equals(source.Umid, StringComparison.OrdinalIgnoreCase) ||
                Classic(appId, source.Executable) || Classic(appId, source.Path))
                return pair.Key; // Same identity and cache entry as the Dock.
        }
        if (assets.Count >= 256) return "";
        string key = "notification-app:" + appId;
        if (origin.Length != 0) key = OriginKey(appId, origin);
        assets[key] = new(key, origin, appId, origin, 0, true);
        return key;
    }

    // Renderer sees an opaque key. Repeated rows from one source share the same STA cache entry.
    internal static string OriginKey(string appId, string path) => "notification-origin:" +
        Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(
            System.Text.Encoding.UTF8.GetBytes(appId + "|" + path.ToUpperInvariant())));

    private static bool Classic(string appId, string executable) =>
        Path.IsPathFullyQualified(executable) &&
        Path.GetExtension(executable).Equals(".exe", StringComparison.OrdinalIgnoreCase) &&
        (appId.Equals(Path.GetFileName(executable), StringComparison.OrdinalIgnoreCase) ||
         appId.Equals(Path.GetFileNameWithoutExtension(executable), StringComparison.OrdinalIgnoreCase));

    internal static string Time(JsonElement notification)
    {
        if (!long.TryParse(Text(notification, "createdFileTime"), NumberStyles.None, CultureInfo.InvariantCulture, out long stamp) || stamp <= 0)
            return "";
        try { return DateTime.FromFileTimeUtc(stamp).ToLocalTime().ToString("HH:mm", CultureInfo.InvariantCulture); }
        catch (ArgumentOutOfRangeException) { return ""; }
    }
}
