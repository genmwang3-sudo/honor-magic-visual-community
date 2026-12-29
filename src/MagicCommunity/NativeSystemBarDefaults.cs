using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace MagicCommunity;

[Flags]
internal enum NativePlaces { Toolbar = 1, Dock = 2, Center = 4, All = Toolbar | Dock | Center }

// A/B/C availability is independent of the user's saved placement and order.
internal static class NativePlacement
{
    internal const string Screenshot = "center.screenshot"; // retain existing control-center tile ids
    internal static NativePlaces For(string id) => id switch
    {
        Screenshot => NativePlaces.All,
        "magic.desktop" => NativePlaces.Dock | NativePlaces.Center,
        "magic.player" => NativePlaces.Dock,
        "magic.music" or "magic.brand" or "magic.pc-manager" => NativePlaces.Toolbar | NativePlaces.Center,
        "magic.stage-manager" => NativePlaces.Toolbar | NativePlaces.Dock, // center.stage owns the tile
        "center.display" or "center.focus" or "center.mobile-hotspot" or "center.stage" => NativePlaces.Center,
        _ => NativePlaces.All
    };
    internal static bool Allows(string id, NativePlaces place) => (For(id) & place) != 0;
    internal static bool Bar(string id, string surface) => Allows(id, surface switch {
        "toolbar" => NativePlaces.Toolbar, "dock" => NativePlaces.Dock, _ => 0
    });
}

internal static class NativeSystemBarDefaults
{
    internal const string DockPinModule = "magic.dock-pin";
    internal const string DockPinnedPreference = "dockPinned";
    internal const string PageModule = "magic.pages";
    private const string PageModuleMigrated = "pageModuleMigrated";
    private static readonly string[] Sections = ["left", "center", "right"];

    private static JsonObject Module(string id, string module) => new() { ["id"] = id, ["kind"] = "module", ["module"] = module };

    // The presence of dockPinned also marks the one-time default. A user who
    // removes the module should not have it inserted again at the next launch.
    internal static bool EnsureDockPinDefault(JsonObject configuration)
    {
        var preferences = configuration["preferences"]!.AsObject();
        if (preferences.ContainsKey(DockPinnedPreference)) return false;
        preferences[DockPinnedPreference] = false;

        var dockSections = configuration["dock"]!["sections"]!.AsObject();
        if (Sections.SelectMany(section => dockSections[section]!.AsArray()).Any(row => row?["module"]?.GetValue<string>() == DockPinModule))
            return true;
        var items = new[] { "toolbar", "dock" }.SelectMany(surface =>
            Sections.SelectMany(section => configuration[surface]!["sections"]![section]!.AsArray())).ToArray();
        if (items.Length >= 256) return true;
        string id = "default-dock-pin";
        if (items.Any(row => row?["id"]?.GetValue<string>() == id)) id = "dock-pin:" + Guid.NewGuid().ToString("N");
        var right = dockSections["right"]!.AsArray();
        int tray = Enumerable.Range(0, right.Count).FirstOrDefault(i => right[i]?["module"]?.GetValue<string>() == "magic.tray", -1);
        right.Insert(tray < 0 ? right.Count : tray, Module(id, DockPinModule));
        return true;
    }

