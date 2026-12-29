using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace MagicCommunity;

// Core Audio identities are deliberately separate from GSMTC session/track IDs.
// A source groups the same verified application across processes and outputs.
internal static class NativeApplicationAudio
{
    internal const int MaximumSessions = 256, MaximumApplications = 64;
    internal const string DockPrefix = "audio-app:";
    internal sealed record Identity(string Key, string Executable, string Aumid, string Name, string PackageFamily = "");
    internal sealed record Name(string Executable, string Aumid, string Friendly);
    internal sealed record Instance(string Id, string DeviceId, uint Pid, string Created, bool Active, double? Peak);
    internal sealed record Source(Identity App, Instance[] Instances)
    {
        internal bool Active => Instances.Any(x => x.Active);
        internal int Outputs => Instances.Select(x => x.DeviceId).Distinct(StringComparer.Ordinal).Count();
        internal string Detail => "应用音频 · " + (Instances.Length == 0 ? "未检测到音频会话" : Active ? "音频会话活跃" : "音频会话未活跃") + (Outputs > 1 ? $" · {Outputs} 个输出" : "");
    }
    internal static string Text(JsonElement row, string key) => row.ValueKind == JsonValueKind.Object && row.TryGetProperty(key, out var value) && value.ValueKind == JsonValueKind.String ? value.GetString() ?? "" : "";
    internal static bool Flag(JsonElement row, string key) => row.ValueKind == JsonValueKind.Object && row.TryGetProperty(key, out var value) && value.ValueKind == JsonValueKind.True;
    internal static JsonElement[] Rows(JsonElement state) => state.ValueKind == JsonValueKind.Object && state.TryGetProperty("sessions", out var rows) && rows.ValueKind == JsonValueKind.Array ? rows.EnumerateArray().Take(MaximumSessions + 1).ToArray() : [];
    internal static string PathKey(string? value)
    {
        if (value is not { Length: > 0 and <= 4096 } || value.Any(char.IsControl) || value.StartsWith(@"\\", StringComparison.Ordinal) || !Path.IsPathFullyQualified(value) || !Path.GetExtension(value).Equals(".exe", StringComparison.OrdinalIgnoreCase)) return "";
        try { return Path.GetFullPath(value).TrimEnd(Path.DirectorySeparatorChar).ToUpperInvariant(); }
        catch (Exception error) when (error is ArgumentException or NotSupportedException or PathTooLongException) { return ""; }
    }
    private static bool ValidAumid(string? value) => value is { Length: <= 512 } && !value.Any(char.IsControl);
    internal static string Key(string? executable, string? aumid, string? packageFamily = "")
    {
        string path = PathKey(executable);
        if (path.Length == 0 || !ValidAumid(aumid) || packageFamily is null || packageFamily.Length > 256 || packageFamily.Any(char.IsControl)) return "";
        if (packageFamily.Length > 0 && !aumid!.StartsWith(packageFamily + "!", StringComparison.OrdinalIgnoreCase)) return "";
        string identity = packageFamily.Length > 0 ? "package:" + aumid!.ToUpperInvariant() : "path:" + path;
        return Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(identity)))[..32];
    }
    internal static bool Valid(Identity? value) => value is { Key: { Length: 32 }, Executable: not null, Aumid: not null, PackageFamily: not null, Name: { Length: > 0 and <= 256 } } && value.Key == Key(value.Executable, value.Aumid, value.PackageFamily) && !value.Name.Any(char.IsControl);
    internal static string Friendly(string executable, string aumid, string display, IEnumerable<Name> catalog, Func<string, string>? versionName = null, bool packaged = false)
    {
        string path = PathKey(executable), stem = Path.GetFileNameWithoutExtension(executable);
        bool Good(string? name) => name is { Length: > 0 and <= 256 } && !name.Any(char.IsControl) && !name.StartsWith('@') &&
            !name.Equals(stem, StringComparison.OrdinalIgnoreCase) && !name.Equals(Path.GetFileName(executable), StringComparison.OrdinalIgnoreCase);
        // AUMIDs take precedence, then exact normalized target paths. Ambiguity
        // never substitutes another application's name or a window/song title.
        var entries = catalog.Take(4096).Where(x => Good(x.Friendly)).ToArray();
        var matches = aumid.Length > 0 ? entries.Where(x => !string.IsNullOrEmpty(x.Aumid) && x.Aumid.Equals(aumid, StringComparison.OrdinalIgnoreCase) && (packaged || PathKey(x.Executable) == path)).ToArray() : [];
        if (matches.Length == 0) matches = entries.Where(x => PathKey(x.Executable) == path && path.Length > 0).ToArray();
        var names = matches.Select(x => x.Friendly).Distinct(StringComparer.Ordinal).Take(2).ToArray();
        if (names.Length == 1) return names[0];
        string version = versionName?.Invoke(executable) ?? "";
        if (Good(version)) return version;
        // Session display names may be track/window captions, not app identities.
        return "应用音频（" + Path.GetFileName(executable) + "）";
    }
    internal static Source[] Read(JsonElement state, IEnumerable<Name>? catalog = null, Func<string, string>? versionName = null, Func<string, string, string, bool, string>? resolveName = null)
    {
        if (!Flag(state, "available")) return [];
        var names = (catalog ?? []).Take(4096).ToArray();
        var groups = new Dictionary<string, (Identity App, List<Instance> Sessions)>(StringComparer.Ordinal);
        var seen = new HashSet<(string Device, string Session)>();
        foreach (var row in Rows(state).Take(MaximumSessions))
        {
            string executable = Text(row, "executable"), aumid = Text(row, "aumid"), family = Flag(row, "packageVerified") ? Text(row, "packageFamily") : "", key = Key(executable, aumid, family);
            string id = Text(row, "id"), device = Text(row, "deviceId"), born = Text(row, "processCreated");
            if (key.Length == 0 || id.Length is < 1 or > 4096 || device.Length is < 1 or > 4096 || !seen.Add((device, id)) ||
                !row.TryGetProperty("pid", out var pidValue) || (pidValue.ValueKind != JsonValueKind.Number || !pidValue.TryGetUInt32(out uint pid)) || pid == 0 ||
                !ulong.TryParse(born, NumberStyles.None, CultureInfo.InvariantCulture, out ulong created) || created == 0 || Flag(row, "ambiguousProcess")) continue;
            double? peak = row.TryGetProperty("peak", out var peakValue) && peakValue.ValueKind == JsonValueKind.Number && peakValue.TryGetDouble(out double p) && double.IsFinite(p) && p is >= 0 and <= 1 ? p : null;
            if (!groups.TryGetValue(key, out var group))
            {
                if (groups.Count >= MaximumApplications) continue;
                group = (new(key, executable, aumid, (resolveName?.Invoke(executable, aumid, Text(row, "displayName"), family.Length > 0) ?? Friendly(executable, aumid, Text(row, "displayName"), names, versionName, family.Length > 0)), family), []);
                groups.Add(key, group);
            }
            group.Sessions.Add(new(id, device, pid, born, Flag(row, "active"), peak));
        }
        return groups.Values.Select(x => new Source(x.App, x.Sessions.ToArray())).OrderByDescending(x => x.Active).ThenBy(x => x.App.Name, StringComparer.CurrentCulture).ToArray();
    }
    internal static string DockId(Identity app) => DockPrefix + app.Key;
    internal static bool Matches(JsonElement item, Identity app)
    {
        if (Text(item, "kind") != "application") return false;
        string aumid = Text(item, "aumid");
        if (app.PackageFamily.Length > 0) return app.Aumid.Equals(aumid, StringComparison.OrdinalIgnoreCase);
        // A classic audio source represents the executable, not one browser
        // tab/site. Do not adopt an existing dedicated site application's pin.
        if (ApplicationIconIdentity.DedicatedBrowserApp(app.Executable, aumid)) return false;
        return PathKey(Text(item, "target")) == PathKey(app.Executable) && PathKey(app.Executable).Length > 0;
    }
    internal static JsonObject DockApplication(Identity app)
    {
        if (!Valid(app)) throw new InvalidDataException("应用身份已变化，请重新选择。");
        return new() { ["id"] = DockId(app), ["kind"] = "application", ["displayName"] = app.Name, ["target"] = app.Executable, ["aumid"] = app.PackageFamily.Length > 0 ? app.Aumid : "", ["pinned"] = true, ["allowPin"] = true };
    }
    internal static JsonObject Card(Identity app, Source? current)
    {
        if (!Valid(app)) throw new InvalidDataException("保存的应用身份无效。");
        return new() {
            ["available"] = true, ["hasSession"] = true, ["hasMediaSession"] = false,
            ["sourceKind"] = "application-audio", ["applicationAudioPin"] = "application-audio:" + app.Key, ["id"] = "application-audio:" + app.Key,
            ["appId"] = app.PackageFamily.Length > 0 ? app.Aumid : app.Executable, ["applicationName"] = current?.App.Name ?? app.Name,
            ["title"] = current?.App.Name ?? app.Name, ["artist"] = current?.Detail ?? "应用音频 · 未检测到音频会话",
            ["trackId"] = "", ["status"] = 0, ["hasArtwork"] = false,
            ["durationMs"] = 0, ["positionMs"] = 0, ["canSeek"] = false,
            ["canPlay"] = false, ["canPause"] = false, ["canPrevious"] = false, ["canNext"] = false,
            ["audioSessionAvailable"] = current is not null, ["audioActive"] = current?.Active ?? false,
            ["audioOutputs"] = current?.Outputs ?? 0, ["lyricsText"] = ""
        };
    }
}
