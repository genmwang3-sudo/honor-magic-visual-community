using System.IO;
using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace MagicCommunity;

// Project system state and cached application names into the Composition renderer contract.
// No backend selection, process startup, UI activation or command execution.
internal static class NativeSystemPresentation
{
    internal const string AiWebModule = "magic.ai-web";
    internal const string StageModule = "magic.stage-manager";
    internal const string StagePreference = "stageManagerEnabled";
    internal const string StageDisplayPreference = "stageManagerMonitor";
    private static readonly object PreviewMotionLock=new();
    private static bool previewMotionRead;
    private static JsonNode? previewMotion;
    private static readonly string[] Sections = ["left", "center", "right"];
    private static readonly Dictionary<string, string> AppearanceNames = new()
    {
        ["enabled"] = "enabled",
        ["edge"] = "position",
        ["autoHide"] = "hideMode",
        ["outerMargin"] = "margin",
        ["innerPadding"] = "padding",
        ["showDelayMs"] = "delayToShow",
        ["hideDelayMs"] = "delayToHide",
        ["itemSize"] = "itemSize",
        ["iconSize"] = "size",
        ["itemGap"] = "spaceBetweenItems",
        ["widthMode"] = "mode",
        ["middleClickAction"] = "middleClickAction",
        ["pinnedVisibility"] = "pinnedItemsVisibility",
        ["runningVisibility"] = "temporalItemsVisibility",
        ["attentionReveal"] = "revealOnAttention",
        ["showEndTask"] = "showEndTask",
        ["showInstanceCount"] = "showInstanceCounter",
        ["showWindowTitle"] = "showWindowTitle",
        ["splitWindows"] = "splitWindows"
    };
    private static readonly Dictionary<string, (string Label, string Icon)> Modules = new()
    {
        ["magic.user"] = ("用户", "FaRegCircleUser"),
        ["magic.brand"] = ("品牌标识", "FaComputer"),
        ["magic.power-menu"] = ("电源", "IoPower"),
        ["magic.clock"] = ("时间", "IoTimeOutline"),
        ["magic.tray"] = ("系统托盘", "IoChevronDownCircleOutline"),
        ["magic.bluetooth"] = ("蓝牙", "TbBluetooth"),
        ["magic.keyboard"] = ("输入法", "BsKeyboard"),
        ["magic.battery"] = ("电池", "MagicBatteryNormal10"),
        ["magic.network"] = ("网络", "FaWifi"),
        ["magic.quick-settings"] = ("快捷设置", "LuSettings2"),
        ["magic.notifications"] = ("通知", "IoNotificationsOutline"),
        ["magic.audio"] = ("音量", "IoVolumeHighOutline"),
        ["magic.player"] = ("媒体", "module-menu:magic.player"),
        ["magic.music"] = ("音乐", "MagicMusicNote"),
        ["magic.pc-manager"] = ("电脑管家", "module-menu:magic.pc-manager"),
        [AiWebModule] = ("AI 网页跳转", "message-square-text"),
        ["magic.start"] = ("开始", "BsWindows"),
        ["magic.desktop"] = ("显示桌面", "FaComputer"),
        [NativePlacement.Screenshot] = ("截图", "scissors"),
        [NativeSystemBarDefaults.DockPinModule] = ("固定", "pin"),
        [StageModule] = ("台前调度", "panels-top-left"),
        [NativeSystemBarDefaults.PageModule] = ("分页", "layers"),
        ["magic.recycle"] = ("回收站", "PiTrashDuotone"),
        ["magic.cpu"] = ("CPU", "module-menu:magic.cpu"),
        ["magic.memory"] = ("内存", "module-menu:magic.memory"),
        ["magic.gpu"] = ("GPU", "module-menu:magic.gpu"),
        ["magic.storage"] = ("存储", "module-menu:magic.storage"),
        ["magic.network-usage"] = ("网速", "module-menu:magic.network-usage"),
        ["magic.focused-app"] = ("当前应用", "module-menu:magic.focused-app"),
        ["magic.focused-title"] = ("窗口标题", "module-menu:magic.focused-title")
    };
    // Catalogs do not change with audio, tray, clock, or foreground-window updates.
    // Share immutable bytes only. Each projection owns its lazy, editable wrapper.
    private static class Catalogs
    {
        internal static readonly JsonElement Toolbar = Build(NativePlaces.Toolbar, true);
        internal static readonly JsonElement WithoutManager = Build(NativePlaces.Toolbar, false);
        internal static readonly JsonElement Dock = Build(NativePlaces.Dock, false);
        private static JsonElement Build(NativePlaces place, bool manager) =>
            JsonSerializer.SerializeToElement(Modules
                .Where(m => NativePlacement.Allows(m.Key, place) && (manager || m.Key != "magic.pc-manager"))
                .Select(m => new { id=m.Key, label=m.Value.Label, icon="module-menu:" + m.Key }));
    }

    internal static JsonArray ToolbarModuleCatalog(bool manager = true) =>
        JsonArray.Create(manager ? Catalogs.Toolbar : Catalogs.WithoutManager)!;

    private static JsonNode? Copy(JsonElement value) => JsonNode.Parse(System.Runtime.InteropServices.JsonMarshal.GetRawUtf8Value(value));
    private static string Text(JsonElement value, string key, string fallback = "") => value.ValueKind == JsonValueKind.Object && value.TryGetProperty(key, out var field) && field.ValueKind == JsonValueKind.String ? field.GetString()! : fallback;
    private static bool Flag(JsonElement value, string key, bool fallback = false) => value.ValueKind == JsonValueKind.Object && value.TryGetProperty(key, out var field) && field.ValueKind is JsonValueKind.True or JsonValueKind.False ? field.GetBoolean() : fallback;
    private static double Number(JsonElement value, string key, double fallback = 0) => value.ValueKind == JsonValueKind.Object && value.TryGetProperty(key, out var field) && field.ValueKind == JsonValueKind.Number && field.TryGetDouble(out double n) && double.IsFinite(n) ? n : fallback;
    private static JsonElement Object(JsonElement value, string key) => value.ValueKind == JsonValueKind.Object && value.TryGetProperty(key, out var field) && field.ValueKind == JsonValueKind.Object ? field : default;
    private static JsonElement[] Array(JsonElement value, string key) => value.ValueKind == JsonValueKind.Object && value.TryGetProperty(key, out var field) && field.ValueKind == JsonValueKind.Array ? field.EnumerateArray().ToArray() : [];
    private static JsonElement Provider(IReadOnlyDictionary<string, JsonElement> providers, string topic) => providers.TryGetValue(topic, out var value) ? value : default;
    private static string Percent(double n) => n.ToString("0", CultureInfo.InvariantCulture) + "%";
    private static string PathKey(string path) => path.Replace('/', '\\').TrimEnd('\\').ToUpperInvariant();