    // Run once on installed profiles. Keep the native order, pins, external entries
    // and all existing screenshot positions, including deliberate removals later.
    internal static bool MigrateScreenshots(JsonObject config, string? storedJson = null)
    {
        var preferences = config["preferences"]!.AsObject();
        if (preferences["screenshotPlacesMigrated"]?.GetValue<bool>() == true) return false;
        // The native store caps the entire profile at 256 KiB. Leave room for
        // both ASCII rows, the migration flags and the revision increment.
        if (storedJson is not null && System.Text.Encoding.UTF8.GetByteCount(storedJson) > 256 * 1024 - 1024)
            return false;
        var ids = new HashSet<string>(StringComparer.Ordinal);
        foreach (string bar in new[] { "toolbar", "dock" })
            foreach (string section in Sections)
                foreach (var item in config[bar]!["sections"]![section]!.AsArray())
                    ids.Add(item!["id"]!.GetValue<string>());
        foreach (string bar in new[] { "toolbar", "dock" })
        {
            var sections = config[bar]!["sections"]!.AsObject();
            if (ids.Count >= 256 || Sections.Any(s => sections[s]!.AsArray().Any(row =>
                row?["module"]?.GetValue<string>() == NativePlacement.Screenshot))) continue;
            var right = sections["right"]!.AsArray();
            string id = "default-" + bar + "-" + NativePlacement.Screenshot;
            while (!ids.Add(id)) id = bar + "-capture:" + Guid.NewGuid().ToString("N");
            int before = Enumerable.Range(0, right.Count).FirstOrDefault(i =>
                bar == "toolbar" ? right[i]?["module"]?.GetValue<string>() == "magic.quick-settings" :
                right[i]?["module"]?.GetValue<string>() is DockPinModule or "magic.tray", -1);
            right.Insert(before < 0 ? right.Count : before, Module(id, NativePlacement.Screenshot));
        }
        preferences["screenshotPlacesMigrated"] = true;
        return true;
    }

    internal static bool MigratePageModule(JsonObject configuration, bool showPages)
    {
        var preferences = configuration["preferences"]!.AsObject();
        if (preferences.ContainsKey(PageModuleMigrated)) return false;
        preferences[PageModuleMigrated] = true;

        var toolbar = configuration["toolbar"]!["sections"]!.AsObject();
        if (!showPages || Sections.SelectMany(section => toolbar[section]!.AsArray())
            .Any(row => row?["module"]?.GetValue<string>() == PageModule)) return true;
        var items = new[] { "toolbar", "dock" }.SelectMany(surface =>
            Sections.SelectMany(section => configuration[surface]!["sections"]![section]!.AsArray())).ToArray();
        if (items.Length >= 256) return true;
        string id = "default-toolbar-" + PageModule;
        if (items.Any(row => row?["id"]?.GetValue<string>() == id)) id = "toolbar-pages:" + Guid.NewGuid().ToString("N");
        toolbar["left"]!.AsArray().Add(Module(id, PageModule));
        return true;
    }

    internal static bool IsToolbarMusic(string module) => module is "magic.music" or "magic.lyrics" or "magic.player";

    // Prefer the former lyric position. Preserve its id/section/order and every
    // unrelated module; the Dock keeps its own media player.
    internal static string ToolbarMusicOwner(JsonElement toolbar)
    {
        var rows=new[]{"left","center","right"}.SelectMany(s=>NativeSystemPanel.Array(NativeSystemPanel.Object(toolbar,"sections"),s))
            .Where(r=>NativeSystemPanel.Text(r,"kind")=="module"&&IsToolbarMusic(NativeSystemPanel.Text(r,"module")));
        return rows.OrderBy(r=>NativeSystemPanel.Text(r,"module") switch{"magic.music"=>0,"magic.lyrics"=>1,_=>2})
            .Select(r=>NativeSystemPanel.Text(r,"id")).FirstOrDefault()??"";
    }

    internal static void NormalizeToolbarMusic(JsonObject configuration)
    {
        if(configuration["toolbar"] is not JsonObject toolbar)return;
        string owner=ToolbarMusicOwner(JsonSerializer.SerializeToElement(toolbar));
        foreach(string section in new[]{"left","center","right"}){
            if(toolbar["sections"]?[section] is not JsonArray rows)continue;
            for(int i=rows.Count-1;i>=0;i--){var row=rows[i];
                if(row?["kind"]?.GetValue<string>()!="module"||!IsToolbarMusic(row["module"]?.GetValue<string>()??""))continue;
                if(row["id"]?.GetValue<string>()==owner)row["module"]="magic.music";else rows.RemoveAt(i);
            }
        }
    }

