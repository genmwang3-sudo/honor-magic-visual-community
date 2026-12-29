using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal static class NativeApplicationAudioPanel
{
    internal static NativeSystemPanel Compose(NativeToolbarMusic music, bool expanded,
        NativeApplicationAudio.Source[] current, NativeApplicationAudioPin pins, JsonElement configuration, JsonElement launches, bool available)
    {
        var panel = music.Panel(); bool shown = music.ShowApplicationAudio;
        panel.Data["musicApplicationAudioExpanded"] = shown && expanded;
        if (!shown) return panel;
        panel.Add("music-application-audio-expand", expanded ? "收起应用音频" : "展开应用音频", command: Local("application-audio-expand"), control: "music-expand", active: expanded);
        var rows = panel.Data["rows"]!.AsArray(); var button = rows.Last()!; rows.Remove(button); rows.Insert(0, button);
        if (expanded) Append(panel, current, pins, configuration, launches, available);
        return panel;
    }
    internal static void Append(NativeSystemPanel panel, NativeApplicationAudio.Source[] current,
        NativeApplicationAudioPin pins, JsonElement configuration, JsonElement launches, bool available)
    {
        var order = new List<NativeApplicationAudio.Identity>();
        if (pins.Card is { } card) order.Add(card);
        order.AddRange(pins.Dock.Select(x => x.App)); order.AddRange(current.Select(x => x.App));
        var apps = order.DistinctBy(x => x.Key).Take(NativeApplicationAudio.MaximumApplications).ToArray();
        var rows = panel.Data["rows"]!.AsArray(); int before = rows.Count;
        // Standard media's empty state remains its own status, even when audio
        // applications are added. App audio never masquerades as SMTC metadata.
        foreach (var stored in apps) {
            if (rows.Count + 2 > 192) break;
            var source = current.FirstOrDefault(x => x.App.Key == stored.Key);
            var app = source?.App ?? stored;
            string id = "music-source:application-audio:" + app.Key;
            panel.Add(id, app.Name, source?.Detail ?? "应用音频 · 未检测到音频会话", Local("application-audio-open", new { key = app.Key }), "music-app-source");
            rows.Last()!["title"] = app.Name;
            rows.Last()!["audioActive"] = source?.Active ?? false;
            var link = pins.Dock.FirstOrDefault(x => x.App.Key == app.Key);
            bool dock = link is not null && NativeApplicationAudioDock.Current(configuration, launches, link);
            panel.Add("music-pin:application-audio:" + app.Key, "选择固定到底部应用栏或音乐卡片", command: Local("application-audio-targets", new { key = app.Key }), control: "music-pin", active: pins.Card?.Key == app.Key || dock);
        }
        if (!available && rows.Count + 1 <= 192) {
            panel.Add("application-audio-retry", "应用音频状态暂不可用", "点击重试；标准媒体来源仍可使用", Local("application-audio-retry"), "music-app-source");
            rows.Last()!["title"] = "应用音频状态暂不可用";
        }
        var added = rows.Skip(before).ToArray();
        foreach (var row in added) rows.Remove(row);
        var editor = rows.FirstOrDefault(row => row?["id"]?.GetValue<string>() == "music-custom-text");
        int insert = editor is null ? rows.Count : rows.IndexOf(editor);
        foreach (var row in added) rows.Insert(insert++, row);
        panel.Data["applicationAudioCount"] = current.Length;
    }
    internal static NativeSystemPanel Targets(NativeApplicationAudio.Identity app, NativeApplicationAudioPin pins,
        JsonElement configuration, JsonElement launches)
    {
        if (!NativeApplicationAudio.Valid(app)) throw new InvalidDataException("应用身份无效。");
        var panel = new NativeSystemPanel(); panel.Data["title"] = "应用音频";
        panel.Data["nativeApplicationAudioTargets"] = true; panel.Data["applicationAudioKey"] = app.Key;
        panel.Add("audio-application", app.Name, "只显示应用音频活动；如有标准媒体会话，优先显示真实曲目与控制", control: "label");
        panel.Add("audio-card", "固定到音乐卡片", "仅影响音乐卡片，不改变顶栏或底部应用栏", Local("application-audio-card", new { key = app.Key }), "toggle", pins.Card?.Key == app.Key);
        var link = pins.Dock.FirstOrDefault(x => x.App.Key == app.Key);
        bool active = link is not null && NativeApplicationAudioDock.Current(configuration, launches, link);
        string detail = link is { Owned: false } ? "取消时仅解除音频关联，保留原图标、位置和固定" : link is { Owned: true } ? "取消时移除本功能新建的底部应用栏图标" : "取消时保留原图标，移除本功能新建图标";
        panel.Add("audio-dock", "固定到 Dock（底部应用栏）", detail, Local("application-audio-dock", new { key = app.Key }), "toggle", active);
        if (link is not null && !active) panel.Add("audio-stale", "清除已失效的 Dock 音频关联", "不会删除目标已改变的 Dock 项", Local("application-audio-unlink", new { key = app.Key }));
        panel.Add("audio-back", "返回播放来源", command: Local("application-audio-back"));
        return panel;
    }
    internal static bool Toggle(JsonElement result)
    {
        if (result.ValueKind != JsonValueKind.Object || !result.TryGetProperty("value", out var value)) throw new InvalidDataException("缺少固定状态。");
        if (value.ValueKind is JsonValueKind.True or JsonValueKind.False) return value.GetBoolean();
        if (value.ValueKind == JsonValueKind.Number && value.TryGetDouble(out double number) && number is 0 or 1) return number == 1;
        throw new InvalidDataException("固定状态必须为 0 或 1。");
    }
}