    // A parked window is cloaked by the shell. Do not invent a window id or
    // leak it to the switcher, media or input model. This ephemeral pin only
    // exists in the outgoing view and cannot launch the executable.
    internal static void ProjectParking(JsonObject dock, JsonElement records)
    {
        // Accept the original single-window lab snapshot as well as bounded
        // batches. Slot numbers are display-only. Only a token routes actions.
        if (records.ValueKind == JsonValueKind.Object) ProjectParkingEntry(dock, records, 0);
        if (records.ValueKind != JsonValueKind.Array) return;
        int seen = 0, count = 0;
        foreach (var record in records.EnumerateArray())
        {
            if (++count > 8) break;
            if (record.ValueKind != JsonValueKind.Object || !record.TryGetProperty("slot", out var field) ||
                field.ValueKind != JsonValueKind.Number || !field.TryGetInt32(out int slot) ||
                slot is < 1 or > 8 || (seen & (1 << slot)) != 0) continue;
            if (ProjectParkingEntry(dock, record, slot)) seen |= 1 << slot;
        }
    }

    private static bool ProjectParkingEntry(JsonObject dock, JsonElement record, int slot)
    {
        string token = Text(record, "token"), image = Text(record, "image");
        if (!ulong.TryParse(token, NumberStyles.None, CultureInfo.InvariantCulture, out var number) || number == 0 ||
            token != number.ToString(CultureInfo.InvariantCulture) || image.Length > 1024 ||
            !Path.IsPathFullyQualified(image) || !image.EndsWith(".exe", StringComparison.OrdinalIgnoreCase)) return false;
        string id = "native:parked:" + token;
        string label = "取回 " + Path.GetFileNameWithoutExtension(image) + (slot > 0 ? $" · 窗口 {slot}" : "");
        string tooltip = Flag(record, "recovery") ? label + "（未确认，请用 Win+Tab 核对）" : label;
        var entry = new JsonObject
        {
            ["id"] = id, ["key"] = id, ["type"] = "AppOrFile", ["nativeSurface"] = "dock",
            ["label"] = label, ["tooltip"] = tooltip, ["pinned"] = true, ["preventPinning"] = true, ["enabled"] = true,
            ["actionAvailable"] = true, ["parkingToken"] = token, ["windows"] = new JsonArray(),
            ["icon"] = "native:application", ["iconExecutable"] = image, ["path"] = "",
            ["iconIdentity"] = ApplicationIconIdentity.ThemeIdentity(image, "")
        };
        JsonArray? replacement = null;
        int index = -1;
        foreach (string section in Sections)
        {
            if (dock[section] is not JsonArray rows) continue;
            for (int i = 0; i < rows.Count; ++i)
            {
                if (rows[i] is not JsonObject row) continue;
                if (row["id"]?.GetValue<string>() == id) return false;
                if (replacement is not null || row["type"]?.GetValue<string>() != "AppOrFile" || row["pinned"]?.GetValue<bool>() != true ||
                    row["windows"] is JsonArray { Count: > 0 } || row["umid"]?.GetValue<string>() is { Length: > 0 }) continue;
                if (!string.Equals(row["path"]?.GetValue<string>(), image, StringComparison.OrdinalIgnoreCase)) continue;
                replacement = rows;
                index = i;
            }
        }
        if (replacement is not null) replacement[index] = entry;
        else dock["center"]!.AsArray().Add(entry);
        return true;
    }

