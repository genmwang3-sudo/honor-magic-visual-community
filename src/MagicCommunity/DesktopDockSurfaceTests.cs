using System.IO;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace MagicCommunity;
internal static class DesktopDockSurfaceTests
{
    private const BindingFlags Instance = BindingFlags.Instance | BindingFlags.NonPublic;
    internal static void Run(string fixture, Action<string, Action> check, Action<bool, string> expect)
    {
        string root = Path.Combine(fixture, "dock-input"); Directory.CreateDirectory(root);
        var samples = new List<object>();
        var rows = new List<(string Name, Display Work, Display Surface, int Height)>();
        Display[] Screens(uint dpi) => [
            new("board-a", "Primary", "DISPLAY1", 0, 40, 1920, 940, true)
                { PixelWidth = 1920, PixelHeight = 1080, Dpi = 96 },
            new("board-b", "Secondary", "DISPLAY2", -2560, -860, 2560, 1200, false)
                { PixelX = -2560, PixelY = -900, PixelWidth = 2560, PixelHeight = 1440, Dpi = dpi }];
        JsonObject Project(Display[] screens, int pins)
        {
            var config = NativeSystemBarDefaults.CreateInstalledConfiguration();
            config["preferences"]![NativeDockPin.DisplaysPreference] =
                new JsonArray(Enumerable.Range(0, screens.Length).Where(i => (pins & (1 << i)) != 0)
                    .Select(i => (JsonNode?)JsonValue.Create(screens[i].Device)).ToArray());
            var provider = JsonSerializer.SerializeToElement(new { protocol = NativeSystemClient.Protocol,
                displays = screens.Select(s => new { id = s.Device, primary = s.Primary,
                    left = s.PixelX, top = s.PixelY, width = s.PixelWidth, height = s.PixelHeight, dpi = s.Dpi }) });
            return NativeSystemPresentation.Project(provider, JsonSerializer.SerializeToElement(config));
        }
        foreach (uint dpi in new uint[] { 96, 120, 144, 192 })
        {
            var screens = Screens(dpi);
            for (int pins = 0; pins < 4; pins++)
            {
                var state = Project(screens, pins); var bridge = Bridge(root);
                bridge.NativeShellWorkspace(JsonSerializer.SerializeToElement(state));
                foreach (int i in new[] { 0, 1 })
                {
                    var screen = screens[i]; var surface = bridge.DesktopSurface(screen);
                    string name = $"dpi-{dpi}-pins-{pins}-{screen.Device}";
                    int height = (pins & (1 << i)) != 0 ? screen.PixelY + screen.PixelHeight - screen.Y : screen.Height;
                    rows.Add((name, screen, surface, height));
                    samples.Add(new { name, pin = (pins & (1 << i)) != 0, work = screen, surface,
                        snapshot = state, expectedHeight = height });
                }
            }
        }
        var json = new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase, WriteIndented = true };
        File.WriteAllText(Path.Combine(root, "dock-input-surfaces.json"), JsonSerializer.Serialize(new {
            scope = "Production projection and input bounds, without a controller constructor, watchers, IPC or live displays",
            cases = samples }, json));
        check("dock-input-covers-only-each-pinned-bottom-strip-at-96-120-144-192-dpi", () => {
            foreach (var row in rows)
            {
                expect(row.Surface.Height == row.Height, row.Name + ": per-screen pin did not cover its reserved input strip");
                expect(row.Surface with { Height = row.Work.Height } == row.Work, row.Name + ": input expansion changed another display field");
            }
        });
        check("dock-input-explicit-per-screen-state-overrides-legacy-with-absent-state-fallback", () => {
            foreach (bool legacy in new[] { false, true })
            foreach (bool? pin in new bool?[] { null, false, true })
            {
                var screen = Screens(96)[0]; var bridge = Bridge(root);
                var state = Project([screen], 0);
                state["dockSettings"]!["dockPinned"] = legacy;
                var monitor = state["monitors"]![0]!.AsObject();
                if (pin is null) monitor.Remove("dockPinned"); else monitor["dockPinned"] = pin.Value;
                bridge.NativeShellWorkspace(JsonSerializer.SerializeToElement(state));
                bool extend = pin ?? legacy;
                expect(bridge.DesktopSurface(screen).Height == (extend ? 1040 : 940), $"Legacy={legacy}, per-screen={pin}: precedence/fallback mismatch");
            }
        });
        check("dock-input-does-not-expand-disabled-missing-side-or-legacy-renderer", () => {
            foreach (string gate in new[] { "disabled", "absent", "Left", "Right", "Top", "legacy-renderer", "unknown-pixels" })
            {
                var screen = Screens(96)[0]; var bridge = Bridge(root, gate != "legacy-renderer");
                var state = Project([screen], 1);
                if (gate == "disabled") state["dockSettings"]!["enabled"] = false;
                if (gate == "absent") state["monitors"]![0]!["dock"] = false;
                if (gate is "Left" or "Right" or "Top") state["dockSettings"]!["position"] = gate;
                if (gate == "unknown-pixels") screen = screen with { PixelHeight = 0 };
                bridge.NativeShellWorkspace(JsonSerializer.SerializeToElement(state));
                expect(bridge.DesktopSurface(screen) == screen, gate + ": unrelated input area expanded");
            }
        });
        check("dock-input-unpin-repin-and-display-reconnect-publish-once-without-grid-change", () => {
            var screens = Screens(144); var bridge = Bridge(root); int notifications = 0;
            bridge.NativeWorkspaceChanged += () => notifications++;
            var state = JsonSerializer.SerializeToElement(Project(screens, 1)); bridge.NativeShellWorkspace(state);
            long version = bridge.NativeWorkspaceVersion;
            var footprint = bridge.NativeDock("DISPLAY1");
            bridge.NativeShellWorkspace(state);
            expect(bridge.NativeWorkspaceVersion == version && notifications == 1, "Repeated geometry redundantly published");
            var before = JsonSerializer.Serialize(screens);
            var board = new Board { Id = "board-a" };
            string grid = JsonSerializer.Serialize(DesktopGridLayout.Project(board, screens[0], 1, footprint));
            bridge.NativeShellWorkspace(JsonSerializer.SerializeToElement(Project(screens, 2)));
            expect(bridge.NativeWorkspaceVersion == version + 1 && notifications == 2, "Per-screen pin transition did not publish once");
            expect(bridge.DesktopSurface(screens[0]) == screens[0] && bridge.DesktopSurface(screens[1]).Height == 1400, "Unpin/repin did not update input bounds");
            expect(bridge.NativeDock("DISPLAY1") == footprint && before == JsonSerializer.Serialize(screens) &&
                grid == JsonSerializer.Serialize(DesktopGridLayout.Project(board, screens[0], 1, bridge.NativeDock("DISPLAY1"))), "Input expansion changed grid, footprint or source geometry");
            bridge.NativeShellWorkspace(JsonSerializer.SerializeToElement(Project([screens[0]], 0)));
            expect(bridge.DesktopSurface(screens[1]) == screens[1], "Removed display retained its input pin");
            bridge.NativeShellWorkspace(JsonSerializer.SerializeToElement(Project(screens, 2)));
            expect(bridge.DesktopSurface(screens[1]).Height == 1400, "Reconnected display lost its pin");
            expect(bridge.DesktopSurface(screens[1] with { Device = "display2" }).Height == 1400, "Display identity unexpectedly became case sensitive");
        });
    }

    // Seed only the fields needed by the real geometry path. A normal bridge
    // constructor would start desktop watchers, Shell services and IPC.
    private static DesktopBridge Bridge(string root, bool composition = true)
    {
        var controller = (AppController)RuntimeHelpers.GetUninitializedObject(typeof(AppController));
        typeof(AppController).GetField("<Root>k__BackingField", Instance)!.SetValue(controller, root);
        var bridge = (DesktopBridge)RuntimeHelpers.GetUninitializedObject(typeof(DesktopBridge));
        void Set(string name, object value) => typeof(DesktopBridge).GetField(name, Instance)!.SetValue(bridge, value);
        Set("controller", controller); Set("compositionRenderer", composition);
        Set("changes", new DesktopChanges()); Set("nativeDocks", new Dictionary<string, DesktopDockFootprint>(StringComparer.Ordinal));
        Set("pinnedBottomScreens", new HashSet<string>(StringComparer.OrdinalIgnoreCase));
        Set("<InitialBarSizing>k__BackingField", new BarSizingPreferences(40, 64));
        return bridge;
    }
}
