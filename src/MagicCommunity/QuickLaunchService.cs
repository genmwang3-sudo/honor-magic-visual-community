using System.Collections.Concurrent;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

internal sealed record QuickLaunchEntry(
    string Id,
    string Name,
    string Subtitle,
    string Target,
    string Kind,
    string FullPinyin,
    string Initials,
    bool Pinned,
    int UseCount,
    long LastUsedUnix,
    string Arguments = ""
);

internal sealed class QuickLaunchRule
{
    public string Name { get; set; } = "";
    public string Pattern { get; set; } = "";
    public string Action { get; set; } = "";
    public string Arguments { get; set; } = "";
}

internal sealed class QuickLaunchUsage
{
    public int Count { get; set; }
    public long LastUsedUnix { get; set; }
}

internal sealed class QuickLaunchStoreData
{
    public int SchemaVersion { get; set; } = 1;
    public List<string> PinnedIds { get; set; } = [];
    public Dictionary<string, QuickLaunchUsage> Usage { get; set; } = new(StringComparer.OrdinalIgnoreCase);
    public List<QuickLaunchRule> CustomRules { get; set; } = [];
}

internal sealed class QuickLaunchService
{
    private const int MaxCachedIcons = 96;
    private readonly string storePath;
    private readonly object gate = new();
    private QuickLaunchStoreData store = new();
    private List<QuickLaunchEntry> apps = [];
    private readonly ConcurrentDictionary<string, ImageSource?> iconCache = new(StringComparer.OrdinalIgnoreCase);
    private readonly bool includeBuiltins;
    private bool scanning;
    private volatile bool initialScanTriggered;

    internal int TotalAppCount
    {
        get { lock (gate) return apps.Count + (includeBuiltins ? 2 : 0); }
    }

    internal QuickLaunchService(string root, bool scanImmediately = true, bool includeBuiltins = true)
    {
        this.includeBuiltins = includeBuiltins;
        storePath = Path.Combine(root, "data", "quick-launch.json");
        LoadStore();
        if (scanImmediately)
        {
            _ = Task.Run(async () =>
            {
                await Task.Delay(4000).ConfigureAwait(false);
                EnsureLoaded();
            });
        }
    }

    internal void EnsureLoaded()
    {
        if (initialScanTriggered) return;
        initialScanTriggered = true;
        ReloadApps();
    }

    internal void TrimCaches() => iconCache.Clear();

    internal static QuickLaunchService CreateForTest(string root, IEnumerable<(string Id, string Name, string Target)> fixtures)
    {
        var svc = new QuickLaunchService(root, scanImmediately: false, includeBuiltins: false);
        lock (svc.gate)
        {
            svc.apps = fixtures.Select(f =>
            {
                var (full, init) = ChinesePinyin.ToPinyin(f.Name);
                return new QuickLaunchEntry(f.Id, f.Name, f.Target, f.Target, "app", full, init, false, 0, 0);
            }).ToList();
        }
        return svc;
    }

    private void LoadStore()
    {
        try
        {
            if (!File.Exists(storePath)) return;
            var loaded = JsonSerializer.Deserialize<QuickLaunchStoreData>(File.ReadAllText(storePath));
            if (loaded is not null)
            {
                loaded.PinnedIds ??= [];
                loaded.Usage ??= new(StringComparer.OrdinalIgnoreCase);
                loaded.CustomRules ??= [];
                store = loaded;
            }
        }
        catch { store = new(); }
    }