    internal static JsonObject Project(JsonElement snapshot, JsonElement configuration, IReadOnlyDictionary<string, JsonElement>? providers = null,
        bool interactive = false, int hostPid = 0, JsonElement systemSample = default,
        IReadOnlyDictionary<string, string>? displayIdentities = null, CommunitySettingsDock? settingsDock=null)
    {
        providers ??= new Dictionary<string, JsonElement>();
        if (systemSample.ValueKind == JsonValueKind.Undefined) systemSample = Object(snapshot, "system");
        if (Text(snapshot, "protocol") != NativeSystemClient.Protocol || Text(configuration, "protocol") != "Magic.System.Configuration/1" || Number(configuration, "schemaVersion") != 1)
            throw new InvalidDataException("Native presentation protocol or schema differs.");
        var warnings = new JsonArray();
        var windows = Array(snapshot, "windows").Select(window=>settingsDock?.ProjectWindow(window)??window).ToArray();
        var monitors = Array(snapshot, "displays");
        var focused = windows.FirstOrDefault(w => Flag(w, "focused"));
        string MonitorId(JsonElement window)
        {
            double x = (Number(window, "left") + Number(window, "right")) / 2, y = (Number(window, "top") + Number(window, "bottom")) / 2;
            return Text(monitors.FirstOrDefault(m => x >= Number(m, "left") && y >= Number(m, "top") && x < Number(m, "left") + Number(m, "width") && y < Number(m, "top") + Number(m, "height")), "id");
        }
        JsonObject Window(JsonElement window) => new()
        {
            ["hwnd"] = ulong.Parse(Text(window, "hwnd"), CultureInfo.InvariantCulture),
            ["nativeWindowId"] = Text(window, "id"),
            ["title"] = Text(window, "title"),
            ["monitor"] = MonitorId(window),
            ["minimized"] = Flag(window, "minimized"),
            ["width"] = Number(window,"right")-Number(window,"left"),
            ["height"] = Number(window,"bottom")-Number(window,"top")
        };
        var toolbar = Object(configuration, "toolbar"); var dock = Object(configuration, "dock");
        string musicOwner=NativeSystemBarDefaults.ToolbarMusicOwner(toolbar);
        var result = new JsonObject
        {
            ["providerProtocol"] = NativeSystemClient.Protocol,
            ["preview"] = !interactive,
            ["projectionOnly"] = !interactive,
            ["productionReady"] = false,
            ["commandDispatcherAttached"] = interactive,
            ["hostPid"] = hostPid,
            ["configurationRevision"] = Number(configuration,"revision"),
            ["windowMoving"] = Flag(snapshot,"windowMoving"),
            ["reorderToolbar"] = !Flag(Object(configuration,"toolbar"),"locked"),
            ["reorderDock"] = !Flag(Object(configuration,"dock"),"locked"),
            ["workspaces"] = new JsonObject(),
            ["toolbarSettings"] = Settings(toolbar),
            ["dockSettings"] = Settings(dock,true),
            ["monitors"] = new JsonArray(),
            ["appWindows"] = new JsonArray(windows.Select(window => (JsonNode)new JsonObject
            {
                ["hwnd"] = ulong.Parse(Text(window, "hwnd"), CultureInfo.InvariantCulture),
                ["nativeWindowId"] = Text(window, "id"),
                ["monitor"] = MonitorId(window),
                ["isIconic"] = Flag(window, "minimized"),
                ["title"] = Text(window, "title"),
                ["executable"] = Text(window, "executable"),
                ["pid"] = Number(window, "pid"),
                ["rect"] = new JsonObject { ["left"] = Number(window, "left"), ["top"] = Number(window, "top"), ["right"] = Number(window, "right"), ["bottom"] = Number(window, "bottom") }
            }).ToArray()),
            ["focused"] = new JsonObject { ["hwnd"] = 0, ["monitor"] = "", ["isFullscreened"] = false },
            ["flyouts"] = new JsonObject { ["enabled"] = interactive },
            ["warnings"] = warnings
        };
        if (focused.ValueKind == JsonValueKind.Object)
        {
            var rect = new JsonObject(); foreach (var edge in new[] { "left", "top", "right", "bottom" }) rect[edge] = Number(focused, edge);
            var focus = Window(focused); focus["rect"] = rect;
            var monitor = monitors.FirstOrDefault(m => Text(m, "id") == MonitorId(focused));
            focus["isFullscreened"] = !Flag(focused, "minimized") && monitor.ValueKind == JsonValueKind.Object &&
                Number(focused, "left") <= Number(monitor, "left") && Number(focused, "top") <= Number(monitor, "top") &&
                Number(focused, "right") >= Number(monitor, "left") + Number(monitor, "width") && Number(focused, "bottom") >= Number(monitor, "top") + Number(monitor, "height");
            result["focused"] = focus;
        }
        foreach (var screen in monitors)
            result["monitors"]!.AsArray().Add(new JsonObject
            {
                ["id"] = Text(screen, "id"),
                ["dockPinKey"] = displayIdentities?.GetValueOrDefault(Text(screen, "id")) ?? Text(screen, "id"),
                ["primary"] = Flag(screen, "primary"),
                ["scale"] = Number(screen, "dpi", 96) / 96,
                ["toolbar"] = Flag(Object(toolbar, "appearance"), "enabled", true),
                ["dock"] = Flag(Object(dock, "appearance"), "enabled", true),
                ["rect"] = new JsonObject { ["left"] = Number(screen, "left"), ["top"] = Number(screen, "top"), ["right"] = Number(screen, "left") + Number(screen, "width"), ["bottom"] = Number(screen, "top") + Number(screen, "height") }
            });
        var brightness=Provider(providers,"brightness");result["brightness"]=brightness.ValueKind==JsonValueKind.Object?Copy(brightness):new JsonObject{["available"]=false,["displays"]=new JsonArray()};
        var preferences = Object(configuration, "preferences");
        var dockScreens = result["monitors"]!.AsArray();
        var targets = NativeDockPin.Targets(JsonSerializer.SerializeToElement(dockScreens).EnumerateArray());
        var selected = NativeDockPin.Read(preferences, targets);
        var pinnedScreens = targets.Where(screen => selected.Contains(Text(screen, "dockPinKey")))
            .Select(screen => Text(screen, "id")).ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach (var screen in dockScreens)
            screen!["dockPinned"] = pinnedScreens.Contains(screen["id"]!.GetValue<string>());
        result["dockPinDisplayChoice"] = targets.Length > 1;
        bool dockPinned = targets.Length == 1 && pinnedScreens.Count != 0 ||
            targets.Length == 0 && Flag(preferences, NativeSystemBarDefaults.DockPinnedPreference);
        result["dockSettings"]!["dockPinned"] = dockPinned;
        var stageDisplay = Text(preferences, StageDisplayPreference);
        if (stageDisplay.Length == 0 && monitors.Length == 1) stageDisplay = Text(monitors[0], "id");
        bool stageEnabled = Flag(preferences, StagePreference) &&
            stageDisplay.Length > 0 && monitors.Any(m => Text(m, "id") == stageDisplay);
        result[StagePreference] = stageEnabled;
        result[StageDisplayPreference] = stageDisplay;
        foreach (var key in new[] { "language", "dateFormat", "reduceMotion" }) if (preferences.ValueKind == JsonValueKind.Object && preferences.TryGetProperty(key, out var value)) result[key] = Copy(value);
        int windowLinksRemaining = 512;
        JsonArray WindowLinks(IEnumerable<JsonElement> values, string itemId)
        {
            var links = new JsonArray();
            foreach (var window in values)
            {
                if (windowLinksRemaining == 0) { warnings.Add(new JsonObject { ["item"] = itemId, ["reason"] = "window-link-budget-exhausted" }); break; }
                links.Add(Window(window)); --windowLinksRemaining;
            }
            return links;
        }
        var configuredWindows = new HashSet<string>(StringComparer.Ordinal);
        var media = interactive ? Array(Provider(providers,"media"),"sessions") : [];
        var mediaIdentities=new MediaIdentities(media.Length>0?windows:[],!Flag(snapshot,"windowsTruncated"));
        result["mediaApplicationNames"]=MediaApplicationNames(media,mediaIdentities);
        var resolved = Array(Provider(providers, "launches"), "items").ToDictionary(x => Text(x, "id"));
        var windowSources = windows.Select(window =>
        {
            string executable = Text(window, "executable");
            string appId = Text(window, "aumid");
            return (Window: window, AppId: appId, Key: PathKey(executable),
                DedicatedBrowserApp: ApplicationIconIdentity.DedicatedBrowserApp(executable, appId));
        }).ToArray();
        var applicationSources = new Dictionary<string, (string Executable, string Aumid, bool CustomIcon, bool RequiresAppId, JsonElement[] Windows)>();
        var pinnedWindows = new HashSet<string>(StringComparer.Ordinal);
        foreach (var surface in new[] { toolbar, dock })
        foreach (string section in Sections)
        foreach (var item in Array(Object(surface, "sections"), section))
        {
            if (Text(item, "kind") != "application") continue;
            string id = Text(item, "id");
            var source = resolved.GetValueOrDefault(id);
            var launch = Object(item, "launch");
            string executable = Text(source, "target", Text(launch, "executable", Text(item, "target")));
            string appId = Text(item, "aumid");
            if (appId.Length == 0) appId = Text(source, "aumid");
            bool requiresAppId = ApplicationIconIdentity.UsesLaunchArguments(executable, Text(source, "arguments")) ||
                ApplicationIconIdentity.UsesLaunchArguments(executable, string.Join(" ", Array(launch, "arguments").Select(arg => arg.GetString()))) ||
                ApplicationIconIdentity.DedicatedBrowserApp(executable, appId);
            string path = !requiresAppId && ApplicationIconIdentity.ExecutablePath(executable) ? PathKey(executable) : "";
            // Two explicit app IDs take priority over a shared executable (such as a browser hosting a web app).
            bool settingsPin=settingsDock?.IsPin(item)??false;
            var matching = windowSources.Where(window=>settingsDock?.CanAssociate(item,window.Window,settingsPin)??true).Where(window => appId.Length > 0 && window.AppId.Length > 0
                ? appId.Equals(window.AppId, StringComparison.OrdinalIgnoreCase)
                : !window.DedicatedBrowserApp && path.Length > 0 && path == window.Key).Select(window => window.Window).ToArray();
            applicationSources.Add(id, (executable, appId, Flag(source, "customIcon"), requiresAppId, matching));
            if (Flag(item, "pinned"))
                foreach (var window in matching) pinnedWindows.Add(Text(window, "id"));
        }
        foreach (var (surfaceName, surface) in new[] { ("toolbar", toolbar), ("dock", dock) })
        {
            var groups = new JsonObject { ["isReorderDisabled"] = Flag(surface, "locked") };
            foreach (var section in Sections)
            {
                var rows = new JsonArray(); groups[section] = rows;
                foreach (var item in Array(Object(surface, "sections"), section))
                {
                    string id = Text(item, "id"), kind = Text(item, "kind");
                    var row = new JsonObject { ["id"] = id, ["key"] = id, ["nativeSurface"]=surfaceName, ["enabled"] = interactive, ["actionAvailable"] = interactive };
                    if (kind == "application")
                    {
                        string target = Text(item, "target");
                        var (executable, appId, customIcon, requiresAppId, matching) = applicationSources[id];
                        bool pinned = Flag(item, "pinned");
                        if (!pinned) matching = matching.Where(w => !pinnedWindows.Contains(Text(w, "id"))).ToArray();
                        if (!pinned && matching.Length == 0) continue;
                        foreach (var window in matching) configuredWindows.Add(Text(window, "id"));
                        if (!ApplicationIconIdentity.ExecutablePath(executable))
                        {
                            // An exact window association can supply the artwork for an opaque or migrated shortcut.
                            var candidates = matching.Select(window => Text(window, "executable"))
                                .Where(ApplicationIconIdentity.ExecutablePath).DistinctBy(PathKey).Take(2).ToArray();
                            if (candidates.Length == 1) executable = candidates[0];
                        }
                        string label=Text(item,"displayName");
                        if(surfaceName=="dock"&&id.StartsWith("native-running:",StringComparison.Ordinal)){
                            var first=matching.FirstOrDefault();
                            string title=ApplicationIconIdentity.DedicatedBrowserApp(executable,appId)?Text(first,"title",label):label;
                            label=RunningApplicationName(executable,appId,title,Text(first,"applicationName"));
                        }
                        row["icon"] = "native:application"; row["type"] = "AppOrFile"; row["path"] = target; row["iconExecutable"] = executable; row["umid"] = appId; row["label"] = label;
                        row["iconIdentity"] = ApplicationIconIdentity.ThemeIdentity(executable, appId, requiresAppId);
                        if (customIcon) row["customIcon"] = true;
                        row["pinned"] = pinned; row["preventPinning"] = !Flag(item, "allowPin", true);
                        row["windows"] = WindowLinks(matching, id);
                        if(surfaceName=="dock"&&DockMedia(media,executable,appId,mediaIdentities) is { } mediaEntry)row["dockMedia"]=mediaEntry;
                        if (item.TryGetProperty("launch", out var launch)) row["nativeLaunch"] = Copy(launch);
                        if(settingsDock is not null&&(settingsDock.IsPin(item)||matching.Any(window=>settingsDock.LegacyMatch(item,window))))settingsDock.Decorate(row);
                    }
                    else if (kind == "separator") row["type"] = "Separator";
                    else if (kind == "module")
                    {
                        string module = Text(item, "module");
                        if(surfaceName=="toolbar"&&NativeSystemBarDefaults.IsToolbarMusic(module)){
                            if(id!=musicOwner)continue; module="magic.music";
                        }
                        if (!NativePlacement.Bar(module, surfaceName)) continue;
                        row["nativeModule"] = module; row["type"] = "Plugin"; row["plugin"] = module switch { "magic.start"=>"@default/weg-start-menu", "magic.desktop"=>"@default/weg-show-desktop", "magic.recycle"=>"@default/weg-trash-bin", "magic.tray"=>"@magic/dock-system-tray", "magic.clock"=>"@magic/dock-calendar-popup", "magic.audio"=>"@magic/dock-media-popup", "magic.bluetooth"=>"@magic/dock-bluetooth-popup", "magic.keyboard"=>"@magic/dock-keyboard-selector", "magic.notifications"=>"@magic/dock-notifications", "magic.network"=>"@magic/dock-network-popup", "magic.power-menu" or "magic.battery"=>"@default/weg-power", _=>module };
                        var details = Modules.GetValueOrDefault(module, (module, "TbDeviceUnknown"));
                        row["label"] = details.Item1; row["content"] = new JsonArray(new JsonObject { ["kind"] = "icon", ["value"] = details.Item2 });
                        bool available = FillModule(module, row, systemSample, focused, providers);
                        if (module == NativePlacement.Screenshot) row["tooltip"] = "截图";
                        if (module == StageModule)
                        {
                            row[StagePreference] = stageEnabled;
                            row["tooltip"] = stageEnabled ? "关闭台前调度" : "开启台前调度";
                        }
                        if (module == NativeSystemBarDefaults.DockPinModule)
                        {
                            row["dockPinned"] = dockPinned;
                            row["tooltip"] = dockPinned ? "取消固定 Dock" : "固定 Dock";
                        }
                        row["dataAvailable"] = available;
                        if (!available) warnings.Add(new JsonObject { ["item"] = id, ["module"] = module, ["reason"] = "provider-not-connected" });
                    }
                    else if (kind == "compatibility")
                    {
                        row["type"] = "Plugin"; row["plugin"] = Text(item, "sourceModuleId"); row["label"] = "兼容组件"; row["compatibilityMetadataOnly"] = true;
                        warnings.Add(new JsonObject { ["item"] = id, ["reason"] = "compatibility-execution-deferred" });
                    }
                    else throw new InvalidDataException("Unknown presentation item kind.");
                    if(interactive && surfaceName=="toolbar" && kind=="module" && Text(item,"module")=="magic.tray")
                    {
                        row["module"]=id;
                        foreach(var icon in Array(Provider(providers,"tray"),"icons").Where(x=>Flag(x,"promoted")))
                        {
                            string trayId="tray:"+Text(icon,"id");
                            rows.Add(new JsonObject{["id"]=trayId,["key"]=trayId,["type"]="Tray",["module"]=id,["nativeTrayId"]=Text(icon,"id"),["nativeTrayVersion"]=Number(icon,"callbackVersion",-1),["lowerMenu"]=Flag(icon,"lowerMenu"),["imageVersion"]=Text(icon,"imageVersion"),["label"]=Text(icon,"tooltip"),["tooltip"]=Text(icon,"tooltip"),["icon"]="native:tray",["path"]=Text(icon,"executable"),["ownerHwnd"]=ulong.Parse(Text(icon,"ownerHwnd"),CultureInfo.InvariantCulture),["enabled"]=Flag(icon,"actionAvailable")});
                        }
                    }
                    rows.Add(row);
                }
            }
            result[surfaceName] = groups;
        }
        // A classic app may report its AUMID for only some document windows.
        // Associate the remaining windows when that executable has one app ID.
        var registeredIds = windowSources
            .Where(w => !(settingsDock?.Owns(w.Window)??false) && w.AppId.Length > 0 && !ApplicationIconIdentity.BrowserExecutable(w.Key) &&
                ApplicationIconIdentity.ExecutablePath(w.Key))
            .GroupBy(w => w.Key)
            .Select(group => (group.Key, Ids: group.Select(w => w.AppId).Distinct(StringComparer.OrdinalIgnoreCase).Take(2).ToArray()))
            .Where(entry => entry.Ids.Length == 1)
            .ToDictionary(entry => entry.Key, entry => entry.Ids[0]);
        foreach (var group in windowSources.Where(w => !configuredWindows.Contains(Text(w.Window,"id"))).GroupBy(w =>
        {
            string appId = w.AppId.Length > 0 ? w.AppId : registeredIds.GetValueOrDefault(w.Key, "");
            if (appId.Length > 0) return "aumid:" + appId;
            return w.Key.Length > 0 ? "path:" + w.Key : "window:" + Text(w.Window,"id");
        }, StringComparer.OrdinalIgnoreCase))
        {
            var source=group.First();
            var first=source.Window;
            string path=Text(first,"executable"),id="native-running:"+Text(first,"id");
            string appId=group.Select(w=>w.AppId).FirstOrDefault(value=>value.Length>0)??registeredIds.GetValueOrDefault(source.Key,"");
            bool webApp=ApplicationIconIdentity.DedicatedBrowserApp(path,appId);
            var row=new JsonObject { ["id"]=id, ["key"]=id, ["type"]="AppOrFile", ["nativeSurface"]="dock", ["icon"]="native:application", ["path"]=webApp?"":path, ["iconExecutable"]=path, ["umid"]=appId, ["label"]=RunningApplicationName(path,appId,Text(first,"title"),Text(first,"applicationName")), ["pinned"]=false, ["enabled"]=interactive, ["actionAvailable"]=interactive, ["windows"]=WindowLinks(group.Select(w=>w.Window),id) };
            if(settingsDock is not null&&settingsDock.Owns(first)){settingsDock.Decorate(row);row["label"]=CommunitySettingsDock.Label;}
            row["iconIdentity"] = ApplicationIconIdentity.ThemeIdentity(path, appId);
            if(DockMedia(media,path,appId,mediaIdentities) is { } mediaEntry)row["dockMedia"]=mediaEntry;
            result["dock"]!["center"]!.AsArray().Add(row);
        }
        if (interactive && snapshot.ValueKind == JsonValueKind.Object && snapshot.TryGetProperty("desktopParking", out var parked))
            ProjectParking(result["dock"]!.AsObject(), parked);
        if (interactive) ApplyDockOperationProgress(result["dock"]!.AsObject(), Provider(providers, "dock-progress"), windows);
        if (interactive)
        {
            result["dockSettings"]!["showEndTask"] = false;
            bool verified = Flag(snapshot, "uacPending");
            if (verified || Flag(snapshot, "taskbarReviewPending"))
            {
                // The only action for either row is to reveal the Windows taskbar.
                result["dock"]!["right"]!.AsArray().Add(new JsonObject
                {
                    ["id"] = "native:authorization", ["key"] = "native:authorization", ["type"] = "Uac",
                    ["label"] = verified ? "Windows 授权请求" : "查看 Windows 任务栏",
                    ["tooltip"] = verified ? "在 Windows 任务栏中查看授权请求" : "可能有等待确认的请求，点击查看 Windows 任务栏",
                    ["reviewOnly"] = !verified, ["enabled"] = true
                });
            }
        }
        result["toolbarModules"] = ToolbarModuleCatalog();
        result["dockModules"] = JsonArray.Create(Catalogs.Dock)!;
        var notifications=Provider(providers,"notifications");result["notificationAccess"]=Flag(notifications,"available")&&Text(notifications,"access")=="allowed";
        result["notificationKeys"]=new JsonArray(Array(notifications,"notifications").Take(256).Select(n=>(JsonNode?)JsonValue.Create(Text(n,"id"))).ToArray());
        var audio = Provider(providers, "audio");
        if (Flag(audio, "available"))
        {
            result["volume"] = Number(audio, "volume");
            result["volumeMuted"] = Flag(audio, "muted");
            var feedback = Object(audio, "feedback");
            if (feedback.ValueKind == JsonValueKind.Object) result["volumeFeedback"] = Copy(feedback);
        }
        return result;
    }
    private static void ApplyDockOperationProgress(JsonObject dock, JsonElement provider, JsonElement[] windows)
    {
        var operations = Array(provider, "operations");
        if (operations.Length == 0) return;
        var lookup = windows.ToLookup(window => Text(window, "id"), StringComparer.Ordinal);
        var rows = Sections.SelectMany(section => dock[section]!.AsArray()).OfType<JsonObject>()
            .Where(row => row["type"]?.GetValue<string>() == "AppOrFile")
            .Select(row => (Row: row, WindowLinks: row["windows"]!.AsArray()
                .SelectMany(link => lookup[link!["nativeWindowId"]!.GetValue<string>()]).ToArray())).ToArray();

        string focused = Text(windows.FirstOrDefault(window => Flag(window, "focused")), "hwnd");
        foreach (var operation in operations.OrderByDescending(operation => Text(operation, "hwnd") == focused))
        {
            string hwnd = Text(operation, "hwnd"), created = Text(operation, "processCreated");
            string state = Text(operation, "state");
            double pid = Number(operation, "pid"), fraction = Number(operation, "fraction", double.NaN);
            if (hwnd.Length == 0 || created.Length == 0 || pid <= 0 || !double.IsFinite(fraction) ||
                fraction is < 0 or > 1 || state is not ("normal" or "paused" or "error" or "indeterminate"))
                continue;

            bool SameProcess(JsonElement window) => Number(window, "pid") == pid && Text(window, "processCreated") == created;
            bool ExactWindow(JsonElement window) => SameProcess(window) && Text(window, "hwnd") == hwnd;
            if (windows.Any(window => Text(window, "hwnd") == hwnd && !SameProcess(window))) continue;
            var candidates = rows.Where(row => row.WindowLinks.Any(ExactWindow)).Take(2).ToArray();
            if (candidates.Length == 0) candidates = rows.Where(row => row.WindowLinks.Any(SameProcess)).Take(2).ToArray();
            if (candidates.Length == 0)
            {
                string executable = Text(operation, "executable");
                if (!ApplicationIconIdentity.ExecutablePath(executable) || ApplicationIconIdentity.BrowserExecutable(executable))
                    continue;
                // Owned copy/archive dialogs may have no separate taskbar window.
                // Match an exact executable only when it identifies one Dock entry.
                string path = PathKey(executable);
                candidates = rows.Where(row => PathKey(row.Row["iconExecutable"]!.GetValue<string>()) == path).Take(2).ToArray();
            }
            if (candidates.Length != 1) continue;
            var (target, links) = candidates[0];
            if (target.ContainsKey("dockProgress")) continue;

            var anchor = links.FirstOrDefault(ExactWindow);
            if (anchor.ValueKind != JsonValueKind.Object) anchor = links.FirstOrDefault(SameProcess);
            if (anchor.ValueKind != JsonValueKind.Object) anchor = links.FirstOrDefault();
            target["dockProgress"] = new JsonObject {
                ["fraction"] = fraction, ["state"] = state, ["windowId"] = Text(anchor, "id")
            };
        }
    }