    internal static JsonObject CreateInstalledConfiguration(bool showPages = true)
    {
        static JsonObject Sections() => new() { ["left"] = new JsonArray(), ["center"] = new JsonArray(), ["right"] = new JsonArray() };

        var dock = Sections();
        dock["left"]!.AsArray().Add(Module("default-dock-start", "magic.start"));
        dock["left"]!.AsArray().Add(new JsonObject { ["id"] = "default-dock-explorer", ["kind"] = "application",
            ["displayName"] = "文件资源管理器", ["target"] = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe"),
            ["aumid"] = "", ["pinned"] = true, ["allowPin"] = true });
        dock["right"]!.AsArray().Add(Module("default-dock-recycle", "magic.recycle"));
        dock["right"]!.AsArray().Add(Module("default-dock-tray", "magic.tray"));
        var config = new JsonObject {
            ["protocol"] = "Magic.System.Configuration/1", ["schemaVersion"] = 1, ["revision"] = 1,
            ["toolbar"] = new JsonObject { ["sections"] = Sections() },
            ["dock"] = new JsonObject { ["locked"] = false, ["sections"] = dock, ["appearance"] = new JsonObject {
                ["enabled"] = true, ["edge"] = "Bottom", ["autoHide"] = "OnOverlap", ["outerMargin"] = 8, ["innerPadding"] = 8,
                ["iconSize"] = 40, ["itemGap"] = 8, ["widthMode"] = "MinContent", ["showDelayMs"] = 100, ["hideDelayMs"] = 800 } },
            ["preferences"] = new JsonObject { ["language"] = "zh-CN", ["reduceMotion"] = false }
        };
        RestoreToolbar(config, "toolbar", includePageModule: false);
        MigratePageModule(config, showPages);
        EnsureDockPinDefault(config);
        MigrateScreenshots(config);
        return config;
    }

    // Reset only the requested native surface. Keep pinned applications and
    // external compatibility entries in their original sections and order.
    internal static void RestoreToolbar(JsonObject configuration,string surface,bool includePageModule = true)
    {
        if(surface!="toolbar")throw new InvalidDataException("此入口仅恢复顶栏默认值。");
        var bar=configuration["toolbar"]!.AsObject();var previous=bar["sections"]!.AsObject();
        string[] sections=["left","center","right"];
        var modules=new Dictionary<string,JsonObject>(StringComparer.Ordinal);
        var ids=new HashSet<string>(StringComparer.Ordinal);
        foreach(string name in new[]{"toolbar","dock"})foreach(string group in sections)foreach(var node in configuration[name]!["sections"]![group]!.AsArray())ids.Add(node!["id"]!.GetValue<string>());
        foreach(string group in sections)foreach(var node in previous[group]!.AsArray())if(node?["kind"]?.GetValue<string>()=="module")modules.TryAdd(node["module"]!.GetValue<string>(),node.AsObject());
        string[][] defaults=[includePageModule?["magic.user",PageModule]:["magic.user"],["magic.clock"],["magic.tray","magic.audio","magic.keyboard","magic.bluetooth","magic.network","magic.battery","magic.notifications",NativePlacement.Screenshot,"magic.quick-settings","magic.power-menu"]];
        var next=new JsonObject();
        for(int i=0;i<sections.Length;i++){
            var rows=new JsonArray();next[sections[i]]=rows;
            foreach(string module in defaults[i]){
                if(modules.TryGetValue(module,out var old)){rows.Add(old.DeepClone());continue;}
                string id="default-toolbar-"+module;while(!ids.Add(id))id="default-toolbar-"+Guid.NewGuid().ToString("N");
                rows.Add(new JsonObject{["id"]=id,["kind"]="module",["module"]=module});
            }
            foreach(var node in previous[sections[i]]!.AsArray())if(node?["kind"]?.GetValue<string>() is "application" or "compatibility")rows.Add(node.DeepClone());
        }
        bar["sections"]=next;bar["locked"]=false;
        bar["appearance"]=new JsonObject{["enabled"]=true,["edge"]="Top",["autoHide"]="Never",["outerMargin"]=0,["innerPadding"]=8,["itemSize"]=16,["showDelayMs"]=100,["hideDelayMs"]=300};
    }
}
