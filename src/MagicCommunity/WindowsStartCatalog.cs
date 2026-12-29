using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace MagicCommunity;

internal sealed record StartApplication(string Id, string Name, string Target, string Aumid,
    string? TileArguments = null, bool Available = true, string Location = "", StartApplication[]? Children = null)
{
    internal string IconVersion { get; init; } = "";
    [System.Text.Json.Serialization.JsonIgnore] internal string ResolvedExecutable { get; init; } = "";
}

internal sealed record WindowsStartCatalog(StartApplication[] All, StartApplication[] SearchOnly,
    StartApplication[]? Pins, string? PinReadError, StartApplication[] ProgramFolders, StartApplication? Selection = null)
{
    internal static string Id(string identity) => "app:" +
        Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(identity.ToUpperInvariant())))[..32];

    // The opaque store's timestamp is only an invalidation hint. Unknown
    // storage layouts still refresh on the next open after the cache expires.
    internal static long LayoutStamp()
    {
        var state = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            @"Packages\Microsoft.Windows.StartMenuExperienceHost_cw5n1h2txyewy\LocalState");
        try {
            var files=Directory.EnumerateFiles(state,"start*.bin").Take(65).ToArray();
            return files.Length>64?0:files.Select(File.GetLastWriteTimeUtc).Select(time=>time.Ticks).DefaultIfEmpty().Max();
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return 0; }
    }
    private const int PinCacheBytes = 256 * 1024;
    private const int PinCacheEntries = 256;
    private sealed record SavedPin(StartApplication App, string IconVersion);
    private sealed record PinCache(long LayoutStamp, SavedPin[] Pins);

    internal static StartApplication[] ReadPinCache(string path, long stamp)
    {
        if (stamp == 0) return [];
        try
        {
            using var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
            if (file.Length > PinCacheBytes) return [];
            var cache = JsonSerializer.Deserialize<PinCache>(file);
            if (cache?.LayoutStamp != stamp || cache.Pins is not { Length: <= PinCacheEntries } ||
                cache.Pins.Any(pin => pin?.App?.Id is not { Length: 36 } ||
                    !pin.App.Id.StartsWith("app:", StringComparison.Ordinal) ||
                    pin.App is not { Target: not null, Aumid: not null, Location: not null, Children: null } ||
                    string.IsNullOrWhiteSpace(pin.App.Name)))
                return [];
            return cache.Pins.Select(pin => pin.App with { IconVersion = pin.IconVersion ?? "" }).ToArray();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException) { return []; }
    }

    internal static void SavePinCache(string path, long stamp, StartApplication[] pins)
    {
        if (stamp == 0 || pins.Length > PinCacheEntries) return;
        try
        {
            string json = JsonSerializer.Serialize(new PinCache(stamp, pins.Select(app => new SavedPin(app, app.IconVersion)).ToArray()));
            if (Encoding.UTF8.GetByteCount(json) <= PinCacheBytes) StateStore.AtomicWrite(path, json, null);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
    }

    // Windows PowerShell hosts the inbox StartLayout module even in a packaged process.
    private static async Task<JsonElement> ReadPinLayout(CancellationToken token)
    {
        string path = Path.Combine(Path.GetTempPath(), "MagicStart-" + Guid.NewGuid().ToString("N") + ".json");
        try
        {
            var info = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, @"WindowsPowerShell\v1.0\powershell.exe"))
            { UseShellExecute = false, CreateNoWindow = true };
            foreach (string arg in new[] { "-NoLogo", "-NoProfile", "-NonInteractive", "-Command",
                "$ErrorActionPreference='Stop'; StartLayout\\Export-StartLayout -Path $env:MAGIC_START_EXPORT" })
                info.ArgumentList.Add(arg);
            info.Environment["MAGIC_START_EXPORT"] = path;
            using var child = Process.Start(info) ?? throw new IOException("Windows 已固定列表导出未启动。");
            try { await child.WaitForExitAsync(token).ConfigureAwait(false); }
            catch (OperationCanceledException)
            {
                if (!child.HasExited) child.Kill();
                await child.WaitForExitAsync().ConfigureAwait(false);
                throw;
            }
            if (child.ExitCode != 0 || !File.Exists(path) || new FileInfo(path).Length > 2 * 1024 * 1024)
                throw new InvalidDataException("Windows 已固定列表导出失败。");
            // Some versions of the system module write a Unicode BOM.
            using var json = JsonDocument.Parse(File.ReadAllText(path));
            var list = json.RootElement.GetProperty("pinnedList");
            if (list.ValueKind != JsonValueKind.Array || list.GetArrayLength() > 4096)
                throw new InvalidDataException("Windows 已固定列表格式无效。");
            return list.Clone();
        }
        finally { if (File.Exists(path)) File.Delete(path); }
    }

    private static async Task<(JsonElement Pins, string? Error)> ExportPins(CancellationToken cancellation)
    {
        using var deadline = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        deadline.CancelAfter(TimeSpan.FromSeconds(12));
        try { return (await ReadPinLayout(deadline.Token).ConfigureAwait(false), null); }
        catch (Exception e) when (e is not OutOfMemoryException && !cancellation.IsCancellationRequested)
        { return (default, e.GetType().Name); }
    }

    internal static Task<WindowsStartCatalog> Read(CancellationToken cancellation)=>ReadCore(cancellation,null);
    internal static Task<WindowsStartCatalog> ReadForPin(string target,CancellationToken cancellation)=>ReadCore(cancellation,target);
    private static async Task<WindowsStartCatalog> ReadCore(CancellationToken cancellation,string? selectedTarget)
    {
        var pins = Task.Run(() => ExportPins(cancellation), cancellation);
        var done = new TaskCompletionSource<WindowsStartCatalog>(TaskCreationOptions.RunContinuationsAsynchronously);
        using var shellLimit = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        shellLimit.CancelAfter(TimeSpan.FromSeconds(16));
        var token = shellLimit.Token;
        var worker = new Thread(() => {
            try { done.TrySetResult(ReadShell(pins, token, selectedTarget)); }
            catch (Exception e) when (e is not OutOfMemoryException) { done.TrySetException(e); }
        }) { Name = "Magic Windows Start catalog", IsBackground = true };
        worker.SetApartmentState(ApartmentState.STA);
        worker.Start();
        return await done.Task.WaitAsync(token).ConfigureAwait(false);
    }

    // Explicit audio-source naming demand only. Reuse the catalog parser and
    // shortcut target cache, without exporting or changing Windows Start pins.
    internal static async Task<WindowsStartCatalog> ReadApplications(CancellationToken cancellation)
    {
        var done = new TaskCompletionSource<WindowsStartCatalog>(TaskCreationOptions.RunContinuationsAsynchronously);
        using var bound = CancellationTokenSource.CreateLinkedTokenSource(cancellation); bound.CancelAfter(TimeSpan.FromSeconds(16));
        var token = bound.Token;
        var emptyPins = Task.FromResult<(JsonElement Pins, string? Error)>((default, null));
        var worker = new Thread(() => {
            try { done.TrySetResult(ReadShell(emptyPins, token, audioNames: true)); }
            catch (Exception error) when (error is not OutOfMemoryException) { done.TrySetException(error); }
        }) { Name = "Magic audio application names", IsBackground = true };
        worker.SetApartmentState(ApartmentState.STA); worker.Start();
        return await done.Task.WaitAsync(token).ConfigureAwait(false);
    }

    private static void Release(object? value)
    {
        if (value is not null && Marshal.IsComObject(value)) Marshal.ReleaseComObject(value);
    }
    private static string Field(JsonElement obj, string name) =>
        obj.ValueKind == JsonValueKind.Object && obj.TryGetProperty(name, out var field) && field.ValueKind == JsonValueKind.String
            ? field.GetString() ?? "" : "";
    private static string Property(object item, string name)
    {
        try { return ((object?)((dynamic)item).ExtendedProperty(name)) as string ?? ""; }
        catch (COMException) { return ""; }
    }
    private static bool Local(string path) => path.Length > 0 && Path.IsPathFullyQualified(path) && !path.StartsWith(@"\\", StringComparison.Ordinal);
    private sealed record Link(string Id, string Target, string Arguments);
    private static Link ReadLink(object shell, string path)
    {
        if (!path.EndsWith(".lnk", StringComparison.OrdinalIgnoreCase)) return new("", path, "");
        object? folder = null, file = null;
        try
        {
            folder = ((dynamic)shell).NameSpace(Path.GetDirectoryName(path));
            if (folder is not null) file = ((dynamic)folder).ParseName(Path.GetFileName(path));
            return file is null ? new("", path, "") : new(Property(file, "System.AppUserModel.ID"),
                Property(file, "System.Link.TargetParsingPath"), Property(file, "System.Link.Arguments"));
        }
        catch (COMException) { return new("", path, ""); }
        finally { Release(file); Release(folder); }
    }

    private static WindowsStartCatalog ReadShell(Task<(JsonElement Pins, string? Error)> pinExport,
        CancellationToken token, string? selectedTarget = null, bool audioNames = false)
    {
        var byId = new Dictionary<string, StartApplication>(StringComparer.OrdinalIgnoreCase);
        var paths = new Dictionary<string, StartApplication>(StringComparer.OrdinalIgnoreCase);
        // Only match an executable and its *exact* arguments if the match is unique.
        var launches = new Dictionary<(string,string), StartApplication?>();
        var search = new List<StartApplication>();
        var pins = new List<StartApplication>();
        object? shell = null, folder = null, items = null;
        try
        {
            shell = Activator.CreateInstance(Type.GetTypeFromProgID("Shell.Application")!)!;
            folder = ((dynamic)shell).NameSpace("shell:AppsFolder") ?? throw new IOException("Windows 应用目录暂不可用。");
            items = ((dynamic)folder).Items();
            int count = Math.Min((int)((dynamic)items).Count, 8192);
            for (int n = 0; n < count; n++)
            {
                token.ThrowIfCancellationRequested();
                object? item = null;
                try
                {
                    item = ((dynamic)items).Item(n);
                    if (item is null) continue;
                    string path = ((object?)((dynamic)item).Path) as string ?? "";
                    string name = ((object?)((dynamic)item).Name) as string ?? "";
                    string aumid = Property(item, "System.AppUserModel.ID");
                    bool local = Local(path);
                    if (aumid.Length == 0 && !local && NativeJumpLists.ValidId(path) && !path.StartsWith("::")) aumid = path;
                    string key = aumid.Length == 0 ? path : aumid;
                    if (key.Length == 0) continue;
                    if (string.IsNullOrWhiteSpace(name)) name = Property(item, "System.ItemNameDisplay");
                    if (string.IsNullOrWhiteSpace(name)) name = local ? Path.GetFileNameWithoutExtension(path) : key;
                    name = string.IsNullOrWhiteSpace(name) ? key : name.Trim();
                    if (name.Length > 512) name = name[..(char.IsHighSurrogate(name[511]) ? 511 : 512)];
                    string target = Property(item, "System.Link.TargetParsingPath");
                    // AppsFolder paths are frequently AUMIDs, including ordinary
                    // desktop apps. Keep their launch identity separate from the
                    // registered local file used by Open file location.
                    string location = local ? path : Local(target) ? target : "";
                    var app = new StartApplication(Id(key), name, local ? path : "", aumid, Location: location) { ResolvedExecutable = Local(target) && target.EndsWith(".exe", StringComparison.OrdinalIgnoreCase) ? target : local && path.EndsWith(".exe", StringComparison.OrdinalIgnoreCase) ? path : "" };
                    byId.TryAdd(key, app);
                    app = byId[key];
                    if (local) paths[path] = app;
                    if (target.Length == 0 && local && !path.EndsWith(".lnk", StringComparison.OrdinalIgnoreCase)) target = path;
                    if (Local(target))
                    {
                        var launch = (target.ToUpperInvariant(), Property(item, "System.Link.Arguments"));
                        if (!launches.TryAdd(launch, app) && launches[launch]?.Id != app.Id) launches[launch] = null;
                    }
                }
                catch (COMException) { /* An entry can disappear while Windows enumerates it. */ }
                finally { Release(item); }
            }
            var all = byId.Values.OrderBy(x => x.Name, StringComparer.CurrentCultureIgnoreCase).ThenBy(x => x.Id).ToArray();
            StartApplication ResolvePath(string path)
            {
                if (paths.TryGetValue(path, out var exact)) return exact;
                var link = ReadLink(shell, path);
                if (byId.TryGetValue(link.Id, out var known))
                    return paths[path] = known with { Location = path, ResolvedExecutable = link.Target };
                if ((Local(link.Target) || DesktopStartPin.Virtual(link.Target)) &&
                    launches.TryGetValue((link.Target.ToUpperInvariant(), link.Arguments), out var match) && match is not null)
                    return paths[path] = match with { Location = path, ResolvedExecutable = link.Target };
                bool isFolder = Directory.Exists(path);
                bool isVirtual = DesktopStartPin.Virtual(path);
                string displayName = isVirtual ? "回收站" : isFolder ? new DirectoryInfo(path).Name : Path.GetFileNameWithoutExtension(path);
                var fallback = new StartApplication(Id(path), displayName, path, link.Id,
                    Available: isFolder || isVirtual || File.Exists(path), Location: path) { ResolvedExecutable = link.Target };
                paths[path] = fallback;
                if (Local(link.Target)||DesktopStartPin.Virtual(link.Target)) launches.TryAdd((link.Target.ToUpperInvariant(), link.Arguments), fallback);
                return fallback;
            }
            // Seed only the explicit command target into the existing exact
            // path/AUMID/argument resolver before resolving exported links.
            var selection=selectedTarget is null?null:ResolvePath(selectedTarget);
            var (pinList, pinError) = pinExport.WaitAsync(token).GetAwaiter().GetResult();
            if (pinList.ValueKind == JsonValueKind.Array) foreach (var pin in pinList.EnumerateArray())
            {
                token.ThrowIfCancellationRequested();
                string link = Environment.ExpandEnvironmentVariables(Field(pin, "desktopAppLink"));
                string id = Field(pin, "packagedAppId");
                if (id.Length == 0) id = Field(pin, "desktopAppId");
                if (pin.ValueKind == JsonValueKind.Object && pin.TryGetProperty("secondaryTile", out var tile) &&
                    NativeJumpLists.ValidId(Field(tile, "packagedAppId")) && Field(tile, "arguments").Length <= 8192)
                {
                    string appId = Field(tile, "packagedAppId"), args = Field(tile, "arguments"), name = Field(tile, "displayName").Trim();
                    pins.Add(new(Id(pin.GetRawText()), name.Length == 0 ? byId.GetValueOrDefault(appId)?.Name ?? appId : name,
                        "", appId, args) { IconVersion = byId.GetValueOrDefault(appId)?.IconVersion ?? "" });
                }
                else if (Local(link)) pins.Add(ResolvePath(link));
                else if (byId.TryGetValue(id, out var app)) pins.Add(app);
                else pins.Add(new(Id(pin.GetRawText()), id.Length > 0 ? id : "Windows 固定项", "", "", Available: false));
            }
            // Portable desktop utilities remain searchable, but never add another
            // tile to the unfiltered Windows All apps view.
            var seen = all.Select(a => a.Id).ToHashSet(StringComparer.Ordinal);
            foreach (string path in ApplicationSearchFiles.Read(new[] {
                Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
                Environment.GetFolderPath(Environment.SpecialFolder.CommonDesktopDirectory) }.Concat(audioNames ? new[] { Environment.GetFolderPath(Environment.SpecialFolder.Programs), Environment.GetFolderPath(Environment.SpecialFolder.CommonPrograms) } : []), token))
            {
                token.ThrowIfCancellationRequested();
                var app = ResolvePath(path);
                if (app.Available && seen.Add(app.Id)) search.Add(app);
            }
            var folders = StartMenuFolders.ReadPrograms([
                Environment.GetFolderPath(Environment.SpecialFolder.Programs),
                Environment.GetFolderPath(Environment.SpecialFolder.CommonPrograms)], ResolvePath, token);
            var iconVersions = new Dictionary<(string Target, string Aumid), string>();
            StartApplication ReadPinIconVersion(StartApplication app)
            {
                var source = (app.Target, app.Aumid);
                if (!iconVersions.TryGetValue(source, out var version))
                {
                    version = "";
                    if (app.Aumid.Length != 0)
                    {
                        object? item = null;
                        try
                        {
                            item = ((dynamic)folder).ParseName(app.Aumid);
                            if (item is not null) version = Property(item, "System.AppUserModel.PackageFullName");
                        }
                        catch (COMException) { }
                        finally { Release(item); }
                    }
                    if (Local(app.Target)) version += $"|{ApplicationIconSource.FileStamp(app.Target)}";
                    iconVersions.Add(source, version);
                }
                return app with { IconVersion = version };
            }
            // Shortcut resolution can enrich an AppsFolder entry after All
            // was captured. Reuse already-read targets, with no new Shell IO.
            var resolved = paths.Values.Where(app => app.ResolvedExecutable.Length > 0)
                .GroupBy(app => app.Id).ToDictionary(group => group.Key,
                    group => group.Select(app => app.ResolvedExecutable).Distinct(StringComparer.OrdinalIgnoreCase).Take(2).ToArray());
            StartApplication AudioIdentity(StartApplication app) => app.ResolvedExecutable.Length == 0 &&
                resolved.TryGetValue(app.Id, out var candidates) && candidates.Length == 1 ? app with { ResolvedExecutable = candidates[0] } : app;
            StartApplication ReusePinIconVersion(StartApplication app) =>
                iconVersions.TryGetValue((app.Target, app.Aumid), out var version) && app.IconVersion != version
                    ? app with { IconVersion = version } : app;

            // Use the same version for the same icon in both the pinned grid
            // and All apps, with all file metadata read off the popup path.
            var pinned = pinError is null ? pins.Select(ReadPinIconVersion).ToArray() : null;
            if (selection is not null && pinned is not null)
                selection = pinned.FirstOrDefault(pin => pin.Id == selection.Id) ?? selection;
            return new(all.Select(AudioIdentity).Select(ReusePinIconVersion).ToArray(), search.Select(ReusePinIconVersion).ToArray(),
                pinned, pinError, folders, selection);
        }
        finally { Release(items); Release(folder); Release(shell); }
    }
}
