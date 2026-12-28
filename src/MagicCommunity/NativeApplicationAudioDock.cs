using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace MagicCommunity;

// Pure configuration planning. Callers use the existing configuration revision
// gate; discovery and rendering never invoke this planner or persist a pin.
internal static class NativeApplicationAudioDock
{
    internal sealed record Plan(JsonObject Configuration, NativeApplicationAudioPin.DockLink Link, bool Changed);
    private static IEnumerable<(string Section, JsonElement Row)> Rows(JsonElement configuration)
    {
        if (configuration.ValueKind != JsonValueKind.Object || !configuration.TryGetProperty("dock", out var dock) || !dock.TryGetProperty("sections", out var sections)) yield break;
        foreach (string section in new[] { "left", "center", "right" })
            if (sections.TryGetProperty(section, out var values) && values.ValueKind == JsonValueKind.Array)
                foreach (var row in values.EnumerateArray().Take(256)) if(row.ValueKind==JsonValueKind.Object) yield return (section, row);
    }
    private static JsonElement Resolved(JsonElement row, JsonElement launches)
    {
        string id = NativeApplicationAudio.Text(row, "id");
        JsonElement match = default;
        if (launches.ValueKind == JsonValueKind.Object && launches.TryGetProperty("items", out var items) && items.ValueKind == JsonValueKind.Array)
            match = items.EnumerateArray().Take(512).FirstOrDefault(x => NativeApplicationAudio.Text(x, "id") == id);
        var copy = JsonNode.Parse(row.GetRawText())!.AsObject();
        if (NativeApplicationAudio.PathKey(copy["target"]?.GetValue<string>()).Length == 0 && NativeApplicationAudio.PathKey(NativeApplicationAudio.Text(match, "target")).Length > 0) {
            copy["target"] = NativeApplicationAudio.Text(match, "target");
            if (string.IsNullOrEmpty(copy["aumid"]?.GetValue<string>())) copy["aumid"] = NativeApplicationAudio.Text(match, "aumid");
        }
        return JsonSerializer.SerializeToElement(copy);
    }
    internal static bool Current(JsonElement configuration, JsonElement launches, NativeApplicationAudioPin.DockLink link)
        => NativeApplicationAudioPin.Valid(link) && Rows(configuration).Any(x => NativeApplicationAudio.Text(x.Row, "id") == link.RowId && NativeApplicationAudio.Flag(x.Row, "pinned") && NativeApplicationAudio.Matches(Resolved(x.Row, launches), link.App));
    internal static Plan Pin(JsonElement configuration, JsonElement launches, NativeApplicationAudio.Identity app, NativeApplicationAudioPin.DockLink? previous = null)
    {
        if (!NativeApplicationAudio.Valid(app)) throw new InvalidDataException("应用身份无效。");
        var copy = JsonNode.Parse(configuration.GetRawText())!.AsObject();
        var rows = Rows(configuration).ToArray();
        if (previous is not null && previous.App.Key == app.Key && Current(configuration, launches, previous)) return new(copy, previous with { App = app }, false);
        var existing = rows.Where(x => NativeApplicationAudio.Flag(x.Row, "pinned") && NativeApplicationAudio.Matches(Resolved(x.Row, launches), app)).ToArray();
        if (existing.Length > 1) throw new InvalidOperationException("这个应用已有多个 Dock 固定项，请先保留需要关联的一项。");
        if (existing.Length == 1) return new(copy, new(app, NativeApplicationAudio.Text(existing[0].Row, "id"), false), false);
        if (rows.Any(x => NativeApplicationAudio.Text(x.Row, "id") == NativeApplicationAudio.DockId(app))) throw new InvalidOperationException("原音频 Dock 项的目标已改变，请先处理该项后重新固定。");
        if (rows.Length >= 256) throw new InvalidOperationException("Dock 项目数量已达到上限。");
        var center = copy["dock"]?["sections"]?["center"] as JsonArray ?? throw new InvalidDataException("Dock 配置不存在。");
        center.Add(NativeApplicationAudio.DockApplication(app));
        return new(copy, new(app, NativeApplicationAudio.DockId(app), true), true);
    }
    internal static (JsonObject Configuration, bool Changed) Unpin(JsonElement configuration, JsonElement launches, NativeApplicationAudioPin.DockLink link)
    {
        if (!NativeApplicationAudioPin.Valid(link)) throw new InvalidDataException("音频关联记录无效。");
        var copy = JsonNode.Parse(configuration.GetRawText())!.AsObject();
        if (!link.Owned || !Current(configuration, launches, link)) return (copy, false);
        foreach (string section in new[] { "left", "center", "right" }) {
            var rows = copy["dock"]?["sections"]?[section] as JsonArray;
            if (rows is null) continue;
            for (int i = rows.Count - 1; i >= 0; --i) if (rows[i]?["id"]?.GetValue<string>() == link.RowId) rows.RemoveAt(i);
        }
        return (copy, true);
    }
    internal static void Project(JsonObject view, JsonElement configuration, JsonElement launches,
        IEnumerable<NativeApplicationAudioPin.DockLink> links, IReadOnlyList<NativeApplicationAudio.Source> sources)
    {
        foreach (var link in links.Take(NativeApplicationAudioPin.MaximumDockLinks)) {
            if (!Current(configuration, launches, link)) continue;
            var source = sources.FirstOrDefault(x => x.App.Key == link.App.Key);
            foreach (string section in new[] { "left", "center", "right" })
                foreach (var node in view["dock"]?[section]?.AsArray() ?? []) {
                    if (node is not JsonObject row || row["id"]?.GetValue<string>() != link.RowId) continue;
                    // Preserve real SMTC track, cover and capabilities. This
                    // separate flag is a WASAPI activity mark, never play/pause.
                    bool standard = row["dockMedia"] is JsonObject;
                    row["applicationAudioLinked"] = true;
                    row["applicationAudioActive"] = !standard && (source?.Active ?? false);
                    row["applicationAudioOutputs"] = source?.Outputs ?? 0;
                    row["applicationAudioAvailable"] = source is not null;
                    string label = row["label"]?.GetValue<string>() ?? link.App.Name;
                    row["tooltip"] = label + "\n" + (source?.Detail ?? "应用音频 · 未检测到音频会话");
                }
        }
    }
}
