using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json;
using Magic.ToolbarExtension;

namespace MagicAiQuotaPlugin;

internal sealed record QuotaWindow(string Label, double UsedPercent, long ResetsAtUnix, long LengthSec)
{
    internal double CurrentUsed(long nowUnix) =>
        ResetsAtUnix > 0 && nowUnix >= ResetsAtUnix ? 0 : Math.Clamp(UsedPercent, 0, 100);
}

internal sealed record QuotaPlan(
    string Id,
    string Name,
    string Kind,
    QuotaWindow[] Windows,
    long SeenUnix,
    string? ActivityText = null)
{
    internal QuotaWindow? PickMain(string mode, long nowUnix)
    {
        if (Windows.Length == 0) return null;
        var current = Windows.Select(w => w with { UsedPercent = w.CurrentUsed(nowUnix) }).ToArray();
        return mode switch
        {
            "5h" => current.MinBy(w => w.LengthSec > 0 ? Math.Abs(w.LengthSec - 18000) : long.MaxValue),
            "7d" => current.MinBy(w => w.LengthSec > 0 ? Math.Abs(w.LengthSec - 604800) : long.MaxValue),
            _ => current.MaxBy(w => w.UsedPercent)
        };
    }
}

internal static class AiQuotaReader
{
    internal const string ExtensionId = "ai.quota";
    internal const string DisplayName = "AI 额度";
    internal const double AlertThreshold = 90.0;
    private const int TailReadBytes = 128 * 1024;
    private const int MaxCustomFiles = 16;
    private const int MaxCustomFileBytes = 32 * 1024;

