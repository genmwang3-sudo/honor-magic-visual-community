using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows.Threading;
using System.Security.Cryptography;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;
public static class SelfTests
{
    public static void Run(string root,string output)
    {
        var folder=Path.Combine(root,"evidence","preview","state-tests-"+DateTime.UtcNow.ToString("yyyyMMdd-HHmmss-fff"));Directory.CreateDirectory(folder);
        var results=new List<object>();
        void Check(string name,Action test){test();results.Add(new{name,pass=true});}
        void Expect(bool value,string text){if(!value)throw new InvalidOperationException(text);}
        DesktopDockSurfaceTests.Run(folder,Check,Expect);
        Check("notification-origin-conservative-display", () => NotificationOriginsTests.Run(Expect));
        Check("continuous-corner-preferences", () => ContinuousCornerPreferencesTests.Run(Path.Combine(folder, "corner-preferences"), Expect));
        Check("notification-hints-persistence-and-routing", () =>
        {
            string hintRoot = Path.Combine(folder, "notification-hint-settings");
            var hints = new NotificationHintSettings(hintRoot);
            Expect(hints.Current == new NotificationHintPreferences(), "Missing hint preferences changed legacy defaults");
            Task.WhenAll(hints.Set(NotificationHintKind.Volume, false), hints.Set(NotificationHintKind.Application, false),
                hints.Set(NotificationHintKind.Brightness, false), hints.Set(NotificationHintKind.Volume, true),
                hints.Set(NotificationHintKind.InputMethod, false)).GetAwaiter().GetResult();
            var saved = new NotificationHintSettings(hintRoot).Current;
            Expect(saved == new NotificationHintPreferences { Brightness = false, InputMethod = false, Application = false } &&
                saved == hints.Committed, "Rapid category edits lost an independent change");
            var provider = JsonSerializer.SerializeToElement(new { notifications = new [] {
                new { id = "app:3", appId = "Owned.Application", appName = "App", createdFileTime = "134100000000000003", text = new[] { "newest" } },
                new { id = "app:2", appId = "MSEdge.Default", appName = "Edge", createdFileTime = "134100000000000002", text = new[] { "site" } },
                new { id = "app:1", appId = "Chrome._crx_example", appName = "Web app", createdFileTime = "134100000000000001", text = new[] { "PWA" } } } });
            var projected = new System.Text.Json.Nodes.JsonObject { ["notificationAccess"] = true, ["flyouts"] = new System.Text.Json.Nodes.JsonObject { ["enabled"] = true } };
            saved.Project(projected, default, provider, quiet:false);
            Expect(projected["notification"]?["key"]?.GetValue<string>() == "app:2" &&
                projected["notification"]?["browser"]?.GetValue<bool>() == true, "The newest disabled app suppressed the browser toast behind it");
            Expect(projected["silenceWindowsNotificationBanners"]?.GetValue<bool>() == false, "Mixed routing did not restore Windows banners");
            Expect(projected["flyouts"]?["showVolumeChange"]?.GetValue<bool>() == true &&
                projected["flyouts"]?["showBrightnessChange"]?.GetValue<bool>() == false &&
                projected["flyouts"]?["showInputMethodChange"]?.GetValue<bool>() == false, "OSD preferences crossed categories");
            var appsOnly = saved with { Application = true, Browser = false };
            appsOnly.Project(projected, default, provider, quiet:false);
            Expect(projected["notification"]?["key"]?.GetValue<string>() == "app:3" &&
                projected["silenceWindowsNotificationBanners"]?.GetValue<bool>() == false, "App-only routing blocked browser fallback");
            (saved with { Browser = false }).Project(projected, default, provider, quiet:true);
            Expect(!projected.ContainsKey("notification") && projected["silenceWindowsNotificationBanners"]?.GetValue<bool>() == true,
                "Community quiet did not cover Windows fallback");
            (saved with { Application = true }).Project(projected, default, provider, quiet:false);
            Expect(projected["silenceWindowsNotificationBanners"]?.GetValue<bool>() == true, "Both enabled categories stopped taking over");
            projected["notificationAccess"] = false;
            (saved with { Application = true }).Project(projected, default, provider, quiet:false);
            Expect(projected["silenceWindowsNotificationBanners"]?.GetValue<bool>() == false, "Windows banners silenced without notification access");
        });
        Check("dock-taskbar-prompt-is-one-temporary-system-entry", () =>
        {
            var config = NativeSystemBarDefaults.CreateInstalledConfiguration();
            string original = config.ToJsonString();
            foreach (bool interactive in new[]{false, true})
            foreach (bool verified in new[]{false, true})
            foreach (bool review in new[]{false, true})
            {
                var snapshot = JsonSerializer.SerializeToElement(new { protocol = NativeSystemClient.Protocol,
                    uacPending = verified, taskbarReviewPending = review });
                var view = NativeSystemPresentation.Project(snapshot, JsonSerializer.SerializeToElement(config), interactive: interactive);
                var entries = view["dock"]!["right"]!.AsArray().Where(row => row?["type"]?.GetValue<string>() == "Uac").ToArray();
                Expect(entries.Length == (interactive && (verified || review) ? 1 : 0), "Incorrect prompt count or preview mutation.");
                if (entries.Length == 0) continue;
                var entry = entries[0]!.AsObject();
                Expect(entry["id"]!.GetValue<string>() == "native:authorization" && entry["reviewOnly"]!.GetValue<bool>() == !verified &&
                    entry["label"]!.GetValue<string>() == (verified ? "Windows 授权请求" : "查看 Windows 任务栏") &&
                    !entry.ContainsKey("windows") && !entry.ContainsKey("path") && !entry.ContainsKey("command"), "Taskbar review was treated as an app or verified request.");
            }
            Expect(config.ToJsonString() == original, "A temporary taskbar entry was persisted.");
        });
        Check("dock-pin-default-is-added-once-and-preserves-auto-hide", () =>
        {
            const string module = NativeSystemBarDefaults.DockPinModule;
            const string preference = NativeSystemBarDefaults.DockPinnedPreference;
            var config = NativeSystemBarDefaults.CreateInstalledConfiguration();
            var dock = config["dock"]!.AsObject();
            var right = dock["sections"]!["right"]!.AsArray();
            var defaults = right.Select(row => row!["module"]!.GetValue<string>()).ToArray();
            Expect(defaults.SequenceEqual(["magic.recycle", NativePlacement.Screenshot, module, "magic.tray"]) &&
                config["preferences"]![preference]!.GetValue<bool>() == false, "Default pin module or inactive state differs.");

            right.RemoveAt(2);
            config["preferences"]!.AsObject().Remove(preference);
            dock["appearance"]!["autoHide"] = "Always";
            Expect(NativeSystemBarDefaults.EnsureDockPinDefault(config) &&
                right.Select(row => row!["module"]!.GetValue<string>()).SequenceEqual(defaults) &&
                !NativeSystemBarDefaults.EnsureDockPinDefault(config), "Upgrading the Dock did not preserve item order.");
            var toolbar = config["toolbar"]!["sections"]!["right"]!.AsArray();
            toolbar.Add(new JsonObject { ["id"] = "toolbar:custom-pin", ["kind"] = "module", ["module"] = module });
            config["preferences"]![preference] = true;
            var snapshot = JsonSerializer.SerializeToElement(new { protocol = NativeSystemClient.Protocol });
            var view = NativeSystemPresentation.Project(snapshot, JsonSerializer.SerializeToElement(config), interactive:true);
            Expect(view["dockSettings"]!["dockPinned"]!.GetValue<bool>() && view["dockSettings"]!["hideMode"]!.GetValue<string>() == "Always",
                "Holding the Dock replaced the user's prior hide mode.");
            foreach (string surface in new[] { "dock", "toolbar" })
            {
                var row = view[surface]!["right"]!.AsArray().Single(item => item!["nativeModule"]?.GetValue<string>() == module);
                Expect(row!["dockPinned"]!.GetValue<bool>() && row["actionAvailable"]!.GetValue<bool>(), "Dock pin did not project on " + surface);
            }

            right.RemoveAt(2);
            Expect(!NativeSystemBarDefaults.EnsureDockPinDefault(config) && right.Count == 3,
                "A removed pin module was inserted again.");
        });
        Check("dock-pin-distinguishes-clone-and-extended-screens-and-keeps-offline-pins", () =>
        {
            var config = NativeSystemBarDefaults.CreateInstalledConfiguration();
            var prefs = config["preferences"]!.AsObject();
            prefs[NativeSystemBarDefaults.DockPinnedPreference] = true;
            JsonObject Project(int secondLeft)
            {
                var displays = new[]
                {
                    new { id = "DISPLAY1", primary = true, left = 0, top = 0, width = 1920, height = 1080 },
                    new { id = "DISPLAY2", primary = false, left = secondLeft, top = 0, width = 1920, height = 1080 }
                };
                return NativeSystemPresentation.Project(JsonSerializer.SerializeToElement(new { protocol = NativeSystemClient.Protocol, displays }),
                    JsonSerializer.SerializeToElement(config), displayIdentities: new Dictionary<string, string>
                    { ["DISPLAY1"] = "hardware-a", ["DISPLAY2"] = "hardware-b" });
            }

            var clone = Project(0);
            Expect(!clone["dockPinDisplayChoice"]!.GetValue<bool>() && clone["monitors"]![0]!["dockPinned"]!.GetValue<bool>() &&
                !clone["monitors"]![1]!["dockPinned"]!.GetValue<bool>(), "A cloned surface was treated as an independent docking target.");
            var extended = Project(-1920);
            Expect(extended["dockPinDisplayChoice"]!.GetValue<bool>() && !extended["monitors"]![1]!["dockPinned"]!.GetValue<bool>(),
                "Extending the displays copied the legacy primary pin onto the secondary screen.");

            prefs[NativeDockPin.DisplaysPreference] = new JsonArray("hardware-b", "unplugged");
            extended = Project(-1920);
            Expect(!extended["monitors"]![0]!["dockPinned"]!.GetValue<bool>() && extended["monitors"]![1]!["dockPinned"]!.GetValue<bool>(),
                "The per-screen pin was projected onto the wrong display.");
            var projectedView = JsonSerializer.SerializeToElement(extended);
            Expect(NativeSystemPanel.DockPinned(projectedView), "The Control Center did not reflect the selected secondary screen.");
            var monitorRows = NativeSystemPanel.Array(projectedView, "monitors");
            var offered = NativeSystemPanel.Build(NativePopupIds.DockPinDisplay,
                new NativeSystemPresentationSession.Published(default, default, new Dictionary<string, JsonElement>()),
                stageDisplays: projectedView);
            var rows = offered.Data["rows"]!.AsArray();
            Expect(rows.Count == 3 && !rows[0]!["active"]!.GetValue<bool>() && rows[1]!["active"]!.GetValue<bool>() &&
                offered.Commands["dock-pin-display:1"].Arguments["key"]!.GetValue<string>() == "hardware-b",
                "The picker omitted a display, lost its toggle state, or targeted the wrong device.");
            var targets = NativeDockPin.Targets(monitorRows);
            var saved = NativeDockPin.Read(JsonSerializer.SerializeToElement(prefs), targets);
            var keys = targets.Select(screen => NativeSystemPanel.Text(screen, "dockPinKey")).ToArray();
            Expect(NativeDockPin.Change(saved, keys, null) && saved.SetEquals(["hardware-a", "hardware-b", "unplugged"]) &&
                !NativeDockPin.Change(saved, keys, null) && saved.SetEquals(["unplugged"]),
                "All screens did not toggle together while preserving an unplugged screen.");
        });
        Check("status-card-uses-toolbar-usage-per-metric", () =>
        {
            Expect(CompositionCardData.BarUsage(JsonSerializer.SerializeToElement(new { cpuPercent=0, metrics=new { gpu=new { available=true, percent=23.5 } } })) == (0d,23.5d),
                "Zero CPU or the toolbar GPU sample was discarded.");
            Expect(CompositionCardData.BarUsage(JsonSerializer.SerializeToElement(new { cpuPercent=37, metrics=new { gpu=new { available=false, percent=0 } } })) == (37d,(double?)null),
                "An unavailable GPU discarded CPU usage or produced a false zero.");
        });
        Check("honor-tray-lower-anchor-default", () =>
        {
            Expect(NativeSystemUiSession.DefaultLowerTrayMenu(@"C:\Program Files\HONOR\PCManager\PCManagerTray.exe") &&
                !NativeSystemUiSession.DefaultLowerTrayMenu(@"C:\Other\PCManagerTray.exe"), "Tray menu default did not match its owner.");
        });
        Check("cpu-temperature-requires-an-identified-cpu-sensor", () =>
        {
            Expect(CompositionCardData.IsCpuZone(@"\_TZ.CPU0") && CompositionCardData.IsCpuZone(@"\_TZ.TCPU") &&
                !CompositionCardData.IsCpuZone(@"\_TZ.TZ00") && !CompositionCardData.IsCpuZone(@"\_SB.GPU0"),
                "An unnamed or non-CPU thermal region is reported as CPU temperature.");
            Expect(CompositionCardData.IsCpuPackageSensor("/intelcpu/0/temperature/21", "CPU Package") &&
                CompositionCardData.IsCpuPackageSensor("/amdcpu/0/temperature/0", "Core (Tctl/Tdie)") &&
                !CompositionCardData.IsCpuPackageSensor("/lpc/0/temperature/0", "CPU Package") &&
                !CompositionCardData.IsCpuPackageSensor("/intelcpu/0/temperature/22", "Distance to TjMax"),
                "CPU sensor selection accepted a different component or a distance value.");
        });
        Check("control-center-dock-pin-tracks-the-native-dock", () =>
        {
            const string module = NativeSystemBarDefaults.DockPinModule;
            const string tileId = "center:tile:" + module;
            var config = NativeSystemBarDefaults.CreateInstalledConfiguration();
            var snapshot = JsonSerializer.SerializeToElement(new { protocol = NativeSystemClient.Protocol });
            var state = new NativeSystemPresentationSession.Published(default, default, new Dictionary<string, JsonElement>());
            var center = new NativeControlCenter.View([new(module, "固定", "pin")], [], false);
            foreach (bool pinned in new[] { false, true, false })
            {
                config["preferences"]![NativeSystemBarDefaults.DockPinnedPreference] = pinned;
                var view = NativeSystemPresentation.Project(snapshot, JsonSerializer.SerializeToElement(config));
                var panel = NativeSystemPanel.Build("@magic/quick-settings", state, controlCenter: center,
                    stageDisplays: JsonSerializer.SerializeToElement(view));
                var tile = panel.Data["rows"]!.AsArray().Single(row => row?["id"]?.GetValue<string>() == tileId);
                Expect(tile!["active"]!.GetValue<bool>() == pinned && panel.Commands[tileId].Local == "dock-pin-toggle",
                    "The Control Center pin did not follow the Dock state or offer the same action.");
            }

            var extended = JsonSerializer.SerializeToElement(new
            {
                dockSettings = new { dockPinned = false },
                monitors = new[] { new { dockPinned = false }, new { dockPinned = true } }
            });
            var extendedPanel = NativeSystemPanel.Build("@magic/quick-settings", state, controlCenter: center, stageDisplays: extended);
            var extendedTile = extendedPanel.Data["rows"]!.AsArray().Single(row => row?["id"]?.GetValue<string>() == tileId);
            Expect(extendedTile!["active"]!.GetValue<bool>(), "The display chooser's pinned state was lost in the Control Center.");
        });
        Check("page-module-is-native-on-both-surfaces-and-migrates-legacy-visibility-once", () =>
        {
            const string module = NativeSystemBarDefaults.PageModule;
            JsonArray Items(JsonObject config, string surface, string section) => config[surface]!["sections"]![section]!.AsArray();
            bool Has(JsonObject config, string surface) => new[] { "left", "center", "right" }.Any(section =>
                Items(config, surface, section).Any(row => row?["module"]?.GetValue<string>() == module));
            JsonObject Legacy()
            {
                var restored = NativeSystemBarDefaults.CreateInstalledConfiguration(false);
                restored["preferences"]!.AsObject().Remove("pageModuleMigrated");
                return restored;
            }

            var hidden = Legacy();
            Expect(NativeSystemBarDefaults.MigratePageModule(hidden, false) && !Has(hidden, "toolbar") &&
                !NativeSystemBarDefaults.MigratePageModule(hidden, true),
                "A previously disabled page strip was switched on or migrated again.");
            var config = Legacy();
            Expect(NativeSystemBarDefaults.MigratePageModule(config, true) && Has(config, "toolbar") && !Has(config, "dock"),
                "Page module migration did not preserve the legacy toolbar-only display.");
            var bar = Items(config, "toolbar", "left");
            bar.Remove(bar.Single(row => row?["module"]?.GetValue<string>() == module));
            Expect(!NativeSystemBarDefaults.MigratePageModule(config, true) && !Has(config, "toolbar"),
                "Removing the toolbar page module was overridden on startup.");

            Items(config, "dock", "right").Add(new JsonObject { ["id"] = "fixture-pages", ["kind"] = "module", ["module"] = module });
            var view = NativeSystemPresentation.Project(JsonSerializer.SerializeToElement(new { protocol = NativeSystemClient.Protocol }),
                JsonSerializer.SerializeToElement(config), interactive: true);
            foreach (string surface in new[] { "toolbar", "dock" })
            {
                var entry = view[surface + "Modules"]!.AsArray().Single(node => node?["id"]?.GetValue<string>() == module);
                Expect(entry!["icon"]!.GetValue<string>() == "module-menu:" + module, "The page module is missing its catalog icon.");
            }
            Expect(view["dock"]!["right"]!.AsArray().Any(node => node?["nativeModule"]?.GetValue<string>() == module) &&
                !Has(config, "toolbar") && NativeControlCenter.Catalog(JsonSerializer.SerializeToElement(view)).Any(row => row.Id == module && row.Enabled),
                "The Dock or Control Center no longer shares the native module catalog.");
        });
        Check("snipping-notices-associate-owned-files-and-offer-copy-separately", () =>
        {
            string screenshots = Path.Combine(folder, "capture-screenshots");
            string recordings = Path.Combine(folder, "capture-recordings");
            Directory.CreateDirectory(screenshots);
            Directory.CreateDirectory(recordings);
            var localTime = new DateTime(2026, 11, 27, 11, 50, 10, DateTimeKind.Local);
            var time = localTime.ToUniversalTime();
            string Taken(string name, DateTime when, string extension, string directory) => Path.Combine(directory,
                name + " " + when.ToLocalTime().ToString("yyyy-MM-dd HHmmss", System.Globalization.CultureInfo.InvariantCulture) + extension);
            string screenshot = Taken("屏幕截图", time, ".png", screenshots);
            var bitmap = BitmapSource.Create(2, 2, 96, 96, PixelFormats.Bgra32, null, Enumerable.Repeat((byte)255, 16).ToArray(), 8);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bitmap));
            using (var stream = File.Create(screenshot)) encoder.Save(stream);
            File.SetCreationTimeUtc(screenshot, time);
            File.SetLastWriteTimeUtc(screenshot, time);
            File.WriteAllText(Path.Combine(screenshots, "unrelated.png"), "outside the capture naming convention");
            var shot = NativeCaptureNotices.Match(time, screenshots, recordings);
            Expect(shot is { Video: false } && shot.Path == screenshot && shot.IsCurrent(), "The screenshot offer did not match its owned file.");
            Expect(NativeCaptureNotices.ScreenshotThumbnail(screenshot)?.StartsWith("data:image/png;base64,", StringComparison.Ordinal) == true,
                "The screenshot thumbnail was not encoded.");
            var copy = shot!.ClipboardData(shot.ClipboardImage());
            Expect(copy.ContainsImage() && copy.GetFileDropList()[0] == screenshot, "Screenshot clipboard formats differ.");

            string second = Taken("Screenshot", time.AddSeconds(3), ".png", screenshots);
            File.Copy(screenshot, second);
            File.SetCreationTimeUtc(second, time.AddSeconds(3));
            File.SetLastWriteTimeUtc(second, time.AddSeconds(3));
            Expect(NativeCaptureNotices.Match(time.AddSeconds(3), screenshots, recordings)?.Path == second,
                "A recent earlier screenshot prevented the next capture from matching.");
            string recording = Taken("Screen Recording", time.AddMinutes(-1), ".mp4", recordings);
            File.WriteAllText(recording, "owned MP4 metadata fixture");
            File.SetLastWriteTimeUtc(recording, time);
            Expect(NativeCaptureNotices.Match(time, screenshots, recordings) is null, "Two plausible capture files were matched.");
            var video = NativeCaptureNotices.Match(time, screenshots, recordings, new HashSet<string>(StringComparer.OrdinalIgnoreCase) { screenshot, second });
            Expect(video is { Video: true } && video.Path == recording &&
                video.ClipboardData(null).GetFileDropList()[0] == recording && !video.ClipboardData(null).ContainsImage(),
                "A completed recording did not offer the original MP4 without decoding the whole video.");

            string app = NativeCaptureNotices.Package + "App";
            var provider = JsonSerializer.SerializeToElement(new
            {
                available = true, access = "allowed",
                notifications = new[] { new { id = "a", appId = app, createdFileTime = time.ToFileTimeUtc().ToString(), appName = "截屏工具", text = new[] { "已保存" } },
                    new { id = "b", appId = "otherApp", createdFileTime = time.ToFileTimeUtc().ToString(), appName = "Other", text = new[] { "Not a capture" } } }
            });
            var offers = NativeCaptureNotices.Offers(provider);
            var captures = new NativeCaptureNotices();
            Expect(offers.Length == 1 && offers[0].Id == "a" &&
                captures.Collect(offers, default, _ => shot).SequenceEqual([NativeCaptureNotices.Key(offers[0])]), "A non-capture source was accepted.");
            var state = new NativeSystemPresentationSession.Published(default, default, new Dictionary<string, JsonElement> { ["notifications"] = provider });
            var panel = NativeSystemPanel.Build("@magic/notifications", state);
            captures.Attach(panel);
            Expect(panel.Commands["notification:"+NativeCaptureNotices.Key(offers[0])].Local == "notification-open" &&
                panel.Commands["capture:"+NativeCaptureNotices.Key(offers[0])].Local == "notification-capture-copy" && !panel.Commands.ContainsKey("capture:b"),
                "Capture copy displaced the title's open action.");
            File.AppendAllText(screenshot, "changed");
            Expect(!shot.IsCurrent(), "A changed file stayed eligible for copy.");
        });
        NativeCaptureHistoryTests.Run(folder,Check,Expect);
        NativeCapturePreviewTests.Run(folder,Check,Expect);
        NativeSteamDockTests.Run(folder,Check,Expect);
        NativeCaptureWindowsActionTests.Run(Check,Expect);
        FolderSortTests.Run(root,folder,Check,Expect);
        Check("control-center-focus-follows-magic-quiet-only", () =>
        {
            var state = new NativeSystemPresentationSession.Published(default, default, new Dictionary<string,JsonElement>());
            var focus = new NativeControlCenter.Module(NativeControlCenter.Focus, "通知与勿扰", "moon");
            var center = new NativeControlCenter.View([focus], [], false);
            foreach (bool magicQuiet in new[] { false, true })
            foreach (bool windowsQuiet in new[] { false, true })
            {
                var panel = NativeSystemPanel.Build("@magic/quick-settings", state, notificationQuiet: magicQuiet,
                    windowsQuiet: windowsQuiet, controlCenter: center);
                var tile = panel.Data["rows"]!.AsArray().Single(row => row?["id"]?.GetValue<string>() == "focus-settings");
                Expect(tile!["active"]!.GetValue<bool>() == magicQuiet,
                    "The Control Center reflected the Windows quiet switch instead of Magic quiet.");
            }
        });
        Check("toolbar-network-rate-promotes-before-four-digits", () =>
        {
            foreach (var (bytes, expected) in new (double, string)[]
            {
                (-1, "0 KB/s"), (double.NaN, "0 KB/s"), (1, "0 KB/s"), (14_000, "14 KB/s"),
                (999_499, "999 KB/s"), (999_500, "1 MB/s"), (1_060_000, "1.1 MB/s"),
                (99_960_000, "100 MB/s"), (999_499_999, "999 MB/s"), (999_500_000, "1 GB/s"),
                (99_890_000_000, "99.9 GB/s"), (999_499_999_999, "999 GB/s"),
                (999_500_000_000, "999+ GB/s")
            })
                Expect(NativeSystemPresentation.TransferRate(bytes) == expected, $"Unexpected network rate for {bytes} bytes/s.");
        });
        Check("toolbar-context-gap-and-stale-menu", () =>
        {
            var config = JsonNode.Parse("""{"revision":23,"toolbar":{"sections":{"left":[{"id":"alpha"},{"id":"hidden"},{"id":"beta"}],"center":[],"right":[{"id":"ext","custom":42},{"id":"tray"}]}}}""")!.AsObject();
            var groups = config["toolbar"]!["sections"]!;
            var view = JsonSerializer.SerializeToElement(new { monitors = new[] {
                new { id = "A", toolbar = false }, new { id = "B", toolbar = true } } });
            static JsonElement Command(string section, string before, string monitor = "B", int revision = 23, bool on = false)
                => JsonSerializer.SerializeToElement(new { toolbarSlot = new { section, before, monitor, revision, @checked = on } });
            NativeSystemUiSession.ToolbarInsertion? Read(JsonElement command, bool enabled = false)
                => NativeSystemUiSession.ToolbarInsertion.Read(command, config, view, enabled);
            string Ids(string section) => string.Join(",", groups[section]!.AsArray().Select(r => r!["id"]!.GetValue<string>()));
            Expect(Read(JsonSerializer.SerializeToElement(new { })) is null, "keyboard");
            Read(Command("left", "beta"))!.Insert(new JsonObject { ["id"] = "new" });
            Expect(Ids("left") == "alpha,hidden,new,beta", "hidden order");
            var ext = groups["right"]![0]!.AsObject();
            Read(Command("right", ""))!.Insert(ext);
            Expect(Ids("right") == "tray,ext", "same group append");
            Read(Command("right", "tray"))!.Insert(ext);
            Expect(Ids("right") == "ext,tray", "same group front");
            Read(Command("center", ""))!.Insert(ext);
            Expect(Ids("right") == "tray" && Ids("center") == "ext" && ext["custom"]!.GetValue<int>() == 42, "reuse extension");
            Expect(Read(Command("center", "ext", on:true), true) is not null, "disable");
            string original = config.ToJsonString();
            foreach (var stale in new[] { Command("left", "tray"), Command("right", "missing"), Command("bad", ""),
                Command("left", "", "A"), Command("center", "", "removed"), Command("right", "", revision:22),
                Command("right", "", on:true), JsonSerializer.SerializeToElement(new { toolbarSlot = new { } }) })
            {
                try { Read(stale); throw new InvalidOperationException("stale menu accepted"); }
                catch (InvalidDataException) { Expect(config.ToJsonString() == original, "stale mutation"); }
            }
        });
        Check("module-picker-projects-a-distinct-icon-for-every-module", () =>
        {
            var config = NativeSystemBarDefaults.CreateInstalledConfiguration();
            var snapshot = JsonSerializer.SerializeToElement(new { protocol = NativeSystemClient.Protocol });
            var view = NativeSystemPresentation.Project(snapshot, JsonSerializer.SerializeToElement(config), interactive:true);
            foreach (string deck in new[] { "toolbarModules", "dockModules" })
            {
                var modules = view[deck]!.AsArray();
                var icons = modules.Select(row => row!["icon"]!.GetValue<string>()).ToHashSet();
                Expect(modules.Count > 20 && icons.Count == modules.Count, "Module glyphs are missing or duplicated.");
                foreach (var module in modules)
                    Expect(icons.Contains("module-menu:" + module!["id"]!.GetValue<string>()), "Module picker lost its glyph identity.");
            }
        });
        Check("native-feature-placements-and-upgrade", () =>
        {
            var config = NativeSystemBarDefaults.CreateInstalledConfiguration();
            var snapshot = JsonSerializer.SerializeToElement(new { protocol = NativeSystemClient.Protocol });
            const string shot = NativePlacement.Screenshot;
            var toolbar = config["toolbar"]!["sections"]!["right"]!.AsArray();
            var dock = config["dock"]!["sections"]!["right"]!.AsArray();
            JsonNode Capture(JsonArray rows) => rows.Single(n => n?["module"]?.GetValue<string>() == shot)!;
            toolbar.Remove(Capture(toolbar));
            dock.Remove(Capture(dock));
            Expect(!NativeSystemBarDefaults.MigrateScreenshots(config), "User-removed entries returned.");
            config["preferences"]!.AsObject().Remove("screenshotPlacesMigrated");
            Expect(!NativeSystemBarDefaults.MigrateScreenshots(config, new string('测', 87050)) &&
                !config["preferences"]!.AsObject().ContainsKey("screenshotPlacesMigrated"), "Oversized migration.");
            var packed=(JsonObject)config.DeepClone();
            var packedDock=packed["dock"]!["sections"]!["right"]!.AsArray();
            int remaining=256-new[]{"toolbar","dock"}.Sum(bar=>new[]{"left","center","right"}.Sum(side=>packed[bar]!["sections"]![side]!.AsArray().Count));
            for(int i=0;i<remaining;i++)packedDock.Add(new JsonObject { ["kind"]="separator",["id"]="capacity-"+i });
            int before=packedDock.Count;
            Expect(NativeSystemBarDefaults.MigrateScreenshots(packed) && packedDock.Count==before &&
                packed["toolbar"]!["sections"]!["right"]!.AsArray().Count==toolbar.Count, "Full profile exceeded native row limit.");
            toolbar.Add(new JsonObject { ["id"]="legacy-show", ["kind"]="module", ["module"]="magic.desktop" });
            dock.Add(new JsonObject { ["id"]="keep-show", ["kind"]="module", ["module"]="magic.desktop" });
            Expect(NativeSystemBarDefaults.MigrateScreenshots(config) && !NativeSystemBarDefaults.MigrateScreenshots(config), "One-time upgrade.");
            Expect(Capture(toolbar)["id"]!.ToString()!=Capture(dock)["id"]!.ToString(), "Duplicate capture id.");
            var projection=NativeSystemPresentation.Project(snapshot, JsonSerializer.SerializeToElement(config), interactive:true);
            foreach (string bar in new[] {"toolbar","dock"})
            {
                var items=projection[bar]!["right"]!.AsArray();
                var catalog=projection[bar+"Modules"]!.AsArray();
                Expect(items.Single(r=>r?["nativeModule"]?.ToString()==shot)!["dataAvailable"]!.GetValue<bool>() &&
                    catalog.Count(r=>r?["id"]?.ToString()==shot)==1, "Screenshot missing on "+bar);
                Expect(items.Any(r=>r?["nativeModule"]?.ToString()=="magic.desktop")==(bar=="dock") &&
                    catalog.Any(r=>r?["id"]?.ToString()=="magic.desktop")==(bar=="dock"), "Show desktop availability "+bar);
            }
            var isolated = NativeSystemPresentation.ToolbarModuleCatalog();
            isolated[0]!["id"] = "edit-once";
            isolated.Add(new JsonObject { ["id"]="extension:probe" });
            Expect(!NativeSystemPresentation.ToolbarModuleCatalog(false).Any(n=>n!["id"]!.ToString() is "edit-once" or "extension:probe" or "magic.pc-manager") &&
                NativeSystemPresentation.ToolbarModuleCatalog().Count(n=>n!["id"]!.ToString()=="magic.pc-manager")==1, "Catalog edit leaked to a new snapshot.");
            var tiles=NativeControlCenter.Catalog(JsonSerializer.SerializeToElement(projection));
            Expect(tiles.Count(m=>m.Id=="magic.desktop")==1 && tiles.Single(m=>m.Id==shot).Icon=="scissors","Control center compatibility.");
            Expect(!NativePlacement.Bar(shot,"unknown")&&!NativePlacement.Bar("magic.desktop","toolbar"),"Unexpected surface.");
        });
        Check("stage-manager-shares-control-center-and-bar-state", () =>
        {
            const string stage = NativeSystemPresentation.StageModule;
            const string key = NativeSystemPresentation.StagePreference;
            const string displayKey = NativeSystemPresentation.StageDisplayPreference;
            var config = NativeSystemBarDefaults.CreateInstalledConfiguration();
            var snapshot = JsonSerializer.SerializeToElement(new { protocol = NativeSystemClient.Protocol, displays = new[] {
                new { id = "primary", primary = true, left = 0, top = 0, width = 1920, height = 1080 },
                new { id = "secondary", primary = false, left = 1920, top = 0, width = 2560, height = 1440 }
            }, windows = new[] {
                new { id = "stage-test-window", hwnd = "1234", title = "Stage test window", left = 2000, top = 100, right = 2600, bottom = 660 }
            } });
            JsonObject Project() => NativeSystemPresentation.Project(snapshot, JsonSerializer.SerializeToElement(config), interactive:true);
            Expect(!Project()[key]!.GetValue<bool>(), "The new mode must start off.");
            foreach (var surface in new[]{"toolbar","dock"})
                config[surface]!["sections"]!["right"]!.AsArray().Add(new JsonObject {
                    ["id"] = surface + ":stage", ["kind"] = "module", ["module"] = stage
                });
            config["preferences"]![key] = true;
            Expect(!Project()[key]!.GetValue<bool>(), "Stage enabled on two displays before the user chose one.");
            config["preferences"]![displayKey] = "detached";
            Expect(!Project()[key]!.GetValue<bool>(), "Stage moved an absent display's workspace.");
            config["preferences"]![displayKey] = "secondary";
            var view = Project();
            Expect(view[displayKey]!.GetValue<string>() == "secondary", "Stage lost the selected display.");
            var stagedWindow = view["appWindows"]!.AsArray().Single()!;
            Expect(stagedWindow["nativeWindowId"]!.GetValue<string>() == "stage-test-window" &&
                stagedWindow["hwnd"]!.GetValue<ulong>() == 1234 && stagedWindow["monitor"]!.GetValue<string>() == "secondary",
                "Stage lost the verified window identity needed by the activation broker.");
            foreach (var surface in new[]{"toolbar","dock"})
            {
                var module = view[surface]!["right"]!.AsArray().Single(row=>row!["nativeModule"]?.GetValue<string>()==stage)!;
                Expect(module[key]!.GetValue<bool>() && module["actionAvailable"]!.GetValue<bool>(), "Stage surface is inactive.");
            }
            var state = new NativeSystemPresentationSession.Published(JsonSerializer.SerializeToElement(config),snapshot,
                new Dictionary<string,JsonElement>());
            var panel = NativeSystemPanel.Build("@magic/quick-settings",state,stageEnabled:true);
            const string tile = "center:tile:" + NativeControlCenter.Stage;
            var item = panel.Data["rows"]!.AsArray().Single(row=>row!["id"]!.GetValue<string>()==tile)!;
            Expect(item["active"]!.GetValue<bool>() && panel.Commands[tile].Local=="stage-toggle", "Stage tile state differs.");
            Expect(NativeControlCenter.Catalog(JsonSerializer.SerializeToElement(view)).Count(module=>module.Label=="台前调度")==1,
                "Stage is duplicated in the center catalog.");
        });
        Check("power-timers-deadline-cancellation-and-three-saved-presets", () =>
        {
            string profile = Path.Combine(folder, "power-timers");
            var dispatcher = Dispatcher.CurrentDispatcher;
            var actions = new List<string>();
            long now = 10_000;
            using (var timers = new NativePowerTimers(profile, dispatcher, actions.AddRange, () => now))
            {
                foreach (int value in new[] { 30, 90, 1439, 15, 1439 })
                {
                    timers.Change("shutdown", "start", value);
                    timers.Change("shutdown", "cancel", 0);
                }
                JsonElement State(string action) => JsonSerializer.SerializeToElement(timers.Snapshot()[action]);
                int[] History(string action) => State(action).GetProperty("history").Deserialize<int[]>()!;
                Expect(History("shutdown").SequenceEqual([1439, 15, 90]) && History("restart").Length == 0,
                    "Recent timer presets were duplicated, mixed, or allowed to exceed three.");
                timers.Change("shutdown", "forget", 15);
                Expect(History("shutdown").SequenceEqual([1439, 90]), "Removing a history chip changed another preset.");
                void Reject(string action, int minutes)
                {
                    try { timers.Change(action, "start", minutes); }
                    catch (InvalidDataException) { return; }
                    throw new InvalidOperationException("An unoffered or invalid timer was accepted.");
                }
                Reject("exit", 1);
                Reject("lock", 0);
                Reject("sleep", 1440);
                timers.Change("lock", "start", 1);
                timers.Change("lock", "start", 8);
                timers.Change("sleep", "start", 2);
                timers.Change("restart", "start", 3);
                timers.Change("shutdown", "start", 4);
                var panelState = new NativeSystemPresentationSession.Published(default, default, new Dictionary<string,JsonElement>());
                var userMenu = NativeSystemPanel.Build("@magic/user-menu", panelState);
                var powerMenu = NativeSystemPanel.Build(NativePopupIds.PowerMenu, panelState);
                timers.AttachPanel(userMenu);
                timers.AttachPanel(powerMenu);
                Expect(JsonNode.DeepEquals(userMenu.Data["powerTimers"],powerMenu.Data["powerTimers"]) &&
                    new[] { "sleep", "restart", "shutdown", "lock" }.All(action => userMenu.Commands.ContainsKey("power-timer:"+action)),
                    "The user menu did not receive the shared timer state or commands.");
                Expect(State("lock").GetProperty("deadline").GetInt64() == 70_000,
                    "A repeated start replaced an armed timer.");
                now = 69_999;
                timers.RunDue();
                Expect(actions.Count == 0, "A scheduled action fired early.");
                now++;
                timers.RunDue();
                timers.RunDue();
                Expect(actions.SequenceEqual(["lock"]), "Lock was skipped or dispatched twice.");
                timers.Change("sleep", "cancel", 0);
                now = 250_000;
                timers.RunDue();
                Expect(actions.SequenceEqual(["lock", "restart", "shutdown"]), "Cancellation or chronological dispatch differs.");
                timers.Change("sleep", "start", 1);
                now += 59_999;
                timers.RunDue();
                Expect(actions.Count == 3, "Scheduled sleep fired before its manual deadline.");
                now++;
                timers.RunDue();
                Expect(actions.SequenceEqual(["lock", "restart", "shutdown", "sleep"]), "Scheduled sleep waited for an external idle event.");
                timers.Change("sleep", "start", 1);
            }

            using var reopened = new NativePowerTimers(profile, dispatcher, actions.AddRange, () => now);
            now = 1_000_000;
            reopened.RunDue();
            var state = JsonSerializer.SerializeToElement(reopened.Snapshot()["sleep"]);
            Expect(actions.Count == 4 && state.GetProperty("deadline").GetInt64() == 0 &&
                state.GetProperty("history").Deserialize<int[]>()!.SequenceEqual([1, 2]),
                "Closing the session either lost history or retained a pending power action.");
        });
        Check("power-panel-lock-only-executes-after-confirmation", () =>
        {
            var unconfirmed = JsonSerializer.SerializeToElement(new { confirmed = false });
            NativePowerConfirmation.RequirePanelAction("@magic/user-menu", "lock", unconfirmed);
            bool rejected = false;
            try { NativePowerConfirmation.RequirePanelAction(NativePopupIds.PowerMenu, "lock", unconfirmed); }
            catch (InvalidDataException) { rejected = true; }
            Expect(rejected, "The power panel bypassed the lock confirmation.");
            NativePowerConfirmation.RequirePanelAction(NativePopupIds.PowerMenu, "lock",
                JsonSerializer.SerializeToElement(new { confirmed = true }));
        });
        Check("application-search-discovers-portable-and-shortcut-without-indexing-documents",()=>{
            string apps=Path.Combine(folder,"search","Tools");Directory.CreateDirectory(apps);
            File.WriteAllText(Path.Combine(apps,"geek.exe"),"owned fixture, never executed");File.WriteAllText(Path.Combine(apps,"Editor.lnk"),"owned fixture");File.WriteAllText(Path.Combine(apps,"private.docx"),"not indexed");
            var files=ApplicationSearchFiles.Read([Path.GetDirectoryName(apps)!,Path.GetDirectoryName(apps)!],CancellationToken.None);
            Expect(files.Length==2&&files.Any(f=>Path.GetFileName(f)=="geek.exe"),"Portable executable missing or duplicate root repeated");
            Expect(ApplicationSearchFiles.Matches("Geek",files.First(f=>f.EndsWith(".exe")),"GEEK.EXE"),"Executable query cannot match file name");
        });
        Check("start-menu-folders-persist-and-ungroup-pins", () =>
        {
            var workspace = Path.Combine(folder, "start-menu-groups");
            var one = new StartApplication(WindowsStartCatalog.Id("one"), "One", "", "");
            var two = new StartApplication(WindowsStartCatalog.Id("two"), "Two", "", "");
            var three = new StartApplication(WindowsStartCatalog.Id("three"), "Three", "", "");
            StartApplication[] pins = [one, two, one, three];
            var group = StartMenuFolders.Set("", " Work ", [one.Id, two.Id]);
            Directory.CreateDirectory(workspace);
            File.WriteAllText(Path.Combine(workspace, "start-menu-folders.json"), JsonSerializer.Serialize(new[] { group }));
            Expect(StartMenuFolders.Read(workspace).Order.Length == 0, "Legacy folder file should not force a pin order.");
            var saved = StartMenuFolders.Read(workspace).Folders.Single();
            var projected = StartMenuFolders.Pinned(pins, [saved]);
            Expect(saved.Id == group.Id && saved.Name == "Work" && projected.Length == 2 &&
                projected[0].Children!.SequenceEqual(new[] { one, one, two }) && projected[1] == three, "Group lost a Windows pin");
            var updated = StartMenuFolders.Set(saved.Id, "Renamed", [two.Id]);
            StartMenuFolders.Write(workspace, new([updated], []));
            Expect(StartMenuFolders.Read(workspace).Folders.Single().Name == "Renamed" &&
                StartMenuFolders.Pinned(pins, [updated]).First().Id == one.Id, "Edit did not release the original pin");
            try
            {
                StartMenuFolders.Write(workspace, new([updated with { Name = "" }], []));
                throw new InvalidOperationException("An invalid folder name persisted.");
            }
            catch (InvalidDataException) { }
            Expect(StartMenuFolders.Read(workspace).Folders.Single().Name == "Renamed", "Invalid edit overwrote preferences");
            StartMenuFolders.Write(workspace, StartMenuLayout.Empty);
            Expect(StartMenuFolders.Pinned(pins, StartMenuFolders.Read(workspace).Folders).SequenceEqual(pins), "Disband changed the Windows pins");
        });
        Check("start-menu-drag-groups-at-the-target-and-preserves-its-position", () =>
        {
            var workspace = Path.Combine(folder, "start-menu-drag");
            StartApplication App(string id) => new(WindowsStartCatalog.Id(id), id, "", "");
            var source = App("source");
            var middle = App("middle");
            var target = App("target");
            var later = App("later");
            StartApplication[] pins = [source, middle, target, later];
            var created = StartMenuFolders.Group(pins, [], source, target)
                ?? throw new InvalidOperationException("Dragging onto a pinned application did not create a folder.");
            StartMenuFolders.Write(workspace, new(created.Folders, []));
            var saved = StartMenuFolders.Read(workspace).Folders.Single();
            var grouped = StartMenuFolders.Pinned(pins, [saved]);
            var tile = grouped[1];
            Expect(grouped.Length == 3 && grouped[0] == middle && grouped[2] == later
                && tile.Id == saved.Id && saved.Anchor == target.Id
                && tile.Children!.SequenceEqual(new[] { target, source }), "Folder did not replace the target pin.");
            var appended = StartMenuFolders.Group(pins, [saved], later, tile)
                ?? throw new InvalidOperationException("Dropping onto an existing folder did not add the app.");
            var updated = StartMenuFolders.Set(saved.Id, "Renamed", appended.Folder.Items, saved.Anchor);
            StartMenuFolders.Write(workspace, new([updated], []));
            var restored = StartMenuFolders.Read(workspace).Folders.Single();
            var expanded = StartMenuFolders.Pinned(pins, [restored]);
            Expect(expanded.Length == 2 && expanded[0] == middle && expanded[1].Id == saved.Id
                && expanded[1].Name == "Renamed" && expanded[1].Children!.SequenceEqual(new[] { target, source, later }),
                "Appending or editing a dragged folder changed its order or identity.");
            var missingTarget = StartMenuFolders.Pinned([source, middle, later], [restored]);
            Expect(missingTarget[0].Id == saved.Id && missingTarget[0].Children!.SequenceEqual(new[] { source, later }),
                "A missing anchor hid the existing folder members.");
            var legacy = StartMenuFolders.Set("", "Legacy", [target.Id, later.Id]);
            var legacyTile = StartMenuFolders.Pinned(pins, [legacy])[2];
            var legacyUpdate = StartMenuFolders.Group(pins, [legacy], source, legacyTile)
                ?? throw new InvalidOperationException("A legacy folder did not accept a drop.");
            Expect(StartMenuFolders.Pinned(pins, legacyUpdate.Folders).Select(pin => pin.Id)
                    .SequenceEqual(new[] { middle.Id, legacy.Id }), "An older folder moved to the source position.");
            Expect(StartMenuFolders.Group(pins, [], source, source) is null
                && StartMenuFolders.Group(pins, [restored], source, middle) is null
                && StartMenuFolders.Group(pins, [restored], tile, middle) is null
                && StartMenuFolders.Group(pins, [], source, App("outside")) is null,
                "An invalid drop changed the pinned applications.");
        });
        Check("start-menu-reorders-pins-and-extracts-into-the-chosen-slot", () =>
        {
            var workspace = Path.Combine(folder, "start-menu-insertion");
            StartApplication App(string id) => new(WindowsStartCatalog.Id(id), id, "", "");
            var first = App("first"); var second = App("second"); var third = App("third"); var last = App("last");
            StartApplication[] pins = [first, second, third, last];
            var placed = StartMenuFolders.ApplyDrop(pins, StartMenuLayout.Empty, last, second, StartDrop.Before, null)!.Value;
            Expect(placed.Layout.Order.SequenceEqual(new[] { first.Id, last.Id, second.Id, third.Id }),
                "Insertion moved the wrong pin.");
            var grouped = StartMenuFolders.ApplyDrop(pins, placed.Layout, first, third, StartDrop.Group, null)!.Value;
            var group = StartMenuFolders.Pinned(pins, grouped.Layout.Folders, grouped.Layout.Order).Last();
            Expect(group.Id == grouped.Selected && group.Children!.SequenceEqual(new[] { third, first }),
                "Grouping discarded a prior order.");
            var arranged = StartMenuFolders.ApplyDrop(pins, grouped.Layout, first, third, StartDrop.Before, group.Id)!.Value;
            Expect(arranged.Layout.Folders[0].Items[0] == first.Id, "Folder members could not move within the folder.");
            var outside = StartMenuFolders.ApplyDrop(pins, arranged.Layout, third, last, StartDrop.ExtractBefore, group.Id)!.Value;
            Expect(outside.Layout.Order.SequenceEqual(new[] { third.Id, last.Id, second.Id, group.Id }) &&
                outside.Layout.Folders[0].Items.SequenceEqual(new[] { first.Id }), "Extraction lost the requested slot or a remaining member.");
            var final = StartMenuFolders.ApplyDrop(pins, outside.Layout, first, group, StartDrop.ExtractAfter, group.Id)!.Value;
            StartMenuFolders.Write(workspace, final.Layout);
            var restored = StartMenuFolders.Read(workspace);
            var added = App("new");
            Expect(restored.Folders.Length == 0 && StartMenuFolders.Pinned([.. pins, added], restored.Folders, restored.Order)
                .SequenceEqual(new[] { third, last, second, first, added }), "An empty folder survived or a new pin disappeared.");
            Expect(StartMenuFolders.ApplyDrop(pins, grouped.Layout, second, third, StartDrop.ExtractAfter, group.Id) is null,
                "A pin outside the folder was extracted.");
        });
        Check("start-menu-local-pins-survive-a-restart-and-folder-edits", () =>
        {
            var workspace = Path.Combine(folder, "start-menu-pins");
            var system = new StartApplication(WindowsStartCatalog.Id("system"), "System", "", "Name_!App");
            var local = new StartApplication(WindowsStartCatalog.Id("local"), "Local", @"C:\Apps\Local.exe", "");
            var layout = StartMenuFolders.SetLocalPin(StartMenuLayout.Empty, local.Id, true);
            var pins = StartMenuFolders.MergePins([system], layout, [local]);
            Expect(pins.SequenceEqual(new[] { system, local }) &&
                StartMenuFolders.MergePins([system, local], layout, [local]).Length == 2,
                "Local pins lost the original Windows pins or introduced a duplicate.");
            layout = StartMenuFolders.ApplyDrop(pins, layout, local, system, StartDrop.Group, null)!.Value.Layout;
            Directory.CreateDirectory(workspace);
            StartMenuFolders.Write(workspace, layout);
            var read = StartMenuFolders.Read(workspace);
            Expect(read.LocalPins!.SequenceEqual(new[] { local.Id }) && read.Folders.Single().Items.Contains(local.Id),
                "Grouping or reloading lost the community pin.");
            var unpinned = StartMenuFolders.SetLocalPin(read, local.Id, false);
            Expect(unpinned.LocalPins!.Length == 0 && unpinned.Folders.Single().Items.SequenceEqual(new[] { system.Id }),
                "Unpinning left the removed member in its folder.");
            Expect(NativeAppsLayout.AdministratorTarget(system) == "" && NativeAppsLayout.AdministratorTarget(local) == local.Target,
                "The menu advertises an unsupported administrator action.");
        });
        Check("start-menu-icon-cache-distinguishes-queued-and-completed-lookups", () =>
        {
            using var entered = new ManualResetEventSlim();
            using var release = new ManualResetEventSlim();
            using var ready = new ManualResetEventSlim();
            using var icons = new DesktopIcons(() => ready.Set());
            var source = new ApplicationIconSource("start-probe", Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe"),
                "", "", 0, true);
            try
            {
                Expect(icons.Inspect(() => { entered.Set(); release.Wait(TimeSpan.FromSeconds(5)); }) &&
                    entered.Wait(TimeSpan.FromSeconds(5)), "The Shell icon worker did not enter its test barrier.");
                var queued = icons.LookupApplication(source);
                Expect(queued.Uri is null && queued.Pending, "A pending icon read was reported as a failure.");
            }
            finally { release.Set(); }
            Expect(ready.Wait(TimeSpan.FromSeconds(6)) && SpinWait.SpinUntil(() => !icons.LookupApplication(source).Pending, TimeSpan.FromSeconds(6)),
                "The deferred icon lookup did not settle.");
            Expect(icons.LookupApplication(source).Uri?.StartsWith("data:image/png;base64,", StringComparison.Ordinal) == true,
                "The Windows Explorer icon could not be read.");
        });
        Check("icon-cache-retries-a-failed-local-file-once", () =>
        {
            string directory=Path.Combine(folder,"icon-arrival");
            Expect(DesktopIcons.TestTransientRead(directory),"A local file stayed on its fallback icon or retried indefinitely.");
        });
        Check("desktop-layout-compare-exact-content-and-length", () =>
        {
            foreach(int count in new[]{1, 800, 32000})
            {
                var original=new LayoutState{Boards=[new Board{Id="屏幕",Name=new string('文',count)+"📷"}]};
                using var snapshot=StateStore.Capture(original,out var next);
                Expect(!snapshot.Changed(next),"Exact copy changed.");
                foreach(var suffix in new[]{"","📸","📷尾"})
                {
                    next.Boards[0].Name=new string('文',count)+suffix;
                    Expect(snapshot.Changed(next),"Truncated, extended or edited layout missed.");
                }
                Expect(original.Boards[0].Name.EndsWith("📷",StringComparison.Ordinal),"Mutable copy.");
            }
        });
        Check("layout-snapshot-file-schema", () =>
        {
            var names=typeof(DesktopItem).GetProperties().Select(p=>p.Name).ToHashSet();
            Expect(names.SetEquals(["Name","Target","IsFolder","IsVirtual","FromDesktop","MonitorLoanToken"]),
                "Include new DesktopItem members in snapshot comparison and copy.");
        });
        Check("layout-snapshot-values-and-order", () =>
        {
            var board=new Board{Id="屏",Boxes=[new Box(),new Box()],Grid=new DesktopGrid()};
            board.Grid.Placements["a"]=new(1,2,3,4);
            board.Grid.Placements["b"]=new(2,2,3,4);
            board.RootItems.Add(new(){Name="测试📷",Target="C:\\abc",MonitorLoanToken="原屏"});
            for(int i=0;i<2048;i++)board.Boxes[1].Items.Add(new(){Name="条目"+i,Target="::"+i,IsVirtual=true});
            var pages=new Board{Id="pages",Pages=[new(),new()]};
            pages.Pages[1].Grid.Placements["c"]=new(3,1,1,1);
            var source=new LayoutState{Boards=[board,pages]};
            var json=JsonSerializer.Serialize(source,StateStore.Json);
            using var snapshot=StateStore.Capture(source,out var next);
            Expect(!snapshot.Changed(next)&&JsonSerializer.Serialize(next,StateStore.Json)==json,"Value round trip.");
            board.RootItems[0].Target="changed";
            board.Grid.Placements.Clear();
            board.Boxes[1].Items[1024].Name="";
            pages.Pages.Clear();
            Expect(!snapshot.Changed(next)&&snapshot.Changed(source),"Source mutated frozen values.");
            foreach(Action<Board> edit in new Action<Board>[]{
                b=>b.RootItems[0].Target+="!",b=>b.RootItems[0].Name+="!",b=>b.RootItems[0].MonitorLoanToken=null,
                b=>b.RootItems[0].IsFolder=true,b=>b.RootItems[0].IsVirtual=true,b=>b.RootItems[0].FromDesktop=true,
                b=>b.Boxes[1].Items.Reverse(),b=>b.Boxes[1].Items[1024].Name="变更",
                b=>{b.Boxes[0].Items.AddRange(b.Boxes[1].Items);b.Boxes[1].Items.Clear();},
                b=>b.Grid!.Placements=b.Grid.Placements.Reverse().ToDictionary(),
                b=>b.Grid!.Placements["b"]=new(1,1,1,1)})
            {
                var other=StateStore.Copy(next);
                edit(other.Boards[0]);
                Expect(snapshot.Changed(other)&&!snapshot.Changed(next),"File field, order, grid or transaction isolation.");
            }
            next.Boards[1].Pages![1].Grid.Placements.Clear();
            Expect(snapshot.Changed(next),"Inactive page change missed.");
        });
        Check("layout-snapshot-serialized-equivalence", () =>
        {
            // Cross 1,024-row block boundaries, vary board/box order, and mix
            // page grids with legacy grids. Compare to the original JSON copy.
            var rng=new Random(9127);
            foreach(int size in new[]{0,1,17,1023,1024,1025,2047,2048,2049,4096})
            {
                var state=new LayoutState{Boards=[new Board{Id="A",Grid=new()},new Board{Id="B",Pages=[new(),new()]}]};
                var a=state.Boards[0];var b=state.Boards[1];
                b.ActivePageId=b.Pages![0].Id;
                a.Boxes=[new Box{Id="1"},new Box{Id="2"}];
                for(int i=0;i<size;i++)
                {
                    var file=new DesktopItem{Name="测试_📦"+i,Target=@"C:\A\"+i,IsFolder=i%2==0,MonitorLoanToken=i%4==0?"屏":null};
                    a.RootItems.Add(file);
                    a.Grid!.Placements["item"+i]=new(i%10,i/10,1,1);
                    if(i%5==0)a.Boxes[1].Items.Add(file);
                }
                b.Pages[1].Grid.Placements["tile"]=new(1,1,1,1);
                var before=JsonSerializer.Serialize(state,StateStore.Json);
                var reference=JsonSerializer.Deserialize<LayoutState>(before,StateStore.Json)!;
                using var snap=StateStore.Capture(state,out var copy);
                Expect(!snap.Changed(reference)&&!snap.Changed(copy)&&
                    JsonSerializer.Serialize(copy,StateStore.Json)==JsonSerializer.Serialize(reference,StateStore.Json),"Reference copy mismatch");
                if(size>0)copy.Boards[0].RootItems[rng.Next(size)].FromDesktop=true;
                else copy.Boards.Reverse();
                Expect(snap.Changed(copy)&&!snap.Changed(reference)&&JsonSerializer.Serialize(state,StateStore.Json)==before,
                    "Snapshot boundary mutation or comparison reset.");
            }
        });
        Check("desktop-snapshot-preserves-card-json", () =>
        {
            var data=JsonSerializer.SerializeToElement(new{items=new[]{"中文", "a < b", "A\nB", "😀"}});
            var board=new Board{Id="a",ActivePageId="a",Cards=[new DesktopCard{Settings=data}]};
            var state=new LayoutState{SharedTodos=data,Boards=[board]};
            var expected=JsonSerializer.Deserialize<LayoutState>(JsonSerializer.Serialize(state,StateStore.Json),StateStore.Json)!;
            using var snapshot=StateStore.Capture(state,out var copy);
            Expect(copy.SharedTodos!.Value.GetRawText()==expected.SharedTodos!.Value.GetRawText() &&
                copy.Boards[0].Cards![0].Settings.GetRawText()==expected.Boards[0].Cards![0].Settings.GetRawText(),"Settings byte budget changed.");
            Expect(!snapshot.Changed(copy),"Snapshot changed while copying settings.");
            copy.Boards[0].Cards![0].Settings=JsonSerializer.SerializeToElement(new{items=new[]{"中文","😀"}});
            Expect(snapshot.Changed(copy),"Nested setting change missed.");
        });
        Check("desktop-layout-snapshot-nested-large-and-small", () =>
        {
            var a=new LayoutState{Boards=[new Board{Id="a",Name=new string('图',98000)}]};
            using var outer=StateStore.Capture(a,out var first);
            var b=new LayoutState{Boards=[new Board{Id="b",Name=new string('图',180000)}]};
            using(var inner=StateStore.Capture(b,out var second))
            {
                Expect(!inner.Changed(second)&&!outer.Changed(first)&&inner.Changed(first)&&outer.Changed(second),"Snapshot lease aliasing.");
            }
            for(int i=0;i<3;i++)StateStore.Copy(a);
            Expect(!outer.Changed(first),"Returned storage was reused by an active reader.");
        });
        Check("desktop-icon-content-and-transport", () =>
        {
            var index=new DesktopIcons.SharedIcons();
            var a=new string('a',1024);
            var b=a[..^1]+"b";
            Expect(ReferenceEquals(index.Share(a),index.Share(new string('a',1024))),"Repeat not shared.");
            Expect(index.Share(b)==b && index.Share(a)==a,"Index collision changed image.");
            var buffer=new byte[65542];new Random(12).NextBytes(buffer);
            foreach(int length in new[]{0,1,2,3,4096,65535,65536})
            {
                using var stream=new MemoryStream(buffer,3,length,false,true);
                Expect(NativeMenuBitmap.PngUri(stream)=="data:image/png;base64,"+Convert.ToBase64String(buffer,3,length),"PNG buffer slice mismatch.");
            }
        });
        Check("media-card-cover-refresh-and-clear", () =>
        {
            var stamp=new MediaCardStamp();
            var data=new JsonObject{["track"]="一",["artworkPng"]=""};
            string first=new string('A',349528);
            Expect(stamp.Changed(data,first)&&!stamp.Changed(data,new string('A',349528)),"Repeated cover mismatch.");
            Expect(stamp.Changed(data,first[..^1]+"B")&&stamp.Changed(data,""),"Cover changed or removed.");
            data["track"]="二";
            Expect(stamp.Changed(data,"")&&stamp.Clear()&&!stamp.Clear()&&stamp.Changed(data,""),"Card did not refresh.");
        });
        Check("icon-cache-evicts-at-the-byte-budget", () =>
            Expect(DesktopIcons.TestMemoryEviction(),"The icon cache refused a new icon while cold entries occupied the byte budget."));
        Check("desktop-image-shell-thumbnail-preserves-aspect", () =>
        {
            const int width=320,height=180,stride=width*4;
            var pixels=new byte[stride*height];
            for(int i=0;i<pixels.Length;i+=4){pixels[i]=(byte)(i/stride);pixels[i+1]=100;pixels[i+2]=200;pixels[i+3]=255;}
            var source=BitmapSource.Create(width,height,96,96,PixelFormats.Bgra32,null,pixels,stride);
            var encoder=new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(source));
            string path=Path.Combine(folder,"thumbnail.png");
            using(var outputFile=File.Create(path))encoder.Save(outputFile);
            using var completed=new ManualResetEventSlim();
            using var icons=new DesktopIcons(()=>{});
            string? image=null;
            Expect(icons.Inspect(()=>{try{image=ApplicationIconSource.ShellImage(path,thumbnail:true);}finally{completed.Set();}})&&
                completed.Wait(TimeSpan.FromSeconds(6))&&image is not null,"Windows could not extract the owned image thumbnail.");
            using var stream=new MemoryStream(Convert.FromBase64String(image![22..]));
            var frame=BitmapFrame.Create(stream,BitmapCreateOptions.None,BitmapCacheOption.OnLoad);
            Expect(frame.PixelWidth>frame.PixelHeight&&Math.Abs(frame.PixelWidth/(double)frame.PixelHeight-width/(double)height)<.05,
                "The thumbnail was replaced by a square file icon or stretched.");
        });
        Check("start-menu-windows-search-reuses-the-system-query-protocol", () =>
        {
            Expect(NativeAppsLayout.WindowsSearchUri("  中文 &subquery=x  ") ==
                "search-ms:query=%E4%B8%AD%E6%96%87%20%26subquery%3Dx", "Search text escaped its query field.");
            Expect(NativeAppsLayout.WindowsSearchUri("   ") is null &&
                NativeAppsLayout.WindowsSearchUri("file\nname") is null, "An empty or invalid search was submitted.");
        });
        Check("start-menu-browser-search-escapes-the-current-query", () =>
        {
            const string query = "中文 &q=另一项 #测试 + 😀";
            var uri = new Uri(NativeAppsLayout.BrowserTargetUri("  " + query + "  ")!);
            Expect(uri.Scheme == Uri.UriSchemeHttps && uri.Host == "www.bing.com" && uri.AbsolutePath == "/search" &&
                uri.Query.StartsWith("?q=", StringComparison.Ordinal) && uri.Fragment.Length == 0 &&
                !uri.Query.Contains('&') && Uri.UnescapeDataString(uri.Query[3..]) == query,
                "Search text changed the browser destination or failed to round-trip.");
            Expect(NativeAppsLayout.BrowserTargetUri(" \t ") is null &&
                NativeAppsLayout.BrowserTargetUri("first\nsecond") is null &&
                NativeAppsLayout.BrowserTargetUri(new string('x', 1025)) is null,
                "An empty or invalid browser query was submitted.");
        });
        Check("start-menu-opens-web-addresses-directly", () =>
        {
            Expect(NativeAppsLayout.BrowserTargetUri("  hcgy2018.site  ") == "https://hcgy2018.site/" &&
                NativeAppsLayout.BrowserAddressUri("hcgy2018.site") == "https://hcgy2018.site/",
                "A scheme-less web address went through keyword search.");
            Expect(NativeAppsLayout.BrowserTargetUri("http://example.org:8080/docs?q=a%20b#part") ==
                "http://example.org:8080/docs?q=a%20b#part" &&
                NativeAppsLayout.BrowserTargetUri("example.site/go?next=https://example.org/#part") ==
                "https://example.site/go?next=https://example.org/#part" &&
                NativeAppsLayout.BrowserAddressUri("https://example.zip/") == "https://example.zip/",
                "An address lost its scheme, port, path, query or fragment.");
            var international = new Uri(NativeAppsLayout.BrowserAddressUri("例子.中国/资料")!);
            Expect(international.IdnHost == "xn--fsqu00a.xn--fiqs8s" && Uri.UnescapeDataString(international.AbsolutePath) == "/资料",
                "An international domain or path was lost.");
            foreach (string text in new[] { "hcgy2018.site 教程", "README.md", "report.config", "user@example.com",
                         "1.2.3", @"C:\docs\report.txt", "file:///C:/report.txt", "ftp://example.org/a", "https://example.site:bad/" })
            {
                var target = NativeAppsLayout.BrowserTargetUri(text);
                Expect(NativeAppsLayout.BrowserAddressUri(text) is null &&
                    target == "https://www.bing.com/search?q=" + Uri.EscapeDataString(text),
                    "A keyword, filename or non-web link was treated as a web address.");
            }
        });
        Check("start-menu-footer-targets-windows-user-folders", () =>
        {
            var panel = new NativeSystemPanel();
            NativeSystemUiSession.AddAppsFooter(panel);
            string[] ids = ["file", "download", "eighth-note", "image", "video", "folder-open"];
            string[] labels = ["文档", "下载", "音乐", "图片", "视频", "文件资源管理器"];
            string[] targets = ["shell:Personal", "shell:Downloads", "shell:My Music", "shell:My Pictures", "shell:My Video", ""];
            var rows = panel.Data["rows"]!.AsArray();
            Expect(rows.Select(row => row!["label"]!.GetValue<string>()).SequenceEqual(labels.Append("电源")) &&
                panel.Commands.Keys.SequenceEqual(ids.Select(id => "apps-shortcut:" + id).Append("apps-power")),
                "Start footer controls are missing or out of order.");
            for (int index = 0; index < ids.Length; index++)
            {
                var action = panel.Commands["apps-shortcut:" + ids[index]];
                var start = NativeSystemUiSession.AppsShortcutProcess(action.Arguments["location"]!.GetValue<string>());
                Expect(action.Local == "apps-shortcut" && Path.GetFileName(start.FileName) == "explorer.exe" &&
                    Path.IsPathFullyQualified(start.FileName) && !start.UseShellExecute &&
                    start.ArgumentList.SequenceEqual(targets[index].Length == 0 ? [] : new[] { targets[index] }),
                    "Start footer target does not match the offered Windows folder.");
            }
            var power = panel.Commands["apps-power"];
            Expect(power.Local == "panel" && power.Arguments["kind"]!.GetValue<string>() == NativePopupIds.PowerMenu,
                "The icon-only Start control disconnected the shared power panel.");

            var largePanel = new NativeSystemPanel();
            var rootWindow = NativeAppsLayout.Window(100, 512);
            var folderWindow = NativeAppsLayout.Window(192, 256, NativeAppsLayout.FolderWindowCapacity);
            for (int i = 0; i < rootWindow.Length + folderWindow.Length + 16; i++)
                largePanel.Add("fixture:" + i, "", control: "label");
            NativeSystemUiSession.AddAppsFooter(largePanel);
            Expect(folderWindow.First <= 192 && folderWindow.First + folderWindow.Length >= 216 &&
                largePanel.Commands.Keys.SequenceEqual(panel.Commands.Keys),
                "An expanded folder lost visible apps or pushed the footer past the row budget.");
        });
        Check("start-menu-power-uses-the-single-six-action-panel", () =>
        {
            var empty = JsonSerializer.SerializeToElement(new { });
            var panel = NativeSystemPanel.Build(NativePopupIds.PowerMenu,
                new(empty, empty, new Dictionary<string, JsonElement>()));
            Expect(panel.Data["title"]!.GetValue<string>() == "电源" &&
                panel.Commands.Keys.SequenceEqual(new[] { "lock", "sleep", "restart", "shutdown", "settings", "exit" }),
                "Start and the bar no longer offer the standard power actions.");
            Expect(NativePopupIds.Canonical("@seelen/power-menu") == NativePopupIds.PowerMenu,
                "The power module no longer resolves to its shared panel.");
        });
        Check("stage-display-panel-rebuilds-after-a-monitor-change", () =>
        {
            var empty = JsonSerializer.SerializeToElement(new { });
            var state = new NativeSystemPresentationSession.Published(empty, empty, new Dictionary<string, JsonElement>());
            var displays = JsonSerializer.SerializeToElement(new
            {
                monitors = new[]
                {
                    new { id = "primary", primary = true, rect = new { left = 0, top = 0, right = 1920, bottom = 1080 } },
                    new { id = "external", primary = false, rect = new { left = -2560, top = 0, right = 0, bottom = 1440 } }
                }
            });
            var offered = NativeSystemPanel.Build(NativePopupIds.StageDisplay, state, stageDisplays: displays);
            Expect(offered.Commands.Count == 2 && offered.Commands["stage-display:1"].Local == "stage-display" &&
                offered.Commands["stage-display:1"].Arguments["id"]!.GetValue<string>() == "external",
                "The Stage Manager chooser did not offer the connected display.");
            var changed = JsonSerializer.SerializeToElement(new { monitors = displays.GetProperty("monitors").EnumerateArray().Take(1).ToArray() });
            var refreshed = NativeSystemPanel.Build(NativePopupIds.StageDisplay, state, stageDisplays: changed);
            Expect(refreshed.Commands.Count == 1 && refreshed.Commands["stage-display:0"].Arguments["id"]!.GetValue<string>() == "primary",
                "Refreshing the Stage Manager chooser retained a disconnected display.");
        });
        Check("start-menu-follows-known-Windows-views-and-preserves-local-selection", () =>
        {
            Expect(WindowsStartViews.FromWindows(0)=="category" && WindowsStartViews.FromWindows(1)=="grid" &&
                WindowsStartViews.FromWindows(2)=="list" && WindowsStartViews.FromWindows(9) is null &&
                WindowsStartViews.FromWindows("1") is null, "Unsupported Windows data entered the view selector.");
            Expect(WindowsStartViews.Resolve(null,"list")=="list" && WindowsStartViews.Resolve(null,null)=="grid" &&
                WindowsStartViews.Resolve("category","list")=="category", "Start view preference precedence differs.");
            string workspace = Path.Combine(folder,"start-view-choice");
            var local = StartMenuLayout.Empty with { AllAppsView = "list" };
            StartMenuFolders.Write(workspace, local);
            var reopened = StartMenuFolders.Read(workspace);
            var edited = StartMenuFolders.WithFolders([], reopened, []);
            Expect(edited.AllAppsView=="list", "Editing a folder erased the Start view choice.");
            StartMenuFolders.Write(workspace, edited with { AllAppsView = null });
            Expect(WindowsStartViews.Resolve(StartMenuFolders.Read(workspace).AllAppsView,"category")=="category",
                "Switching back to follow Windows retained the local override.");

            var tool = new StartApplication(WindowsStartCatalog.Id("tool"), "Editor", "", "");
            var utility = new StartApplication(WindowsStartCatalog.Id("utility"), "Éditeur", "", "Packaged!Utility");
            var document = new StartApplication(WindowsStartCatalog.Id("document"), "办公", "", "");
            var package = new StartApplication(WindowsStartCatalog.Id("programs"), "Tools", "", "", Children: [tool]);
            var views = new WindowsStartViews(new([tool, utility, document], [], [], null, [package]));
            Expect(views.Categories.SelectMany(group => group.Children!).Select(app => app.Id).Distinct().Count()==3 &&
                views.Categories.Length==3 && views.Alphabetical.Contains(package) && !views.Alphabetical.Contains(tool),
                "View switching lost an application or repeated a folder member.");
            Expect(views.LetterGroups.Select(group => group.Label).SequenceEqual(new[] { "E", "T", "#" }) &&
                WindowsStartViews.Initial(" 9 test")=="0–9" && WindowsStartViews.Initial("")=="#",
                "Alphabetical view groups differ from the displayed order.");
        });
        Check("dock-file-pins-share-application-menu-and-preserve-original-paths", () =>
        {
            string workspace = Path.Combine(folder,"dock-files");
            Directory.CreateDirectory(workspace);
            string shortcut=Path.Combine(workspace,"App.lnk"), file=Path.Combine(workspace,"Notes.txt"), dir=Path.Combine(workspace,"Folder");
            Directory.CreateDirectory(dir);
            File.WriteAllText(shortcut,"test shortcut, never opened");File.WriteAllText(file,"test file");
            var paths=NativeSystemUiSession.ValidateDockFilePins([shortcut,file,dir,shortcut]);
            var cfg=System.Text.Json.Nodes.JsonNode.Parse("""
                {"dock":{"sections":{"left":[],"center":[],"right":[]}}}
                """)!.AsObject();
            Expect(paths.Length==3 && NativeSystemUiSession.PinDockPaths(cfg,paths) &&
                !NativeSystemUiSession.PinDockPaths(cfg,paths), "Repeated drops created duplicate Dock pins.");
            var center=cfg["dock"]!["sections"]!["center"]!.AsArray();
            Expect(center.Count==3 && center.Select(row=>row!["target"]!.GetValue<string>()).SequenceEqual(paths) &&
                center.All(row=>row!["kind"]!.GetValue<string>()=="application" &&
                    row["pinned"]!.GetValue<bool>() && row["allowPin"]!.GetValue<bool>()),
                "File drops produced a different item type or modified the target path.");
            Expect(File.Exists(shortcut) && File.ReadAllText(file)=="test file" && Directory.Exists(dir),
                "Pinning affected the source files.");
            bool missing=false;
            try { NativeSystemUiSession.ValidateDockFilePins([shortcut,Path.Combine(workspace,"missing.exe")]); }
            catch (FileNotFoundException) { missing=true; }
            Expect(missing, "A drop containing a vanished path was accepted.");
        });
        Check("start-menu-reads-user-and-shared-program-folders", () =>
        {
            string user = Path.Combine(folder, "user-programs"), common = Path.Combine(folder, "shared-programs");
            foreach (string root in new[] { user, common }) Directory.CreateDirectory(Path.Combine(root, "Tools"));
            File.WriteAllText(Path.Combine(user, "Tools", "Editor.lnk"), "fixture");
            File.WriteAllText(Path.Combine(common, "Tools", "Terminal.lnk"), "fixture");
            File.WriteAllText(Path.Combine(common, "Standalone.lnk"), "fixture");
            var groups = StartMenuFolders.ReadPrograms([user, common], path =>
                new(WindowsStartCatalog.Id(path), Path.GetFileNameWithoutExtension(path), path, ""), CancellationToken.None);
            Expect(groups.Length == 1 && groups[0].Name == "Tools" && groups[0].Children!.Length == 2,
                "Start Programs could not combine user and shared groups");
        });
        Check("start-menu-scroll-window-covers-every-viewport", () =>
        {
            foreach (int count in new[] { 0, 24, 96, 97, 220, 8192 })
                for (int showing = 0; showing <= count; showing += 7)
                {
                    var (first, length) = NativeAppsLayout.Window(showing, count);
                    Expect(first >= 0 && first <= showing && length <= 96 &&
                        first + length >= Math.Min(count, showing + 80) && first + length <= count, "App scrolling dropped rows");
                }
        });
        var store=new StateStore(Path.Combine(folder,"normal"));
        var state=new LayoutState{Boards=[new(){Id="screen-stable-a",Name="主屏",Boxes=[new(){Id="box-a",Name="工作"},new(){Id="box-b",Name="待整理"}]}]};
        var item=new DesktopItem{Name="示例.txt",Target=Path.Combine(folder,"示例.txt")};File.WriteAllText(item.Target,"source must remain untouched");
        Check("atomic-save-and-restart",()=>{LayoutActions.Add(state.Boards[0].Boxes[0],[item]);store.Save(state);Expect(store.Load().Boards[0].Boxes[0].Items[0].Target==item.Target,"restart lost reference");});
        Check("deduplicate-and-move-between-boxes",()=>{LayoutActions.Add(state.Boards[0].Boxes[0],[item]);Expect(state.Boards[0].Boxes[0].Items.Count==1,"duplicate reference");LayoutActions.Move(state,"box-a",item.Target,"box-b");store.Save(state);Expect(state.Boards[0].Boxes[0].Items.Count==0&&state.Boards[0].Boxes[1].Items.Count==1,"move failed");});
        Check("move-to-existing-reference-keeps-one",()=>{LayoutActions.Add(state.Boards[0].Boxes[0],[item]);LayoutActions.Move(state,"box-a",item.Target,"box-b");Expect(state.Boards[0].Boxes[1].Items.Count==1,"duplicate destination");});
        Check("remove-reference-never-changes-file",()=>{state.Boards[0].Boxes[1].Items.Clear();store.Save(state);Expect(File.ReadAllText(item.Target)=="source must remain untouched","source altered");});
        Check("invalid-model-does-not-overwrite-layout",()=>{var before=File.ReadAllBytes(store.FilePath);var invalid=StateStore.Copy(state);invalid.Boards[0].Boxes[0].Items.Add(new(){Name="relative",Target="relative.txt"});try{store.Save(invalid);throw new Exception("invalid accepted");}catch(InvalidDataException){}Expect(before.SequenceEqual(File.ReadAllBytes(store.FilePath)),"invalid overwrote file");});
        Check("write-failure-keeps-prior-layout",()=>{var before=File.ReadAllBytes(store.FilePath);using(var lockFile=new FileStream(store.FilePath,FileMode.Open,FileAccess.Read,FileShare.Read)){try{store.Save(state);throw new Exception("locked file accepted");}catch(IOException){}}Expect(before.SequenceEqual(File.ReadAllBytes(store.FilePath)),"write failure altered file");});
        Check("future-schema-is-readonly-and-preserved",()=>{var future=new StateStore(Path.Combine(folder,"future"));Directory.CreateDirectory(future.DirectoryPath);File.WriteAllText(future.FilePath,JsonSerializer.Serialize(new{SchemaVersion=StateStore.LatestSchemaVersion+1,Secret="retain"}));var before=File.ReadAllText(future.FilePath);var loaded=future.Load();Expect(future.ReadOnly,"future writable");try{future.Save(loaded);throw new Exception("future overwritten");}catch(InvalidOperationException){}Expect(before==File.ReadAllText(future.FilePath),"future data lost");});
        Check("corruption-recovery-is-explicit-and-retains-original",()=>{File.WriteAllText(store.FilePath,"corrupt");var recovered=new StateStore(store.DirectoryPath);var backup=recovered.Load();Expect(recovered.ReadOnly&&recovered.BackupAvailable,"corrupt data not protected");Expect(File.ReadAllText(store.FilePath)=="corrupt","silent repair");recovered.RestoreBackup();Expect(!recovered.ReadOnly&&Directory.GetFiles(store.DirectoryPath,"*.corrupt-*").Length==1,"recovery lost original");});
        Check("disconnected-board-data-survives-serialization",()=>{var restored=store.Load();restored.Boards.Add(new(){Id="screen-stable-disconnected",Name="已断开",Boxes=[new(){Name="保留",Items=[item]}]});store.Save(restored);Expect(store.Load().Boards.Any(x=>x.Id=="screen-stable-disconnected"&&x.Boxes[0].Items.Count==1),"disconnected data lost");});
        CompositionParityTests.Run(folder,Check,Expect);
        Check("shell-view-reuses-only-consecutive-equal-projections",()=>{
            var empty=new NativeSystemUiSession.View(default);
            var first=empty.Next(JsonNode.Parse("""{"monitors":[{"dock":true}],"title":"桌面"}""")!.AsObject());
            var same=first.Next(JsonObject.Create(first.Data)!);
            var changed=same.Next(JsonNode.Parse("""{"monitors":[{"dock":false}],"title":"桌面"}""")!.AsObject());
            var back=changed.Next(JsonObject.Create(first.Data)!);
            Expect(ReferenceEquals(first,same),"Identical projections should reuse the immutable view.");
            Expect(!first.Matches(null)&&!first.Matches(changed)&&back.Matches(first),"Failed updates require a retry, and equal snapshots match by content.");
            var rich=JsonNode.Parse("""{"caption":"中文 + & < > 🌗","image":"abc","count":1.25}""")!.AsObject();
            var richView=empty.Next(rich);
            var app=JsonNode.Parse("""{"type":"AppOrFile","path":"D:\\link.lnk","nativeLaunch":{"executable":"D:\\file.exe"}}""")!.AsObject();
            const string identity="D:\\link.lnk\n\nD:\\file.exe";
            Expect(NativeSystemUiSession.MatchesJump(app,identity),"Nested native target must match.");
            app["iconExecutable"]="";
            Expect(!NativeSystemUiSession.MatchesJump(app,identity),"An explicit empty path invalidates an old target.");
            app["umid"]="test!App";
            Expect(NativeSystemUiSession.MatchesJump(app,"D:\\link.lnk\ntest!App\n"),"Packaged apps can use their app id.");
            app["type"]="Separator";
            Expect(!NativeSystemUiSession.MatchesJump(app,"D:\\link.lnk\ntest!App\n"),"A stale id does not authorize a different kind of item.");
            Expect(richView.Serialized.SequenceEqual(JsonSerializer.SerializeToUtf8Bytes(rich)),"Preserve exact JSON escaping and numbers.");
            Parallel.For(0,32,i=>{
                var row=new JsonObject{["value"]=i,["padding"]=new string('中',1024)};
                var saved=richView.Next(row);
                if(saved.Data.GetProperty("value").GetInt32()!=i || !saved.Serialized.SequenceEqual(JsonSerializer.SerializeToUtf8Bytes(row)))throw new Exception("Concurrent shell view changed.");
            });
            Expect(!ReferenceEquals(changed,same)&&!changed.Data.GetProperty("monitors")[0].GetProperty("dock").GetBoolean(),"A changed monitor must invalidate the cached view.");
            Expect(first.Data.GetProperty("monitors")[0].GetProperty("dock").GetBoolean()&&back.Data.GetRawText()==System.Text.Encoding.UTF8.GetString(first.Serialized),"Old readers and a return to a previous projection must both be valid.");
        });
        Check("shortcut-new-upgraded-disabled-corrupt-and-readonly",()=>{
            string fresh=Path.Combine(folder,"shortcut-fresh"),upgrade=Path.Combine(folder,"shortcut-upgrade");
            Expect(ShortcutPreferences.Initialize(fresh,false).Modes==0,"Fresh installations inherit Windows shortcuts.");
            var receipt=Path.Combine(upgrade,"runtime/system/native-ready.json");
            StateStore.AtomicWrite(receipt,JsonSerializer.Serialize(new{schemaVersion=1,protocol=NativeSystemClient.Protocol,version="0.4.0",adapterPid=1,backendPid=2}),null);
            Expect(ShortcutPreferences.Initialize(upgrade,false)==new ShortcutPreferences(true,false),"Verified upgrade preserves standalone Win only.");
            string keyboardPath=Path.Combine(upgrade,"data/keyboard-shortcuts.json");
            File.WriteAllText(keyboardPath,"{\"schema\":1,\"win\":false,\"winA\":true}");
            Expect(ShortcutPreferences.Initialize(upgrade,false)==new ShortcutPreferences(false,true),"Legacy shortcuts preserve Win+A and leave Win+N with Windows.");
            new ShortcutPreferences(false,true,true).Save(upgrade);
            Expect(ShortcutPreferences.Initialize(upgrade,false)==new ShortcutPreferences(false,true,true),"An explicit Win+N choice survives restart.");
            Expect(!ShortcutPreferences.Initialize(upgrade,false).WinShiftS,"Win+Shift+S is opt-in on upgrade.");
            new ShortcutPreferences(WinShiftS:true).Save(upgrade);
            Expect(ShortcutPreferences.Initialize(upgrade,false).Modes==8,"Screen capture can be enabled without overriding Start.");
            new ShortcutPreferences(true,true,true,true).Save(upgrade);
            Expect(ShortcutPreferences.Initialize(upgrade,false).Modes==15,"All four shortcut choices survive restart.");
            new ShortcutPreferences(true,true,true,false).Save(upgrade);
            Expect(ShortcutPreferences.Initialize(upgrade,false).Modes==7,"Disabling capture preserves all other shortcuts.");
            Expect(ShortcutPreferences.Initialize(upgrade,true).Modes==0,"Readonly store must fail open.");
            Expect(!ShortcutPreferences.Initialize(upgrade,false).WinD,"Win+D is off on upgrade.");
            var origin=Guid.NewGuid();var dedicated=Guid.NewGuid();var ids=new List<Guid>{origin};int creates=0;
            Guid Reserve(Guid saved,bool enable)=>ReservedDesktopShell.Resolve(saved,enable,()=>ids.ToArray(),()=>origin,
                ()=>{++creates;ids.Add(dedicated);return dedicated;});
            Expect(Reserve(Guid.Empty,false)==Guid.Empty&&creates==0,"Startup cannot create a desktop.");
            Expect(Reserve(Guid.Empty,true)==dedicated&&Reserve(dedicated,true)==dedicated&&creates==1,"Reuse one dedicated desktop.");
            var preferences=new ShortcutPreferences(WinD:true,ReservedDesktop:dedicated);
            preferences.Save(upgrade);
            Expect(ShortcutPreferences.Initialize(upgrade,false)==preferences,"Win+D desktop must survive restart.");
            (preferences with{WinD=false}).Save(upgrade);
            Expect(ShortcutPreferences.Initialize(upgrade,false) is {WinD:false} stored&&stored.ReservedDesktop==dedicated,"Off preserves desktop identity.");
            ids.Remove(dedicated);
            Expect(Reserve(dedicated,false)==Guid.Empty&&creates==1,"Deleting the desktop cannot cause automatic recreation.");
            var settings=Path.Combine(upgrade,"data/keyboard-shortcuts.json");
            var attributes=File.GetAttributes(settings);
            try {
                File.SetAttributes(settings,attributes|FileAttributes.ReadOnly);
                Expect(ShortcutPreferences.Initialize(upgrade,false).Modes==0,"A read-only preference file cannot capture system keys.");
            } finally { File.SetAttributes(settings,attributes); }
            File.WriteAllText(settings,new string('x',8193));
            Expect(ShortcutPreferences.Initialize(upgrade,false).Modes==0,"An oversized preference file must fail open.");
            File.WriteAllText(settings,"{");Expect(ShortcutPreferences.Initialize(upgrade,false).Modes==0,"Damaged JSON must fail open.");
            File.WriteAllText(settings,"{\"schema\":1,\"win\":true}");Expect(ShortcutPreferences.Initialize(upgrade,false).Modes==0,"Missing fields must fail open.");
        });
        Check("volume-feedback-is-only-for-confirmed-output-release",()=>{
            Expect(NativeVolumeFeedback.ShouldPlay(true,"audio-action",1,false),"Confirmed master release should play.");
            foreach(var input in new[]{(false,"audio-action",.5,false),(true,"audio-action",0d,false),(true,"audio-action",.5,true),(true,"brightness-action",.5,false),(true,"microphone-action",.5,false)})
                Expect(!NativeVolumeFeedback.ShouldPlay(input.Item1,input.Item2,input.Item3,input.Item4),"Gesture or unrelated operation played feedback.");
        });
        GridSelfTests.Run(folder,Check,Expect);
        ManagedFileSelfTests.Run(folder,Check,Expect);
        HostSelectionSelfTests.Run(folder,Check,Expect);
        Check("desktop-drop-exact-reference-without-moving-source",()=>
        {
            var desktop=new[]{item};var resolved=DesktopDrop.Resolve(desktop,[Path.GetFileName(item.Target),Path.GetFileName(item.Target)]);
            Expect(resolved.Length==1&&resolved[0].Target==item.Target&&File.ReadAllText(item.Target)=="source must remain untouched","desktop drop altered or misidentified source");
        });
        Check("desktop-drop-rejects-ambiguous-missing-and-path-input",()=>
        {
            foreach(var names in new[]{new[]{Path.GetFileName(item.Target)},new[]{"missing.txt"},new[]{"../示例.txt"}})
            {
                try{DesktopDrop.Resolve([item,new(){Name="同名",Target=Path.Combine(folder,"other",Path.GetFileName(item.Target))}],names);throw new Exception("ambiguous or unknown drop accepted");}catch(LayoutEditException){}
            }
        });
        var image=ExampleImage();image.Caption="截图说明：红色方框";
        var feedbackRoot=Path.Combine(folder,"feedback");
        Check("image-report-preserves-bytes-caption-and-relative-paths",()=>
        {
            string source=Path.Combine(folder,"标注.png");File.WriteAllBytes(source,image.Bytes);
            var selected=FeedbackStore.ReadFile(source);selected.Caption=image.Caption;var original=File.ReadAllBytes(source);
            string path=FeedbackStore.Save(feedbackRoot,new{description="检查截图",version=AppController.Version},[selected,selected]);
            using var report=JsonDocument.Parse(File.ReadAllText(path));var attachments=report.RootElement.GetProperty("attachments");
            Expect(attachments.GetArrayLength()==2,"duplicate names lost an image");
            foreach(var attachment in attachments.EnumerateArray())
            {
                string relative=attachment.GetProperty("file").GetString()!;
                Expect(!Path.IsPathRooted(relative)&&!relative.Contains(".."),"absolute or escaping path");
                var saved=File.ReadAllBytes(Path.Combine(Path.GetDirectoryName(path)!,relative));
                Expect(saved.SequenceEqual(original),"annotation pixels or image metadata changed");
                Expect(attachment.GetProperty("sha256").GetString()==Convert.ToHexString(SHA256.HashData(saved)).ToLowerInvariant(),"image digest wrong");
                Expect(attachment.GetProperty("caption").GetString()==image.Caption,"caption lost");
            }
            Expect(File.ReadAllBytes(source).SequenceEqual(original),"original image changed");
            Expect(!File.ReadAllText(path).Contains(source,StringComparison.OrdinalIgnoreCase),"source path included");
        });
        Check("invalid-images-and-count-limit-do-not-commit",()=>
        {
            int before=Directory.GetDirectories(feedbackRoot).Length;
            try{FeedbackStore.FromBytes("pretend.png",[1,2,3]);throw new Exception("invalid image accepted");}catch(NotSupportedException){}catch(System.IO.FileFormatException){}
            try{FeedbackStore.Save(feedbackRoot,new{description="too many"},Enumerable.Repeat(image,7).ToArray());throw new Exception("count limit ignored");}catch(InvalidDataException){}
            Expect(Directory.GetDirectories(feedbackRoot).Length==before,"invalid report partially committed");
        });
        Check("text-only-feedback-still-supported",()=>
        {
            string path=FeedbackStore.Save(feedbackRoot,new{description="只有文字",status="待评估"},[]);
            using var report=JsonDocument.Parse(File.ReadAllText(path));Expect(report.RootElement.GetProperty("attachments").GetArrayLength()==0,"text report failed");
        });
        Check("feedback-write-failure-keeps-input-for-retry",()=>
        {
            string blocked=Path.Combine(folder,"blocked-feedback");File.WriteAllText(blocked,"keep");var before=image.Bytes.ToArray();
            try{FeedbackStore.Save(blocked,new{description="retry"},[image]);throw new Exception("blocked write succeeded");}catch(IOException){}
            Expect(image.Caption=="截图说明：红色方框"&&image.Bytes.SequenceEqual(before)&&File.ReadAllText(blocked)=="keep","draft or prior file changed");
        });
        StateStore.AtomicWrite(Path.GetFullPath(output),JsonSerializer.Serialize(new{version=AppController.Version,at=DateTimeOffset.Now,allPass=true,checks=results,testDirectory=folder,scope="Isolated state/storage tests; no user input acceptance"},StateStore.Json),null);
    }
    internal static FeedbackImage ExampleImage()
    {
        var visual=new DrawingVisual();using(var draw=visual.RenderOpen())
        {
            draw.DrawRectangle(Brushes.AliceBlue,null,new System.Windows.Rect(0,0,640,360));
            draw.DrawRectangle(Brushes.White,new Pen(Brushes.SlateGray,2),new System.Windows.Rect(40,40,560,280));
            draw.DrawRectangle(null,new Pen(Brushes.Red,5),new System.Windows.Rect(80,90,200,100));
        }
        var bitmap=new RenderTargetBitmap(640,360,96,96,PixelFormats.Pbgra32);bitmap.Render(visual);
        var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(bitmap));using var stream=new MemoryStream();encoder.Save(stream);
        return FeedbackStore.FromBytes("标注截图示例.png",stream.ToArray());
    }
}
