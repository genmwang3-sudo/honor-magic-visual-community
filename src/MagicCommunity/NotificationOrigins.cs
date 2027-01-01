using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.Win32;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

// Display metadata only. Never supply an activation target or change the identity
// used by Windows for opening, comparing or removing a notification.
internal sealed class NotificationOrigins
{
    internal sealed record Label(string Name, string? Icon = null);
    internal readonly record struct Key(uint Id, long Created, string AppId);
    private readonly Func<Key, Label?> lookup;
    private readonly Dictionary<Key, (Label? Result, long Until)> cache = new();
    private readonly object gate = new();
    private Task? pending;
    internal NotificationOrigins(Func<Key, Label?>? source = null) => lookup = source ?? Resolve;

    private static bool Missing(string name, string app) =>
        string.IsNullOrWhiteSpace(name) || name is "来源信息不可用" or "未知应用" or "未知来源" ||
        Guid.TryParse(name, out _) || (name == app && app.Contains('!'));

    private static bool Candidate(JsonElement item, out Key key)
    {
        key = default;
        string app = Text(item, "appId");
        if (app.Length > 512 || !Missing(Text(item, "appName"), app)) return false;
        string id = Text(item, "id"), time = Text(item, "createdFileTime");
        if (!id.StartsWith("notification:", StringComparison.Ordinal) || id.Length > 48 ||
            !long.TryParse(time, NumberStyles.None, CultureInfo.InvariantCulture, out var stamp) || stamp <= 0) return false;
        var rest = id.AsSpan(13);
        int colon = rest.IndexOf(':');
        if (colon <= 0 || !rest[(colon+1)..].SequenceEqual(time) ||
            !uint.TryParse(rest[..colon], NumberStyles.None, CultureInfo.InvariantCulture, out uint number)) return false;
        key = new(number, stamp, app);
        return true;
    }

    internal async Task<JsonElement> Enrich(JsonElement provider, CancellationToken token)
    {
        if (!Flag(provider,"available") || Text(provider,"access") != "allowed" ||
            !provider.TryGetProperty("notifications",out var items) || items.ValueKind != JsonValueKind.Array) return provider;
        List<(int Index, Key Key)>? missing = null;
        int index = 0;
        foreach (var item in items.EnumerateArray())
        {
            if (Candidate(item, out var key)) (missing ??= []).Add((index, key));
            if (++index >= 192) break;
        }
        if (missing is null) return provider;
        Task? work;
        lock (gate)
        {
            long now = Environment.TickCount64;
            if (pending?.IsCompleted != false)
            {
                var batch = missing.Select(m=>m.Key).Where(k=>!cache.TryGetValue(k,out var old) || now>=old.Until)
                    .Distinct().Take(8).ToArray();
                pending = batch.Length == 0 ? null : Task.Run(() => Fill(batch, token));
            }
            work = pending;
        }
        if (work != null)
        {
            try { await work.WaitAsync(TimeSpan.FromMilliseconds(45), token).ConfigureAwait(false); }
            catch (TimeoutException) { } // No waiting for a slow drive beyond this budget.
        }
        token.ThrowIfCancellationRequested();
        JsonObject? copy = null;
        foreach (var (i,key) in missing)
        {
            Label? label;
            lock (gate)
            {
                if (!cache.TryGetValue(key, out var hit) || hit.Until <= Environment.TickCount64) continue;
                label = hit.Result;
            }
            if (label is null) continue;
            copy ??= JsonNode.Parse(provider.GetRawText())!.AsObject();
            var row = copy["notifications"]![i]!.AsObject();
            row["appName"] = label.Name;
            if (label.Icon != null) row["originIconPath"] = label.Icon;
        }
        return copy is null ? provider : JsonSerializer.SerializeToElement(copy);
    }

    private void Fill(Key[] batch, CancellationToken token)
    {
        foreach (var key in batch)
        {
            if (token.IsCancellationRequested) return;
            Label? label = null;
            try { label = lookup(key); }
            catch (Exception ex) when (ex is not OutOfMemoryException) { /* Optional metadata only. */ }
            lock (gate)
            {
                if (cache.Count >= 192 && !cache.ContainsKey(key)) cache.Remove(cache.MinBy(pair=>pair.Value.Until).Key);
                cache[key] = (label, Environment.TickCount64 + (label is null ? 30_000 : 300_000));
            }
        }
    }

    private static bool ValidName(string? value) => !string.IsNullOrWhiteSpace(value) &&
        value.Length <= 128 && !value.StartsWith('@') && !value.StartsWith("ms-resource:",StringComparison.OrdinalIgnoreCase) &&
        !value.Any(c=>char.IsControl(c) || char.GetUnicodeCategory(c)==UnicodeCategory.Format) &&
        !Guid.TryParse(value,out _);