    private static string RunningApplicationName(string path,string appId,string title,string registeredName,bool allowExecutableFallback=true)
    {
        if(ApplicationIconIdentity.DedicatedBrowserApp(path,appId))
            return string.IsNullOrWhiteSpace(registeredName)?title:registeredName;
        string? known=Path.GetFileName(path).ToLowerInvariant() switch
        {
            "msedge.exe"=>"Microsoft Edge",
            "chrome.exe"=>"Google Chrome",
            "explorer.exe"=>"文件资源管理器",
            "qqmusic.exe"=>"QQ音乐",
            "cloudmusic.exe"=>"网易云音乐",
            "spotify.exe"=>"Spotify", // Existing media label, now shared with the Dock resolver.
            "weixin.exe" or "wechat.exe"=>"微信",
            "steam.exe" or "steamwebhelper.exe"=>"Steam",
            "notepad.exe"=>"记事本",
            "excel.exe"=>"Microsoft Excel",
            "taskmgr.exe"=>"任务管理器",
            _=>null
        };
        if(known is not null)return known;
        return NativeSystemPanel.ApplicationName(path,allowExecutableFallback&&appId.Length>0?appId.Split('!')[0]:title,allowExecutableFallback);
    }

    // One bounded index per snapshot, shared by names and Dock ownership.
    // SMTC exposes no PID: bare executable aliases need one observed full path.
    private sealed class MediaIdentities
    {
        internal readonly JsonElement[] Windows;
        private readonly bool complete;
        private readonly Dictionary<string,string[]> aliases,appPaths,pathApps;
        internal MediaIdentities(JsonElement[] windows,bool complete)
        {
            Windows=windows;this.complete=complete;
            var paths=windows.Where(w=>ApplicationIconIdentity.ExecutablePath(Text(w,"executable")))
                .Select(w=>(Path:PathKey(Text(w,"executable")),File:Path.GetFileName(Text(w,"executable")),App:Text(w,"aumid"))).ToArray();
            aliases=paths.GroupBy(w=>w.File,StringComparer.OrdinalIgnoreCase).ToDictionary(g=>g.Key,g=>g.Select(w=>w.Path).Distinct().Take(2).ToArray(),StringComparer.OrdinalIgnoreCase);
            appPaths=paths.Where(w=>w.App.Length>0).GroupBy(w=>w.App,StringComparer.OrdinalIgnoreCase).ToDictionary(g=>g.Key,g=>g.Select(w=>w.Path).Distinct().Take(2).ToArray(),StringComparer.OrdinalIgnoreCase);
            pathApps=paths.GroupBy(w=>w.Path).ToDictionary(g=>g.Key,g=>g.Select(w=>w.App).Where(id=>id.Length>0).Distinct(StringComparer.OrdinalIgnoreCase).Take(2).ToArray());
        }
        internal bool Matches(string source,string executable,string aumid)
        {
            if(string.IsNullOrWhiteSpace(source))return false;
            if(aumid.Length>0&&source.Equals(aumid,StringComparison.OrdinalIgnoreCase))
                return !appPaths.TryGetValue(aumid,out var appOwners)||appOwners.Length==1;
            string key=PathKey(executable);
            if(key.Length==0||pathApps.TryGetValue(key,out var ids)&&ids.Length>1)return false;
            if(Path.IsPathFullyQualified(source))return PathKey(source)==key;
            if(!complete||!source.Equals(Path.GetFileName(executable),StringComparison.OrdinalIgnoreCase))return false;
            return aliases.TryGetValue(source,out var owners)&&owners.Length==1&&owners[0]==key;
        }
    }
    private static JsonObject MediaApplicationNames(JsonElement[] sessions,MediaIdentities identities)
    {
        var names=new JsonObject();
        foreach(var group in sessions.Where(s=>!string.IsNullOrWhiteSpace(Text(s,"id"))).GroupBy(s=>Text(s,"id")).Take(32)){
            if(group.Count()!=1)continue;
            var session=group.Single();string source=Text(session,"appId"),name="媒体应用";
            var candidates=identities.Windows.Where(w=>identities.Matches(source,Text(w,"executable"),Text(w,"aumid"))).ToArray();
            if(candidates.Length>0&&candidates.Select(w=>PathKey(Text(w,"executable"))).Distinct().Count()==1){
                var window=candidates[0];
                name=RunningApplicationName(Text(window,"executable"),Text(window,"aumid"),"媒体应用",Text(window,"applicationName"),false);
            }
            if(string.IsNullOrWhiteSpace(name)||name.Length>512||name.Any(char.IsControl))name="媒体应用";
            names[group.Key]=new JsonObject{["appId"]=source,["name"]=name};
        }
        return names;
    }

