using System.Text.Json;
using System.Text.Json.Nodes;
using MagicCommunity;

internal static class InputMotionChecks
{
    internal static async Task<int> CheckSelector(NativeSystemClient backend, IDictionary<string,bool> checks, JsonElement profiles)
    {
        void Require(string name, bool pass) => checks[name] = pass;
        var selector = await backend.Request("input-read", new { includeProfiles = true });
        var choices = selector.GetProperty("layouts").EnumerateArray().ToArray();
        var emptyInputState = JsonSerializer.SerializeToElement(new { });
        var panel = NativeSystemPanel.Build("@magic/keyboard-selector", new NativeSystemPresentationSession.Published(
            emptyInputState, emptyInputState, new Dictionary<string,JsonElement> { ["input"] = selector }));
        var panelRows = panel.Data["layouts"]!.AsArray();
        string Id(JsonElement row) => row.GetProperty("id").GetString()!;
        Require("selector-rows-have-unique-ids-and-at-most-one-active", choices.Length > 0 &&
            choices.Select(Id).Distinct().Count() == choices.Length && choices.Count(row => row.GetProperty("selected").GetBoolean()) <= 1);
        Require("selector-presents-each-method-with-its-own-name", panelRows.Count == choices.Length &&
            choices.Select((row,i) => panelRows[i]!["id"]!.GetValue<string>() == Id(row) &&
                (!row.TryGetProperty("methodName",out var method) || panelRows[i]!["name"]!.GetValue<string>().StartsWith(method.GetString()!,StringComparison.Ordinal))).All(match => match));
        Require("selector-only-offers-routed-selectable-rows", choices.All(row => {
            string id = Id(row);
            if (!row.GetProperty("selectable").GetBoolean()) return !panel.Commands.ContainsKey(id);
            if (!panel.Commands.TryGetValue(id,out var command)) return false;
            return id.StartsWith("profile:",StringComparison.Ordinal)
                ? command.Operation == "input-profile-select" && command.Arguments["profileId"]?.GetValue<string>() == id[8..] &&
                  command.Arguments["scope"]?.GetValue<string>() == "current-desktop"
                : command.Operation == "input-select" && command.Arguments["layoutId"]?.GetValue<string>() == id;
        }));
        if (profiles.GetProperty("available").GetBoolean()) {
            var services = profiles.GetProperty("profiles").EnumerateArray().Where(row => row.GetProperty("kind").GetString() == "text-service").ToArray();
            Require("selector-includes-every-enabled-keyboard-service-and-skips-unrelated-services", services.All(row =>
                panel.Commands.ContainsKey("profile:" + Id(row)) == (row.GetProperty("keyboard").GetBoolean() && row.GetProperty("enabled").GetBoolean())));
            if (services.FirstOrDefault(row => panel.Commands.ContainsKey("profile:" + Id(row))) is { ValueKind: JsonValueKind.Object } service) {
                bool stale = false;
                try { await backend.Request("input-profile-select",new { profileId = Id(service), scope = "current-desktop", windowId = "input:forged" }); }
                catch(NativeSystemRequestException error) { stale = error.Message.Contains("Input target expired",StringComparison.Ordinal); }
                Require("selector-profile-revalidates-captured-target-before-changing-input", stale);
            }
        }
        return choices.Length;
    }