    private static readonly Dictionary<string, string> SchemeAliases = new(StringComparer.OrdinalIgnoreCase)
    {
        ["sslocal"] = "douyin-pc"
    };
    internal static string? ResolveSchemeAlias(string scheme) =>
        SchemeAliases.TryGetValue(scheme, out var alias) ? alias : null;

    private static Label? Resolve(Key key)
    {
        string app = key.AppId;
        if (app.Length > 0 && app.IndexOfAny(['\\','/','\0']) < 0)
        {
            using var entry = Registry.ClassesRoot.OpenSubKey(@"AppUserModelId\" + app);
            if (entry?.GetValue("DisplayName",null,RegistryValueOptions.DoNotExpandEnvironmentNames) is string title &&
                ValidName(title)) return new(title.Trim());
            if (Guid.TryParse(app,out _) && ResolveClsidServer(app) is {} clsidLabel) return clsidLabel;
            // A different known app may legitimately deep-link to a third party.
            if (!Guid.TryParse(app,out _)) return null;
        }
        var scheme = NotificationOriginLookup.TryGetScheme(key.Id,key.Created);
        if (scheme is null) return null;
        if (AssociatedApplication(scheme) is {} direct) return direct;
        return ResolveSchemeAlias(scheme) is {} alias ? AssociatedApplication(alias) : null;
    }

    private static Label? ResolveClsidServer(string guid)
    {
        foreach (var root in new[] { Registry.CurrentUser, Registry.LocalMachine })
        {
            using var server = root.OpenSubKey(@"Software\Classes\CLSID\" + guid + @"\LocalServer32");
            if (server?.GetValue("", null, RegistryValueOptions.DoNotExpandEnvironmentNames) is not string raw) continue;
            string? path = LocalHandler(raw + " %1");
            if (path is null) continue;
            if (LabelFromExecutable(path) is {} label) return label;
        }
        return null;
    }

    private static Label? LabelFromExecutable(string path)
    {
        if (new DriveInfo(path[..3]).DriveType != DriveType.Fixed || !File.Exists(path)) return null;
        var file = new FileInfo(path);
        for (FileSystemInfo? part = file; part != null; part = part is FileInfo f ? f.Directory : ((DirectoryInfo)part).Parent)
            if (part.Attributes.HasFlag(FileAttributes.ReparsePoint)) return null;
        var info = FileVersionInfo.GetVersionInfo(path);
        string? title = ValidName(info.ProductName) ? info.ProductName : info.FileDescription;
        return ValidName(title) ? new("关联应用 · " + title!.Trim(), path) : null;
    }

    internal static Label? AssociatedApplication(string scheme)
    {
        if (scheme.Length is < 2 or > 63 || !Uri.CheckSchemeName(scheme) ||
            scheme.ToLowerInvariant() is "http" or "https" or "file" or "ftp" or "mailto" or "shell" or "data" or "tel") return null;
        using var registered = Registry.ClassesRoot.OpenSubKey(scheme);
        if (registered?.GetValue("URL Protocol") is not string) return null;
        using var choice = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\Shell\Associations\UrlAssociations\"+scheme+@"\UserChoice");
        if (choice?.GetValue("ProgId") is string selected && !scheme.Equals(selected,StringComparison.OrdinalIgnoreCase)) return null;
        using var open = registered.OpenSubKey(@"shell\open\command");
        if (open is null || open.GetValue("DelegateExecute") != null ||
            open.GetValue("",null,RegistryValueOptions.DoNotExpandEnvironmentNames) is not string command) return null;
        string? path = LocalHandler(command);
        return path is null ? null : LabelFromExecutable(path);
    }

    internal static string? LocalHandler(string command)
    {
        // Accept only a direct executable with the URL as its sole argument
        // (optionally separated by the POSIX end-of-options marker "--").
        if (command.Length is < 10 or > 1024 || command.Any(char.IsControl)) return null;
        bool quoted = command[0]=='"';
        int end = quoted ? command.IndexOf('"',1) : command.IndexOf(' ');
        if (end < 4 || command[(end+(quoted?1:0))..].Trim() is not ("\"%1\"" or "%1" or "\"--\" \"%1\"" or "-- \"%1\"" or "-- %1")) return null;
        var path = command[(quoted?1:0)..end];
        if (!char.IsAsciiLetter(path[0]) || path[1]!=':' || path[2]!='\\' ||
            path.AsSpan(3).IndexOfAny(":/%\"".AsSpan())>=0 || !path.EndsWith(".exe",StringComparison.OrdinalIgnoreCase) ||
            Path.GetFullPath(path)!=path) return null;
        return Path.GetFileNameWithoutExtension(path).ToLowerInvariant() is
            "cmd" or "powershell" or "pwsh" or "explorer" or "rundll32" or "wscript" or "cscript" or "mshta" or
            "msedge" or "chrome" or "firefox" or "applicationframehost" or "dllhost" ? null : path;
    }
}