    internal static string CustomDropDir =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "MagicCommunity", "AiQuota");

    internal static string NextMode(string current) => current switch
    {
        "max" => "5h",
        "5h" => "7d",
        _ => "max"
    };

    internal static string ModeLabel(string mode) => mode switch
    {
        "5h" => "5h",
        "7d" => "7d",
        _ => "最满"
    };

    internal static QuotaPlan[] ScanAll(long nowUnix)
    {
        var merged = new Dictionary<string, QuotaPlan>(StringComparer.OrdinalIgnoreCase);

        void Put(QuotaPlan? plan, bool overwriteExisting = false)
        {
            if (plan is null || string.IsNullOrWhiteSpace(plan.Id)) return;
            if (!overwriteExisting && merged.TryGetValue(plan.Id, out var existing))
            {
                if (existing.Windows.Length > 0 && plan.Windows.Length == 0) return;
                if (existing.SeenUnix > plan.SeenUnix && plan.Windows.Length == 0) return;
            }
            merged[plan.Id] = plan;
        }

        Put(ScanCodex());
        Put(ScanClaude());
        Put(ScanAntigravity(nowUnix));
        Put(ScanZCode(nowUnix));

        // User-supplied JSON drop-ins override activity-only entries when present.
        foreach (var custom in ScanCustomDropDir(nowUnix))
            Put(custom, overwriteExisting: true);

        return merged.Values
            .OrderBy(p => p.Id switch
            {
                "codex" => 0,
                "claude" => 1,
                "antigravity" => 2,
                "zcode" => 3,
                _ => 10
            })
            .ThenBy(p => p.Name, StringComparer.OrdinalIgnoreCase)
            .ToArray();
    }

    internal static QuotaPlan? ParseCodexJsonl(string jsonl, long fallbackSeen)
    {
        if (string.IsNullOrWhiteSpace(jsonl)) return null;
        string[] lines = jsonl.Split('\n');
        for (int i = lines.Length - 1; i >= 0; i--)
        {
            string line = lines[i].Trim();
            if (line.Length < 2 || !line.Contains("rate_limits", StringComparison.Ordinal)) continue;
            try
            {
                using var doc = JsonDocument.Parse(line);
                if (!TryFindRateLimits(doc.RootElement, out var limits)) continue;
                if (limits.TryGetProperty("limit_id", out var limitIdProp) && limitIdProp.ValueKind == JsonValueKind.String)
                {
                    string lid = limitIdProp.GetString() ?? "";
                    if (lid.Length > 0 && !string.Equals(lid, "codex", StringComparison.OrdinalIgnoreCase)) continue;
                }

                var windows = new List<QuotaWindow>(2);
                if (limits.TryGetProperty("primary", out var primary) && TryReadCodexWindow(primary, "5h", 18000, out var w1))
                    windows.Add(w1);
                if (limits.TryGetProperty("secondary", out var secondary) && TryReadCodexWindow(secondary, "7d", 604800, out var w2))
                    windows.Add(w2);

                if (windows.Count > 0)
                    return new QuotaPlan("codex", "Codex", "quota", windows.ToArray(), fallbackSeen);
            }
            catch { }
        }
        return null;
    }

    private static bool TryFindRateLimits(JsonElement root, out JsonElement limits)
    {
        if (root.ValueKind == JsonValueKind.Object)
        {
            if (root.TryGetProperty("rate_limits", out limits) && limits.ValueKind == JsonValueKind.Object)
                return true;
            if (root.TryGetProperty("payload", out var payload) && payload.ValueKind == JsonValueKind.Object &&
                payload.TryGetProperty("rate_limits", out limits) && limits.ValueKind == JsonValueKind.Object)
                return true;
        }
        limits = default;
        return false;
    }

    private static bool TryReadCodexWindow(JsonElement obj, string label, long defaultLen, out QuotaWindow window)
    {
        window = default!;
        if (obj.ValueKind != JsonValueKind.Object) return false;
        if (!obj.TryGetProperty("used_percent", out var usedProp) || usedProp.ValueKind != JsonValueKind.Number)
            return false;
        double used = usedProp.GetDouble();
        if (!double.IsFinite(used)) return false;
        long resets = TryReadLong(obj, "resets_at");
        long len = TryReadLong(obj, "window_seconds");
        if (len <= 0)
        {
            long mins = TryReadLong(obj, "window_minutes");
            len = mins > 0 ? mins * 60 : defaultLen;
        }
        window = new QuotaWindow(label, Math.Clamp(used, 0, 100), resets, len);
        return true;
    }

    internal static QuotaPlan? ParseClaudeJson(string json, long seen)
    {
        if (string.IsNullOrWhiteSpace(json)) return null;
        try
        {
            using var doc = JsonDocument.Parse(json);
            if (!TryFindRateLimits(doc.RootElement, out var limits)) return null;
            var windows = new List<QuotaWindow>(2);
            if (limits.TryGetProperty("five_hour", out var fh) && TryReadClaudeWindow(fh, "5h", 18000, out var w1))
                windows.Add(w1);
            if (limits.TryGetProperty("seven_day", out var sd) && TryReadClaudeWindow(sd, "7d", 604800, out var w2))
                windows.Add(w2);
            return windows.Count > 0 ? new QuotaPlan("claude", "Claude", "quota", windows.ToArray(), seen) : null;
        }
        catch { return null; }
    }

    private static bool TryReadClaudeWindow(JsonElement obj, string label, long len, out QuotaWindow window)
    {
        window = default!;
        if (obj.ValueKind != JsonValueKind.Object) return false;
        if (!obj.TryGetProperty("used_percentage", out var usedProp) || usedProp.ValueKind != JsonValueKind.Number)
            return false;
        double used = usedProp.GetDouble();
        if (!double.IsFinite(used)) return false;
        long resets = TryReadLong(obj, "resets_at");
        window = new QuotaWindow(label, Math.Clamp(used, 0, 100), resets, len);
        return true;
    }

    internal static QuotaPlan? ParseCustomJson(string json, string fallbackId, long seen)
    {
        if (string.IsNullOrWhiteSpace(json)) return null;
        try
        {
            using var doc = JsonDocument.Parse(json);
            var root = doc.RootElement;
            if (root.ValueKind != JsonValueKind.Object) return null;

            string id = ReadString(root, "id");
            if (string.IsNullOrWhiteSpace(id)) id = fallbackId;
            id = id.Trim().ToLowerInvariant();
            if (string.IsNullOrWhiteSpace(id)) return null;

            string name = ReadString(root, "name");
            if (string.IsNullOrWhiteSpace(name)) name = id;

            var windows = new List<QuotaWindow>();
            if (root.TryGetProperty("windows", out var arr) && arr.ValueKind == JsonValueKind.Array)
            {
                foreach (var item in arr.EnumerateArray())
                {
                    if (item.ValueKind != JsonValueKind.Object) continue;
                    double used = TryReadDouble(item, "used");
                    if (!double.IsFinite(used)) used = TryReadDouble(item, "usedPercent");
                    if (!double.IsFinite(used)) continue;
                    string label = ReadString(item, "label");
                    long resets = TryReadLong(item, "resetsAt");
                    long len = TryReadLong(item, "lengthSec");
                    windows.Add(new QuotaWindow(label, Math.Clamp(used, 0, 100), resets, len));
                }
            }
            else
            {
                double used = TryReadDouble(root, "used");
                if (!double.IsFinite(used)) used = TryReadDouble(root, "usedPercent");
                if (double.IsFinite(used))
                {
                    windows.Add(new QuotaWindow(
                        ReadString(root, "label"),
                        Math.Clamp(used, 0, 100),
                        TryReadLong(root, "resetsAt"),
                        TryReadLong(root, "lengthSec")));
                }
            }

            if (windows.Count > 0)
                return new QuotaPlan(id, SanitizeText(name, 24), "quota", windows.ToArray(), seen);

            string activity = ReadString(root, "activity");
            if (!string.IsNullOrWhiteSpace(activity))
                return new QuotaPlan(id, SanitizeText(name, 24), "activity", [], seen, SanitizeText(activity, 24));

            return null;
        }
        catch { return null; }
    }

    private static QuotaPlan? ScanCodex()
    {
        try
        {
            string sessionsDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".codex", "sessions");
            if (!Directory.Exists(sessionsDir)) return null;
            var files = Directory.EnumerateFiles(sessionsDir, "*.jsonl", new EnumerationOptions { RecurseSubdirectories = true, IgnoreInaccessible = true })
                .Select(p => new FileInfo(p))
                .OrderByDescending(f => f.LastWriteTimeUtc)
                .Take(5);
            foreach (var f in files)
            {
                string tail = ReadTailUtf8(f.FullName, TailReadBytes);
                long seen = new DateTimeOffset(f.LastWriteTimeUtc).ToUnixTimeSeconds();
                var plan = ParseCodexJsonl(tail, seen);
                if (plan is not null) return plan;
            }
        }
        catch { }
        return null;
    }

    private static QuotaPlan? ScanClaude()
    {
        try
        {
            string profile = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            string appData = Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData);
            string[] candidates =
            [
                Path.Combine(profile, ".claude", "usage.json"),
                Path.Combine(profile, ".claude", "rate-limits.json"),
                Path.Combine(appData, "Claude", "usage.json")
            ];
            foreach (string path in candidates)
            {
                if (!File.Exists(path)) continue;
                var info = new FileInfo(path);
                if (info.Length <= 0 || info.Length > MaxCustomFileBytes) continue;
                long seen = new DateTimeOffset(info.LastWriteTimeUtc).ToUnixTimeSeconds();
                var plan = ParseClaudeJson(File.ReadAllText(path), seen);
                if (plan is not null) return plan;
            }
        }
        catch { }
        return null;
    }

    private static QuotaPlan? ScanAntigravity(long nowUnix)
    {
        try
        {
            bool running = IsProcessRunning("Antigravity");
            string dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".gemini", "antigravity", "conversations");
            int todayCount = CountTodayFiles(dir);
            if (!running && todayCount == 0) return null;
            string status = running
                ? (todayCount > 0 ? $"活跃·{todayCount}" : "活跃")
                : $"{todayCount}会话";
            return new QuotaPlan("antigravity", "AGY", "activity", [], nowUnix, status);
        }
        catch { return null; }
    }

    private static QuotaPlan? ScanZCode(long nowUnix)
    {
        try
        {
            bool running = IsProcessRunning("ZCode") || IsProcessRunning("zcode");
            string dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".zcode");
            int todayCount = CountTodayFiles(dir, recurse: false);
            if (!running && todayCount == 0) return null;
            string status = running ? "活跃" : $"{todayCount}更新";
            return new QuotaPlan("zcode", "ZCode", "activity", [], nowUnix, status);
        }
        catch { return null; }
    }

    private static List<QuotaPlan> ScanCustomDropDir(long nowUnix)
    {
        var result = new List<QuotaPlan>();
        try
        {
            if (!Directory.Exists(CustomDropDir)) return result;
            foreach (var file in Directory.EnumerateFiles(CustomDropDir, "*.json").Take(MaxCustomFiles))
            {
                var info = new FileInfo(file);
                if (info.Length <= 0 || info.Length > MaxCustomFileBytes) continue;
                long seen = new DateTimeOffset(info.LastWriteTimeUtc).ToUnixTimeSeconds();
                string fallbackId = Path.GetFileNameWithoutExtension(file);
                var plan = ParseCustomJson(File.ReadAllText(file), fallbackId, seen);
                if (plan is not null) result.Add(plan);
            }
        }
        catch { }
        return result;
    }

    internal static ToolbarContent BuildToolbarContent(
        QuotaPlan[] plans,
        string mode,
        long nowUnix,
        ToolbarOverlay? overlay = null)
    {
        var segments = new List<ToolbarSegment>(4);
        foreach (var plan in plans.Take(4))
        {
            string segId = "ai." + SanitizeId(plan.Id);
            var main = plan.PickMain(mode, nowUnix);
            if (main is not null)
            {
                int pct = (int)Math.Round(main.UsedPercent);
                string semantic = pct >= 90 ? "attention" : pct >= 70 ? "busy" : "positive";
                segments.Add(new ToolbarSegment(
                    segId,
                    [new ToolbarRun(plan.Name + " "), new ToolbarRun($"{pct}%", Bold: true)],
                    new ToolbarIndicator(semantic, 6),
                    ClickAction: "open_tool_" + SanitizeId(plan.Id),
                    ContextAction: "cycle_mode"));
            }
            else if (!string.IsNullOrWhiteSpace(plan.ActivityText))
            {
                bool active = plan.ActivityText.Contains("活跃", StringComparison.Ordinal);
                segments.Add(new ToolbarSegment(
                    segId,
                    [new ToolbarRun(plan.Name + " "), new ToolbarRun(plan.ActivityText, Bold: active)],
                    new ToolbarIndicator(active ? "positive" : "inactive", 6),
                    ClickAction: "open_tool_" + SanitizeId(plan.Id),
                    ContextAction: "cycle_mode"));
            }
        }

        if (segments.Count == 0)
        {
            segments.Add(new ToolbarSegment(
                "ai.empty",
                [new ToolbarRun("AI "), new ToolbarRun("待接入", Bold: false)],
                new ToolbarIndicator("inactive", 6),
                ClickAction: "open_dir",
                ContextAction: "open_dir"));
        }

        var content = new ToolbarContent(segments.ToArray(), overlay, Gap: 8.0, MaxWidth: 520, BlinkPeriodMs: 700);
        ToolbarProtocol.Validate(content);
        return content;
    }

    internal static void EnsureDropDirWithSample()
    {
        Directory.CreateDirectory(CustomDropDir);
        string sample = Path.Combine(CustomDropDir, "example.json.sample");
        if (!File.Exists(sample))
        {
            File.WriteAllText(sample, """
            {
              "id": "zcode",
              "name": "ZCode",
              "windows": [
                { "label": "5h", "used": 32, "resetsAt": 0, "lengthSec": 18000 },
                { "label": "7d", "used": 48, "resetsAt": 0, "lengthSec": 604800 }
              ]
            }
            """);
        }
    }

    internal static bool RunSelfTest(out string summary)
    {
        long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        var sb = new StringBuilder();
        bool ok = true;
        void Check(string name, bool passed)
        {
            if (!passed) ok = false;
            sb.AppendLine($"{(passed ? "PASS" : "FAIL")} {name}");
        }

        const string codexLine = "{\"payload\":{\"rate_limits\":{\"limit_id\":\"codex\",\"primary\":{\"used_percent\":46,\"resets_at\":9999999999,\"window_seconds\":18000},\"secondary\":{\"used_percent\":61,\"resets_at\":9999999999,\"window_seconds\":604800}}}}";
        var codex = ParseCodexJsonl(codexLine, now);
        Check("parse_codex_primary_secondary", codex is not null && codex.Windows.Length == 2 && (int)codex.PickMain("5h", now)!.UsedPercent == 46 && (int)codex.PickMain("7d", now)!.UsedPercent == 61);

        const string codexOther = "{\"payload\":{\"rate_limits\":{\"limit_id\":\"codex_other\",\"primary\":{\"used_percent\":99,\"resets_at\":9999999999}}}}";
        Check("ignore_non_codex_limit_id", ParseCodexJsonl(codexOther, now) is null);

        const string claudeJson = "{\"rate_limits\":{\"five_hour\":{\"used_percentage\":34,\"resets_at\":9999999999},\"seven_day\":{\"used_percentage\":91.5,\"resets_at\":9999999999}}}";
        var claude = ParseClaudeJson(claudeJson, now);
        Check("parse_claude_windows", claude is not null && claude.Windows.Length == 2 && (int)Math.Round(claude.PickMain("max", now)!.UsedPercent) == 92);

        const string customJson = "{\"id\":\"zcode\",\"name\":\"ZCode\",\"used\":27,\"lengthSec\":18000}";
        var custom = ParseCustomJson(customJson, "fallback", now);
        Check("parse_custom_shorthand", custom is not null && custom.Id == "zcode" && (int)custom.Windows[0].UsedPercent == 27);

        var overlay = new ToolbarOverlay("AI 额度", "Claude 达到 92%", 1, Attention: true, ClickAction: "cycle_mode", TrailingAction: new ToolbarAction("dismiss", "知道了"));
        var content = BuildToolbarContent([codex!, claude!, new QuotaPlan("antigravity", "AGY", "activity", [], now, "活跃"), custom!], "max", now, overlay);
        Check("toolbar_content_valid", content.Segments.Length == 4 && content.Segments[1].Indicator?.Semantic == "attention");

        Check("mode_cycle_order", NextMode("max") == "5h" && NextMode("5h") == "7d" && NextMode("7d") == "max");

        summary = sb.ToString().TrimEnd();
        return ok;
    }

    private static string ReadTailUtf8(string path, int maxBytes)
    {
        using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        long start = Math.Max(0, fs.Length - maxBytes);
        fs.Seek(start, SeekOrigin.Begin);
        byte[] buf = new byte[fs.Length - start];
        int read = fs.Read(buf, 0, buf.Length);
        return Encoding.UTF8.GetString(buf, 0, read);
    }

    private static bool IsProcessRunning(string name)
    {
        var procs = Process.GetProcessesByName(name);
        bool any = procs.Length > 0;
        foreach (var p in procs) p.Dispose();
        return any;
    }

    private static int CountTodayFiles(string dir, bool recurse = true)
    {
        if (!Directory.Exists(dir)) return 0;
        DateTime today = DateTime.Today;
        int count = 0;
        foreach (var file in Directory.EnumerateFiles(dir, "*", new EnumerationOptions { RecurseSubdirectories = recurse, MaxRecursionDepth = 2, IgnoreInaccessible = true }))
        {
            try
            {
                if (File.GetLastWriteTime(file).Date == today) count++;
                if (count >= 99) break;
            }
            catch { }
        }
        return count;
    }

    private static string ReadString(JsonElement obj, string name) =>
        obj.TryGetProperty(name, out var p) && p.ValueKind == JsonValueKind.String ? (p.GetString() ?? "") : "";

    private static long TryReadLong(JsonElement obj, string name) =>
        obj.TryGetProperty(name, out var p) && p.ValueKind == JsonValueKind.Number && p.TryGetInt64(out long v) ? v : 0;

    private static double TryReadDouble(JsonElement obj, string name) =>
        obj.TryGetProperty(name, out var p) && p.ValueKind == JsonValueKind.Number && p.TryGetDouble(out double v) ? v : double.NaN;

    private static string SanitizeId(string value)
    {
        var sb = new StringBuilder(value.Length);
        foreach (char c in value.ToLowerInvariant())
        {
            if (char.IsAsciiLetterOrDigit(c) || c is '_' or '.' or '-') sb.Append(c);
            else sb.Append('_');
        }
        string s = sb.ToString();
        if (s.Length == 0 || !char.IsAsciiLetter(s[0])) s = "x" + s;
        return s.Length > 64 ? s[..64] : s;
    }

    private static string SanitizeText(string value, int maxLen)
    {
        var sb = new StringBuilder(Math.Min(value.Length, maxLen));
        foreach (char c in value)
        {
            if (char.IsControl(c)) continue;
            sb.Append(c);
            if (sb.Length >= maxLen) break;
        }
        return sb.ToString().Trim();
    }
}