    private void SaveStore()
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(storePath)!);
            StateStore.AtomicWrite(storePath, JsonSerializer.Serialize(store, StateStore.Json), null);
        }
        catch { }
    }

    internal void ReloadApps()
    {
        lock (gate) { if (scanning) return; scanning = true; }
        Task.Run(() =>
        {
            try
            {
                var scanned = ScanInstalledApps();
                lock (gate) { apps = scanned; }
            }
            catch { }
            finally { lock (gate) { scanning = false; } }
        });
    }

    private static List<QuickLaunchEntry> ScanInstalledApps()
    {
        var result = new Dictionary<string, QuickLaunchEntry>(StringComparer.OrdinalIgnoreCase);
        var roots = new[]
        {
            Environment.GetFolderPath(Environment.SpecialFolder.Programs),
            Environment.GetFolderPath(Environment.SpecialFolder.CommonPrograms),
            Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
            Environment.GetFolderPath(Environment.SpecialFolder.CommonDesktopDirectory)
        }.Where(p => !string.IsNullOrWhiteSpace(p) && Directory.Exists(p)).Distinct(StringComparer.OrdinalIgnoreCase);

        foreach (string dir in roots)
        {
            IEnumerable<string> files;
            try
            {
                files = Directory.EnumerateFiles(dir, "*.*", new EnumerationOptions
                {
                    RecurseSubdirectories = true,
                    MaxRecursionDepth = 4,
                    IgnoreInaccessible = true
                });
            }
            catch { continue; }

            foreach (string file in files)
            {
                string ext = Path.GetExtension(file).ToLowerInvariant();
                if (ext is not (".lnk" or ".url" or ".appref-ms")) continue;
                string name = Path.GetFileNameWithoutExtension(file).Trim();
                if (name.Length == 0) continue;
                string lower = name.ToLowerInvariant();
                if (lower.Contains("uninstall") || lower.Contains("卸载") || lower.Contains("help") || lower.Contains("readme") || lower.Contains("网站")) continue;
                if (result.ContainsKey(name)) continue;
                var (full, initials) = ChinesePinyin.ToPinyin(name);
                string folder = Path.GetFileName(Path.GetDirectoryName(file) ?? "");
                result[name] = new QuickLaunchEntry(
                    Id: "app:" + name.ToLowerInvariant(),
                    Name: name,
                    Subtitle: string.IsNullOrEmpty(folder) ? file : folder,
                    Target: file,
                    Kind: "app",
                    FullPinyin: full,
                    Initials: initials,
                    Pinned: false,
                    UseCount: 0,
                    LastUsedUnix: 0);
                if (result.Count >= 600) break;
            }
        }

        // Reuse the existing WindowsStartCatalog pipeline to merge UWP/Store apps without duplicates.
        try
        {
            using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(10));
            var catalog = WindowsStartCatalog.ReadApplications(cts.Token).GetAwaiter().GetResult();
            foreach (var item in catalog.All)
            {
                if (string.IsNullOrWhiteSpace(item.Name) || string.IsNullOrWhiteSpace(item.Aumid)) continue;
                string name = item.Name.Trim();
                if (result.ContainsKey(name)) continue;
                var (full, initials) = ChinesePinyin.ToPinyin(name);
                result[name] = new QuickLaunchEntry(
                    Id: "uwp:" + item.Aumid.ToLowerInvariant(),
                    Name: name,
                    Subtitle: "应用商店应用",
                    Target: item.Aumid,
                    Kind: "uwp",
                    FullPinyin: full,
                    Initials: initials,
                    Pinned: false,
                    UseCount: 0,
                    LastUsedUnix: 0);
                if (result.Count >= 700) break;
            }
        }
        catch { }

        return result.Values.OrderBy(a => a.Name, StringComparer.OrdinalIgnoreCase).ToList();
    }

    internal List<QuickLaunchEntry> Search(string query, int limit = 24)
    {
        string q = (query ?? "").Trim();
        var scored = new List<(int Score, QuickLaunchEntry Entry)>();

        if (q.Length > 0)
        {
            if (TryEvaluateMath(q, out double value))
            {
                string formatted = value.ToString("G12", CultureInfo.InvariantCulture);
                scored.Add((10000, new QuickLaunchEntry("calc:" + q, formatted, "回车复制计算结果 · " + q, formatted, "calc", "", "", false, 0, 0)));
            }
            if (Uri.TryCreate(q, UriKind.Absolute, out var uri) && uri.Scheme is "http" or "https")
            {
                scored.Add((9500, new QuickLaunchEntry("url:" + q, q, "在默认浏览器打开链接", q, "url", "", "", false, 0, 0)));
            }
        }

        List<QuickLaunchEntry> snapshot;
        HashSet<string> pinned;
        Dictionary<string, QuickLaunchUsage> usage;
        List<QuickLaunchRule> rules;
        lock (gate)
        {
            snapshot = apps;
            pinned = new HashSet<string>(store.PinnedIds, StringComparer.OrdinalIgnoreCase);
            usage = new Dictionary<string, QuickLaunchUsage>(store.Usage, StringComparer.OrdinalIgnoreCase);
            rules = store.CustomRules.ToList();
        }

        if (q.Length > 0)
        {
            foreach (var rule in rules)
            {
                if (string.IsNullOrWhiteSpace(rule.Pattern) || string.IsNullOrWhiteSpace(rule.Action)) continue;
                try
                {
                    var match = Regex.Match(q, rule.Pattern, RegexOptions.IgnoreCase | RegexOptions.CultureInvariant, TimeSpan.FromMilliseconds(100));
                    if (!match.Success) continue;
                    string action = match.Result(rule.Action);
                    string args = string.IsNullOrEmpty(rule.Arguments) ? "" : match.Result(rule.Arguments);
                    scored.Add((9000, new QuickLaunchEntry("rule:" + rule.Name, string.IsNullOrWhiteSpace(rule.Name) ? action : rule.Name, action, action, "rule", "", "", false, 0, 0, args)));
                }
                catch { }
            }
        }

        if (includeBuiltins)
        {
            QuickLaunchEntry[] builtins =
            [
                new("builtin:settings", "设置", "打开 Magic 视界社区版设置", "settings", "builtin", "shezhi settings", "sz", false, 0, 0),
                new("builtin:clipboard", "剪贴板", "查看与搜索剪贴板历史", "clipboard", "builtin", "jiantieban clipboard cb", "jtb", false, 0, 0),
                new("builtin:clean-memory", "清理内存", "立即执行系统与桌面工作集清理", "clean-memory", "builtin", "qinglineicun memory clean neicun", "qlnc", false, 0, 0),
                new("builtin:toggle-theme", "切换深浅色", "在深色与浅色模式间切换", "toggle-theme", "builtin", "qiehuanshenqianse shense qianse dark light theme", "qhsqs", false, 0, 0),
                new("builtin:appearance", "外观与液态玻璃", "打开外观、液态玻璃与悬浮顶栏设置", "appearance", "builtin", "waiguan yetai boli liquid glass", "wg", false, 0, 0),
                new("builtin:power", "内存治理与省电", "打开内存服务与定时清理设置", "power", "builtin", "neicunzhili shengdian power", "nczl", false, 0, 0)
            ];
            foreach (var b in builtins)
            {
                if (q.Length == 0 && b.Target is not ("settings" or "clipboard")) continue;
                bool isPinned = pinned.Contains(b.Id);
                usage.TryGetValue(b.Id, out var u);
                int matchScore = ChinesePinyin.Score(q, b.Name, b.FullPinyin, b.Initials, b.Subtitle);
                if (q.Length > 0 && matchScore <= 0) continue;
                int baseRank = q.Length == 0 ? (b.Target == "settings" ? 900 : 850) : matchScore + 320;
                scored.Add((baseRank + (isPinned ? 5000 : 0) + Math.Min(400, (u?.Count ?? 0) * 25),
                    b with { Pinned = isPinned, UseCount = u?.Count ?? 0, LastUsedUnix = u?.LastUsedUnix ?? 0 }));
            }
        }

        foreach (var app in snapshot)
        {
            bool isPinned = pinned.Contains(app.Id);
            usage.TryGetValue(app.Id, out var u);
            int count = u?.Count ?? 0;
            long lastUsed = u?.LastUsedUnix ?? 0;
            var enriched = app with { Pinned = isPinned, UseCount = count, LastUsedUnix = lastUsed };

            int matchScore = ChinesePinyin.Score(q, app.Name, app.FullPinyin, app.Initials, app.Subtitle);
            if (q.Length > 0 && matchScore <= 0) continue;
            int rank = matchScore + (isPinned ? 5000 : 0) + Math.Min(400, count * 25);
            scored.Add((rank, enriched));
        }

        return scored
            .OrderByDescending(x => x.Score)
            .ThenByDescending(x => x.Entry.LastUsedUnix)
            .ThenBy(x => x.Entry.Name, StringComparer.OrdinalIgnoreCase)
            .Take(limit)
            .Select(x => x.Entry)
            .ToList();
    }

    internal void RecordUse(string id)
    {
        lock (gate)
        {
            store.Usage.TryGetValue(id, out var u);
            store.Usage[id] = new QuickLaunchUsage { Count = (u?.Count ?? 0) + 1, LastUsedUnix = DateTimeOffset.UtcNow.ToUnixTimeSeconds() };
            SaveStore();
        }
    }

    internal bool TogglePin(string id)
    {
        lock (gate)
        {
            int idx = store.PinnedIds.FindIndex(p => string.Equals(p, id, StringComparison.OrdinalIgnoreCase));
            bool pinned;
            if (idx >= 0) { store.PinnedIds.RemoveAt(idx); pinned = false; }
            else { store.PinnedIds.Add(id); pinned = true; }
            SaveStore();
            return pinned;
        }
    }

    internal void Launch(QuickLaunchEntry entry, bool runAsAdmin = false)
    {
        if (entry.Kind == "calc") { Clipboard.SetText(entry.Target); return; }
        if (entry.Kind == "url") { Process.Start(new ProcessStartInfo(entry.Target) { UseShellExecute = true })?.Dispose(); return; }
        if (entry.Kind == "uwp")
        {
            Process.Start(new ProcessStartInfo("explorer.exe", "shell:AppsFolder\\" + entry.Target) { UseShellExecute = true })?.Dispose();
            RecordUse(entry.Id);
            return;
        }
        var psi = new ProcessStartInfo(entry.Target) { UseShellExecute = true, Arguments = entry.Arguments };
        if (runAsAdmin) psi.Verb = "runas";
        Process.Start(psi)?.Dispose();
        if (entry.Kind == "app") RecordUse(entry.Id);
    }

    internal ImageSource? GetIcon(string target)
    {
        if (string.IsNullOrWhiteSpace(target) || !File.Exists(target)) return null;
        if (iconCache.Count >= MaxCachedIcons && !iconCache.ContainsKey(target))
            iconCache.Clear();
        return iconCache.GetOrAdd(target, static path =>
        {
            try
            {
                var info = new ShFileInfo();
                IntPtr res = SHGetFileInfo(path, 0, ref info, (uint)Marshal.SizeOf<ShFileInfo>(), 0x100);
                if (res == IntPtr.Zero || info.Icon == IntPtr.Zero) return null;
                try
                {
                    var src = Imaging.CreateBitmapSourceFromHIcon(info.Icon, Int32Rect.Empty, BitmapSizeOptions.FromEmptyOptions());
                    src.Freeze();
                    return src;
                }
                finally { DestroyIcon(info.Icon); }
            }
            catch { return null; }
        });
    }

    internal static bool TryEvaluateMath(string input, out double result)
    {
        result = 0;
        if (string.IsNullOrWhiteSpace(input)) return false;
        bool hasOp = false;
        foreach (char c in input)
        {
            if (c is '+' or '-' or '*' or '/') hasOp = true;
            else if (!char.IsAsciiDigit(c) && c is not ('.' or '(' or ')' or ' ')) return false;
        }
        if (!hasOp) return false;
        var parser = new MathParser(input);
        if (!parser.TryParse(out double val) || !double.IsFinite(val)) return false;
        result = val;
        return true;
    }

    private sealed class MathParser(string src)
    {
        private int pos;
        public bool TryParse(out double value)
        {
            value = 0;
            try { value = ParseExpr(); SkipWs(); return pos == src.Length; }
            catch { return false; }
        }
        private void SkipWs() { while (pos < src.Length && src[pos] == ' ') pos++; }
        private double ParseExpr()
        {
            double left = ParseTerm();
            while (true)
            {
                SkipWs();
                if (pos < src.Length && src[pos] == '+') { pos++; left += ParseTerm(); }
                else if (pos < src.Length && src[pos] == '-') { pos++; left -= ParseTerm(); }
                else return left;
            }
        }
        private double ParseTerm()
        {
            double left = ParseFactor();
            while (true)
            {
                SkipWs();
                if (pos < src.Length && src[pos] == '*') { pos++; left *= ParseFactor(); }
                else if (pos < src.Length && src[pos] == '/')
                {
                    pos++;
                    double d = ParseFactor();
                    if (d == 0) throw new DivideByZeroException();
                    left /= d;
                }
                else return left;
            }
        }
        private double ParseFactor()
        {
            SkipWs();
            if (pos < src.Length && src[pos] == '+') { pos++; return ParseFactor(); }
            if (pos < src.Length && src[pos] == '-') { pos++; return -ParseFactor(); }
            if (pos < src.Length && src[pos] == '(')
            {
                pos++;
                double inner = ParseExpr();
                SkipWs();
                if (pos >= src.Length || src[pos] != ')') throw new FormatException();
                pos++;
                return inner;
            }
            int start = pos;
            bool dot = false;
            while (pos < src.Length && (char.IsAsciiDigit(src[pos]) || (!dot && src[pos] == '.')))
            {
                if (src[pos] == '.') dot = true;
                pos++;
            }
            if (start == pos) throw new FormatException();
            return double.Parse(src[start..pos], CultureInfo.InvariantCulture);
        }
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct ShFileInfo
    {
        public IntPtr Icon;
        public int Index;
        public uint Attributes;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)] public string DisplayName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 80)] public string TypeName;
    }

    [DllImport("shell32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr SHGetFileInfo(string path, uint attributes, ref ShFileInfo info, uint size, uint flags);
    [DllImport("user32.dll")]
    private static extern bool DestroyIcon(IntPtr icon);
}