    internal static JsonElement ApplicationMedia(JsonElement media, JsonElement snapshot, string executable, string aumid, bool packaged = false)
    {
        var rows = Array(media, "sessions");
        // A classic source must prove the AUMID belongs to this path, not just
        // repeat a shared or reused opaque app ID from another executable.
        if (!packaged && !Array(snapshot, "windows").Any(w => PathKey(Text(w, "executable")) == PathKey(executable) && Text(w, "aumid").Equals(aumid, StringComparison.OrdinalIgnoreCase))) aumid = "";
        var match = DockMedia(rows, executable, aumid, new MediaIdentities(Array(snapshot, "windows"), !Flag(snapshot, "windowsTruncated")));
        return match is null ? default : rows.FirstOrDefault(row => Text(row, "id") == match["id"]!.GetValue<string>());
    }
    private static JsonObject? DockMedia(JsonElement[] sessions,string executable,string aumid,MediaIdentities identities)
    {
        if(sessions.Length==0)return null;
        string file=Path.GetFileName(executable),name=file.ToLowerInvariant();
        if(name is "msedge.exe" or "chrome.exe" or "chromium.exe" or "firefox.exe" or "brave.exe" or "vivaldi.exe" or "opera.exe" or "qqbrowser.exe")return null;

        var matches=sessions.Where(session=>{
            string source=Text(session,"appId"),type=Text(session,"playbackType");
            bool identity=identities.Matches(source,executable,aumid);
            bool supported=type.Equals("music",StringComparison.OrdinalIgnoreCase)||type.Length==0||type.Equals("unknown",StringComparison.OrdinalIgnoreCase);
            return identity&&supported&&!string.IsNullOrWhiteSpace(Text(session,"id"))&&
                !string.IsNullOrWhiteSpace(Text(session,"trackId"))&&!string.IsNullOrWhiteSpace(Text(session,"title"));
        }).ToArray();
        if(matches.Length==0)return null;
        var selected=matches.Length==1?matches:matches.Where(s=>Number(s,"status")==4).ToArray();
        if(selected.Length!=1)selected=matches.Where(s=>Flag(s,"current")).ToArray();
        if(selected.Length!=1)return null;
        var active=selected[0];
        var data=new JsonObject { ["playing"]=Number(active,"status")==4 };
        foreach(var key in new[]{"id","trackId","title","artist"})data[key]=Text(active,key);
        foreach(var key in new[]{"canPlay","canPause","canPrevious","canNext","hasArtwork"})data[key]=Flag(active,key);
        double status = Number(active, "status"), duration = Number(active, "durationMs");
        if (status is 4 or 5 && double.IsFinite(duration) && duration > 0)
        {
            double position = Number(active, "positionMs"), updated = Number(active, "positionUpdatedUnixMs");
            double rate = Number(active, "playbackRate", 1);
            if (double.IsFinite(position) && double.IsFinite(updated) && double.IsFinite(rate))
                data["progress"] = new JsonObject {
                    ["positionMs"] = Math.Clamp(position, 0, duration), ["durationMs"] = duration,
                    ["updatedUnixMs"] = updated, ["rate"] = status == 4 ? Math.Clamp(rate, 0, 8) : 0
                };
        }
        return data;
    }

