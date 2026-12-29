using MagicCommunity;
using System.Text.Json;

internal static class TrayOrderChecks
{
    internal static void Run(string nativeContract, string output)
    {
        using var document = JsonDocument.Parse(File.ReadAllText(nativeContract));
        int cases = 0, rejected = 0;
        foreach (var item in document.RootElement.EnumerateArray())
        {
            var original = item.GetProperty("original").EnumerateArray().Select(x => x.GetString()!).ToArray();
            var expected = item.GetProperty("preview").EnumerateArray().Select(x => x.GetString()!).ToArray();
            var actual = NativeTrayOrder.Move(original, item.GetProperty("id").GetString()!, item.GetProperty("destination").GetString()!, item.GetProperty("after").GetBoolean());
            if (!actual.SequenceEqual(expected)) throw new InvalidOperationException($"Native preview / saved order mismatch, case {cases}.");
            ++cases;
        }
        foreach (var (order, source, destination) in new (string[], string, string)[]
        {
            (["a", "b"], "missing", "b"),
            (["a", "b"], "a", "missing"),
            (["a", "a", "b"], "a", "b"),
            (["a", "", "b"], "a", "b"),
            ([], "a", "b"),
            (Enumerable.Range(0,257).Select(x => x.ToString()).ToArray(), "0", "1")
        })
        {
            try { NativeTrayOrder.Move(order, source, destination, true); }
            catch (InvalidDataException) { ++rejected; continue; }
            throw new InvalidOperationException("Invalid or expired tray target was accepted.");
        }
        // Order persistence uses stable IDs; source inventory and pin state are
        // owned separately and must not be changed while constructing the plan.
        string[] inventory = ["a", "b", "c"];
        var reordered = NativeTrayOrder.Move(inventory, "a", "c", true);
        if (!inventory.SequenceEqual(new[] { "a", "b", "c" }) ||
            !NativeTrayOrder.Move(reordered, "a", "b", false).SequenceEqual(inventory))
            throw new InvalidOperationException("Round trip mutated the input or failed to restore order.");
        var state = new NativeSystemPresentationSession.Published(default, default, new Dictionary<string, JsonElement>());
        var panel = NativeSystemPanel.Build("@magic/system-tray", state);
        if (panel.Commands.ContainsKey("@layout:tray-anchor-edit") ||
            NativeSystemPanel.Build("@magic/quick-settings", state).Commands.ContainsKey("@layout:tray-list"))
            throw new InvalidOperationException("Temporary menu editing or another panel can change the tray view.");
        foreach (string raw in new[] { "{}", """{"listView":null}""", """{"listView":"true"}""", """{"listView":1}""" })
        {
            using var legacy = JsonDocument.Parse(raw);
            if (NativeTrayView.Read(legacy.RootElement)) throw new InvalidOperationException("Legacy tray must default to grid.");
        }
        foreach (bool list in new[] { true, false })
        {
            var command = panel.Commands[list ? "@layout:tray-list" : "@layout:tray-grid"];
            if (command.Local != "tray-view" || command.Arguments["list"]!.GetValue<bool>() != list)
                throw new InvalidOperationException("Wrong tray view command.");
            var saved = NativeTrayView.Serialize(new() { ["a"] = true }, reordered, new() { ["b"] = true }, list);
            using var restored = JsonDocument.Parse(saved);
            var root = restored.RootElement;
            if (NativeTrayView.Read(root) != list || !root.GetProperty("promoted").GetProperty("a").GetBoolean() ||
                !root.GetProperty("lowerMenu").GetProperty("b").GetBoolean() ||
                !root.GetProperty("order").EnumerateArray().Select(x => x.GetString()).SequenceEqual(reordered))
                throw new InvalidOperationException("View and icon preferences did not round trip together.");
        }
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(output))!);
        File.WriteAllText(output, JsonSerializer.Serialize(new
        {
            allPass = true, nativePreviewCases = cases, invalidTargetsRejected = rejected, roundTrip = true, trayViews = 2, gridFallbacks = 4,
            scope = "Actual native insertion requests compared with the production managed ordering helper; synthetic IDs only, no user preference writes."
        }, new JsonSerializerOptions { WriteIndented = true }));
    }
}