    internal static async Task<int> Run(string executable, string hash, string output)
    {
        var checks = new Dictionary<string, bool>();
        JsonElement Input(string window, string id, string locale, bool available, bool known, bool native) =>
            JsonSerializer.SerializeToElement(new
            {
                foregroundWindow = window, available, imeAvailable = known, imeOpen = native, imeNative = native,
                layouts = new[] { new { id, locale, name = "Fixture", selected = true } }
            });

        var notice = new NativeInputNotice();
        checks["First confirmed layout sets a baseline"] = !notice.Observe(Input("20", "a", "zh-CN", true, true, true));
        checks["Unavailable mode and lost focus samples preserve the baseline"] =
            !notice.Observe(Input("20", "a", "zh-CN", true, false, false)) &&
            !notice.Observe(Input("0", "a", "zh-CN", false, false, false));
        checks["Confirmed mode change is emitted once"] =
            notice.Observe(Input("20", "a", "zh-CN", true, true, false)) &&
            (string?)notice.Current?["detail"] == "Fixture · 英文输入" &&
            !notice.Observe(Input("20", "a", "zh-CN", true, true, false));
        checks["Window changes rebase without false notifications"] =
            !notice.Observe(Input("30", "b", "en-US", true, false, false));
        checks["Keyboard layout ID changes are detected"] =
            notice.Observe(Input("30", "c", "fr-FR", true, false, false));
        var lastNotice = notice.Current;
        checks["Background refresh updates the baseline without a toast"] =
            !notice.Observe(Input("30", "d", "en-US", true, false, false), switchEvent: false) &&
            ReferenceEquals(lastNotice, notice.Current) &&
            !notice.Observe(Input("30", "d", "en-US", true, false, false));
        notice.Reset();
        checks["Re-enabling the module starts with a fresh baseline"] =
            !notice.Observe(Input("30", "b", "en-US", true, false, false)) && notice.Current is null;

        var system = JsonSerializer.SerializeToElement(new { memoryLoadPercent = 76, power = new { batteryPercent = 81 } });
        var windows = Enumerable.Range(0, 120).Select(i => new
        {
            id = "fixture:" + i, hwnd = i.ToString(), title = "Owned test window " + i,
            executable = @"C:\OwnedFixture\Notepad.exe", left = 20, top = 40, right = 1280, bottom = 720
        }).ToArray();
        var withSystem = JsonSerializer.SerializeToElement(new { revision = 2, windows, system });
        var windowOnly = JsonSerializer.SerializeToElement(new { revision = 3, windows });
        var sample = NativeSystemPresentationSession.UpdateSystemSample(withSystem, default);
        checks["Window-only updates keep the last system reading"] =
            NativeSystemPresentationSession.UpdateSystemSample(windowOnly, sample).Equals(sample) &&
            sample.GetProperty("power").GetProperty("batteryPercent").GetInt32() == 81;
        checks["A new system reading replaces the retained sample"] =
            NativeSystemPresentationSession.UpdateSystemSample(
                JsonSerializer.SerializeToElement(new { system = new { memoryLoadPercent = 42 } }), sample)
                .GetProperty("memoryLoadPercent").GetInt32() == 42;

        // Reproduce the previous production projection on the same fixture.
        Action oldUpdate = () =>
        {
            var incoming = JsonNode.Parse(windowOnly.GetRawText())!.AsObject();
            incoming["system"] = JsonNode.Parse(system.GetRawText());
            using var merged = JsonDocument.Parse(incoming.ToJsonString());
            _ = merged.RootElement.Clone();
        };
        Action newUpdate = () => sample = NativeSystemPresentationSession.UpdateSystemSample(windowOnly, sample);
        const int passes = 250;
        long Allocated(Action update)
        {
            for (int i = 0; i < 32; ++i) update();
            long before = GC.GetAllocatedBytesForCurrentThread();
            for (int i = 0; i < passes; ++i) update();
            return GC.GetAllocatedBytesForCurrentThread() - before;
        }
        long priorBytes = Allocated(oldUpdate), currentBytes = Allocated(newUpdate);
        checks["A window-only update does not copy the window packet"] = priorBytes > 0 && currentBytes == 0;

        string folder = Path.GetDirectoryName(Path.GetFullPath(output))!;
        Directory.CreateDirectory(folder);
        var stateDirectory = Path.Combine(folder, "input-owned-state");
        Directory.CreateDirectory(stateDirectory);
        await using var backend = await NativeSystemClient.Start(executable, hash, CancellationToken.None, stateDirectory);
        var active = await backend.Request("subscribe", new { input = true, windows = false, system = false });
        bool raw = NativeSystemPanel.Flag(active, "inputRawEvents");
        bool shell = NativeSystemPanel.Flag(active, "inputShellEvents");
        double rawError = NativeSystemPanel.Number(active, "inputRawError"), shellError = NativeSystemPanel.Number(active, "inputShellError");
        checks["Input subscriptions do not require window tracking or the shortcut hook"] =
            NativeSystemPanel.Flag(active, "inputSubscribed") && !NativeSystemPanel.Flag(active, "shortcutHookActive") &&
            (raw || rawError != 0) && (shell || shellError != 0);
        var read = await backend.Request("input-read", new { });
        bool sampled = NativeSystemPanel.Flag(read, "available");
        checks["A read identifies the foreground layout or returns an error"] = sampled
            ? NativeInputNotice.Selected(read).ValueKind == JsonValueKind.Object
            : NativeSystemPanel.Number(read, "inputError") != 0;
        await backend.Request("unsubscribe", new { });
        var released = await backend.Request("health", new { });
        checks["Unsubscribe releases both input event sources"] =
            !NativeSystemPanel.Flag(released, "inputSubscribed") && !NativeSystemPanel.Flag(released, "inputRawEvents") &&
            !NativeSystemPanel.Flag(released, "inputShellEvents");

        int selectorChoices = await CheckSelector(backend, checks, await backend.Request("input-profiles", new { }));
        bool allPass = checks.Values.All(pass => pass);
        File.WriteAllText(output, JsonSerializer.Serialize(new
        {
            allPass, checks, raw, shell, rawError, shellError, sampled, selectorChoices,
            allocation = new { passes, windows = windows.Length, priorBytes, currentBytes },
            scope = "Owned backend and synthetic presentation updates. No simulated keypresses or live desktop activation."
        }, new JsonSerializerOptions { WriteIndented = true }));
        return allPass ? 0 : 1;
    }
}