    private static JsonObject Settings(JsonElement surface,bool dock=false)
    {
        var result = new JsonObject { ["isReorderDisabled"] = Flag(surface, "locked") };
        if(dock)lock(PreviewMotionLock){
            // Hidden tuning is sampled once per adapter lifetime. Later config
            // snapshots cannot alter the Dock settings signature through it.
            if(!previewMotionRead){var motion=Object(surface,"previewMotion");previewMotion=motion.ValueKind==JsonValueKind.Object?Copy(motion):null;previewMotionRead=true;}
            if(previewMotion is not null)result["previewMotion"]=previewMotion.DeepClone();
        }
        var appearance = Object(surface, "appearance");
        if (appearance.ValueKind == JsonValueKind.Object)
            foreach (var property in appearance.EnumerateObject())
                if (AppearanceNames.TryGetValue(property.Name, out var name)) result[name] = Copy(property.Value);
                else throw new InvalidDataException("Unknown native appearance key.");
        return result;
    }
    private static bool FillModule(string module, JsonObject row, JsonElement system, JsonElement focused, IReadOnlyDictionary<string, JsonElement> providers)
    {
        var audio = Provider(providers, "audio"); var input = Provider(providers, "input");
        string? label = null; bool available = false;
        switch (module)
        {
            case "magic.tray": available=Flag(Provider(providers,"tray"),"available"); break;
            case "magic.brand": row["content"]=new JsonArray(new JsonObject{["kind"]="icon",["value"]=ComputerBrand.Current.Icon});row["tooltip"]=ComputerBrand.Current.Name+" · 用户";available=true;break;
            case "magic.user": case "magic.power-menu": case "magic.quick-settings": case "magic.start": case "magic.desktop": case "magic.recycle":
            case AiWebModule: case StageModule: case NativePlacement.Screenshot: case NativeSystemBarDefaults.DockPinModule: available=true; break;
            case "magic.clock": row["clock"] = true; row["dockClock"] = true; available = true; break;
            case "magic.memory": if (system.ValueKind == JsonValueKind.Object) { label = Percent(Number(system, "memoryLoadPercent")); available = true; } break;
            case "magic.cpu": if (system.ValueKind == JsonValueKind.Object && system.TryGetProperty("cpuPercent", out var cpu) && cpu.ValueKind == JsonValueKind.Number) { label = Percent(cpu.GetDouble()); available = true; } break;
            case "magic.gpu":var gpu=Object(Object(system,"metrics"),"gpu");if(Flag(gpu,"available")){label=Percent(Number(gpu,"percent"));available=true;}break;
            case "magic.storage":var disks=Array(Object(system,"metrics"),"storage");if(disks.Length>0){double total=disks.Sum(x=>Number(x,"totalBytes")),free=disks.Sum(x=>Number(x,"availableBytes"));label=total>0?Percent((1-free/total)*100):"—";available=total>0;}break;
            case "magic.network-usage":if(system.ValueKind==JsonValueKind.Object&&system.TryGetProperty("receivedBytesPerSecond",out _)){label="↓ "+TransferRate(Number(system,"receivedBytesPerSecond"))+" ↑ "+TransferRate(Number(system,"sentBytesPerSecond"));available=true;}break;
            case "magic.battery": var power = Object(system, "power"); if (power.ValueKind == JsonValueKind.Object && power.TryGetProperty("batteryPercent", out var battery) && battery.ValueKind == JsonValueKind.Number) { label = Percent(battery.GetDouble()); row["batteryPercent"]=battery.GetDouble(); row["acLineStatus"] = Number(power, "acLineStatus"); available = true; } break;
            case "magic.audio": if (Flag(audio, "available")) { label = Percent(Number(audio, "volume") * 100); row["dockVolume"] = Number(audio, "volume"); row["dockMuted"] = Flag(audio, "muted"); available = true; } break;
            case "magic.keyboard": var selected = Array(input, "layouts").FirstOrDefault(x => Flag(x, "selected")); if (selected.ValueKind == JsonValueKind.Object) { label = Text(selected, "locale");if(label.StartsWith("zh",StringComparison.OrdinalIgnoreCase)&&Flag(input,"imeAvailable"))label=Flag(input,"imeOpen")&&Flag(input,"imeNative")?"中":"英";else label=label.Split('-')[0].ToUpperInvariant(); row["dockLanguage"] = label; available = true; } break;
            case "magic.focused-title": label = Text(focused, "title"); available = focused.ValueKind == JsonValueKind.Object; row["inline"] = true; break;
            case "magic.focused-app": label = Path.GetFileNameWithoutExtension(Text(focused, "executable")); available = focused.ValueKind == JsonValueKind.Object; break;
            case "magic.bluetooth": var bluetooth=Provider(providers,"bluetooth"); available=Flag(bluetooth,"available");row["bluetoothOn"]=Flag(bluetooth,"radioOn");row["dockConnected"]=Array(bluetooth,"devices").Any(x=>Flag(x,"connected")); break;
            case "magic.network":
                var wifi=Provider(providers,"wifi");var connection=NativeNetworkConnection.Read(wifi);
                available=Flag(wifi,"available");row["networkStateKnown"]=connection.Known;
                row["networkMedium"]=connection.Medium;row["dockOnline"]=connection.Online;
                row["label"]=connection.Label;row["tooltip"]=connection.Label;
                row["dockWifi"]=connection.Medium=="wifi";row["wifiSignal"]=connection.Signal;break;
            case "magic.notifications": var notifications=Provider(providers,"notifications");available=Flag(notifications,"available");row["hasNotifications"]=Array(notifications,"notifications").Length>0;break;
            case "magic.music": case "magic.player": var media=Provider(providers,"media");available=Flag(media,"available");var player=CurrentMedia(media);row["type"]=module=="magic.music"?"Music":"Media";row["lyricsText"]="";row["hasPlayer"]=player.ValueKind==JsonValueKind.Object;if(player.ValueKind==JsonValueKind.Object){row["nativeSessionId"]=Text(player,"id");row["nativeTrackId"]=Text(player,"trackId");foreach(string capability in new[]{"canPlay","canPause","canPrevious","canNext"})row[capability]=Flag(player,capability);row["label"]=Text(player,"title");row["artist"]=Text(player,"artist");row["playing"]=Number(player,"status")==4;}break;
        }
        if (label is not null) { row["label"] = label; row["content"]!.AsArray().Add(new JsonObject { ["kind"] = "text", ["value"] = label }); }
        return available;
    }
    internal static JsonElement CurrentMedia(JsonElement media) => Array(media,"sessions")
        .OrderByDescending(s=>Number(s,"status")==4).ThenByDescending(s=>Flag(s,"current")).FirstOrDefault();
    private static readonly string[] TransferRateUnits = ["KB/s", "MB/s", "GB/s"];

    internal static string TransferRate(double bytes)
    {
        const double kilo = 1000;
        // Promote at the rounding boundary so 1000 never appears in a slot.
        const double promoteAt = 999.5;
        double value = double.IsFinite(bytes) ? Math.Max(0, bytes) / kilo : 0;
        int unit = 0;
        while (value >= promoteAt && unit < TransferRateUnits.Length - 1)
        {
            value /= kilo;
            unit++;
        }
        if (value >= promoteAt) return "999+ GB/s";
        double rounded = Math.Round(value, unit == 0 || value >= 100 ? 0 : 1, MidpointRounding.AwayFromZero);
        return rounded.ToString("0.#", CultureInfo.InvariantCulture) + " " + TransferRateUnits[unit];
    }
}
