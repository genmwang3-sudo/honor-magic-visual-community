using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;
using MagicCommunity;

internal static class MusicWidthChecks
{
    internal static void Wire(string input, string output)
    {
        var commands = JsonSerializer.Deserialize<JsonElement>(File.ReadAllText(input)); int count = 0;
        using var music = new NativeToolbarMusic(() => { }, fetch: (_, _) => Task.FromResult(System.Array.Empty<NativeToolbarLyrics.Line>()));
        foreach (var command in commands.EnumerateArray()) {
            if (command.GetProperty("op").GetString() != "popup-command") throw new InvalidDataException("Unexpected native operation");
            var result = command.GetProperty("result");
            if (result.GetProperty("id").GetString() != "music-custom-text" || music.Panel().Commands["music-custom-text"].Local != "music-custom-save") throw new InvalidDataException("Native command bypassed local music save");
            var options = NativeToolbarMusicWidth.ReadOptions(result);
            music.SaveCustom(result.GetProperty("text").GetString()!, result.GetProperty("always").GetBoolean(), options.Limit, options.Auto);
            var saved = music.Panel().Data;
            if (saved["musicTextLimit"]!.GetValue<int>() != options.Limit || saved["musicAutoWidth"]!.GetValue<bool>() != options.Auto) throw new InvalidDataException("Native width packet was not adopted");
            ++count;
        }
        if (count < 8) throw new InvalidDataException("Eight real native stop commands were not covered");
        File.WriteAllText(output, JsonSerializer.Serialize(new { allPass = true, commands = count, realMediaActions = false, realPreferencesWritten = false }));
    }
    internal static void Run(string output)
    {
        Directory.CreateDirectory(output);
        var checks = new Dictionary<string, bool>();
        void Check(string name, bool pass) { checks[name] = pass; if (!pass) throw new InvalidDataException(name); }
        NativeToolbarMusic Music(string? directory = null, Action<string,string>? write = null) => new(() => { }, directory, write,
            (_, _) => Task.FromResult(System.Array.Empty<NativeToolbarLyrics.Line>()));
        JsonObject View() => JsonNode.Parse("""{"toolbar":{"left":[],"center":[{"id":"music","nativeModule":"magic.music"}],"right":[]},"monitors":[{"toolbar":true}]}""")!.AsObject();
        JsonElement Media(string title = "Owned song", bool has = true) => JsonSerializer.SerializeToElement(new { available = true, sessions = has ? new[] {
            new { id = "owned-a", appId = "owned.player", trackId = "owned-track", title, artist = "Owned Artist", status = 4, current = true,
                canPlay = true, canPause = true, canPrevious = false, canNext = true }
        } : [] });
        JsonObject Project(NativeToolbarMusic music, JsonElement source) { var view = View(); music.Project(view, source, false); return view["toolbar"]!["center"]![0]!.AsObject(); }
        bool Throws(Action action) { try { action(); return false; } catch (InvalidDataException) { return true; } }
        string legacy = Path.Combine(output, "legacy"); Directory.CreateDirectory(legacy);
        File.WriteAllText(Path.Combine(legacy, "toolbar-music.json"), """{"Order":[],"Pinned":"","CustomText":"原有文字","Always":true}""");
        using (var music = Music(legacy, File.WriteAllText)) {
            var item = Project(music, Media());
            Check("old-text-and-mode-preserved", item["lyricsText"]!.GetValue<string>() == "原有文字" && music.Panel().Data["musicCustomAlways"]!.GetValue<bool>());
            Check("old-width-keeps-288-DIP-slot", !item["musicWidthConfigured"]!.GetValue<bool>() && !item["musicAutoWidth"]!.GetValue<bool>());
            music.SaveCustom("仅改文本", false);
            Check("old-two-field-save-does-not-opt-in-width", !music.Panel().Data["musicWidthConfigured"]!.GetValue<bool>());
        }
        foreach (string malformed in new[] { "{}", "null", "{\"CustomText\":null}", "{\"TextLimit\":9,\"AutoWidth\":true}", "{\"TextLimit\":null,\"AutoWidth\":true}", "{\"TextLimit\":\"20\"}", "{" }) {
            string dir = Path.Combine(output, "invalid-" + checks.Count); Directory.CreateDirectory(dir); File.WriteAllText(Path.Combine(dir, "toolbar-music.json"), malformed);
            using var music = Music(dir); var data = music.Panel().Data;
            Check("malformed-preferences-safe-" + checks.Count, data["musicTextLimit"]!.GetValue<int>() == 20 && !data["musicAutoWidth"]!.GetValue<bool>());
        }
        foreach (string bad in new[] { "{\"textLimit\":9}", "{\"textLimit\":null}", "{\"textLimit\":\"8\"}", "{\"autoWidth\":1}", "{\"autoWidth\":null}" })
            Check("wire-invalid-options-" + checks.Count, Throws(() => NativeToolbarMusicWidth.ReadOptions(JsonSerializer.Deserialize<JsonElement>(bad))));
        var old = NativeToolbarMusicWidth.ReadOptions(JsonSerializer.Deserialize<JsonElement>("{}"));
        Check("old-command-omits-width", old.Limit is null && old.Auto is null);
        string emoji = "👩🏽‍💻", combined = "e\u0301", flag = "🇨🇳";
        foreach (string element in new[] { "中", "A", combined, emoji, flag, "✈️" }) {
            string text = string.Concat(Enumerable.Repeat(element, 61));
            foreach (int limit in NativeToolbarMusicWidth.Stops) {
                string expected = string.Concat(Enumerable.Repeat(element, limit));
                Check("graphemes-" + checks.Count, NativeToolbarMusicWidth.Display(text, limit) == expected + "…");
                Check("no-spurious-ellipsis-" + checks.Count, NativeToolbarMusicWidth.Display(expected, limit) == expected);
            }
        }
        using (var music = Music()) {
            string sixty = string.Concat(Enumerable.Repeat(emoji, 60)); music.SaveCustom(sixty, true, 60, false);
            Check("60-emoji-input-not-60-UTF16", music.Panel().Data["musicCustomText"]!.GetValue<string>() == sixty);
            Check("61-graphemes-rejected", Throws(() => music.SaveCustom(sixty + "A", true)));
            Check("newline-rejected", Throws(() => music.SaveCustom("a\nb", false)));
            Check("isolated-surrogate-rejected", Throws(() => music.SaveCustom("a\ud83d", false)));
            Check("unbounded-ZWJ-input-rejected", Throws(() => music.SaveCustom("a" + new string('\u0301', 1024), false)));
        }
        string persistent = Path.Combine(output, "preferences"); Directory.CreateDirectory(persistent);
        var scenes = new JsonArray();
        foreach (int limit in NativeToolbarMusicWidth.Stops) foreach (bool auto in new[] { false, true }) {
            using (var music = Music(persistent, File.WriteAllText)) {
                var options = NativeToolbarMusicWidth.ReadOptions(JsonSerializer.SerializeToElement(new { textLimit = limit, autoWidth = auto }));
                music.SaveCustom("保留的自定义文字", false, options.Limit, options.Auto);
                var data = music.Panel().Data;
                Check("save-options-" + limit + auto, data["musicTextLimit"]!.GetValue<int>() == limit && data["musicAutoWidth"]!.GetValue<bool>() == auto);
                foreach (string title in new[] { "短歌", "A short song", string.Concat(Enumerable.Repeat("中文 English " + emoji + " ", 12)) }) {
                    var item = Project(music, Media(title));
                    Check("original-metadata-" + checks.Count, item["lyricsText"]!.GetValue<string>() == NativeToolbarLyrics.Limit(title) && item["nativeTrackId"]!.GetValue<string>() == "owned-track");
                    Check("projection-uses-unicode-limit-" + checks.Count, item["musicDisplayText"]!.GetValue<string>() == NativeToolbarMusicWidth.Display(item["lyricsText"]!.GetValue<string>(), limit));
                    var panel = music.Panel();
                    Check("preview-matches-real-toolbar-" + checks.Count, panel.Data["musicPreviewText"]!.GetValue<string>() == item["musicDisplayText"]!.GetValue<string>());
                    scenes.Add(new JsonObject { ["limit"] = limit, ["auto"] = auto, ["panel"] = panel.Data.DeepClone(), ["item"] = item.DeepClone() });
                }
                music.Change("owned-a"); music.SaveCustom("重开保留", true);
            }
            using (var reopened = Music(persistent)) {
                var data = reopened.Panel().Data;
                Check("pin-and-old-save-keep-width-" + limit + auto, data["musicTextLimit"]!.GetValue<int>() == limit && data["musicAutoWidth"]!.GetValue<bool>() == auto && data["musicCustomText"]!.GetValue<string>() == "重开保留");
            }
        }
        using (var failed = Music(persistent, (_, _) => throw new IOException("Owned write failure"))) {
            string before = failed.Panel().Data.ToJsonString(); bool rejected = false;
            try { failed.SaveCustom("不可采用", false, 8, true); } catch (IOException) { rejected = true; }
            Check("write-failure-does-not-adopt-draft", rejected && before == failed.Panel().Data.ToJsonString());
        }
        using (var music = Music()) {
            music.SaveCustom("无来源回退", false, 12, true); var item = Project(music, Media(has:false));
            Check("no-source-preview-retains-fallback", music.Panel().Data["musicPreviewText"]!.GetValue<string>() == item["musicDisplayText"]!.GetValue<string>() && item["lyricsText"]!.GetValue<string>() == "无来源回退");
            Check("editor-options-have-local-save-route", music.Panel().Commands["music-custom-auto-width"].Local == "music-custom-save" && music.Panel().Commands["music-custom-text-limit"].Local == "music-custom-save");
            File.WriteAllText(Path.Combine(output, "music-width-empty.json"), music.Panel().Data.ToJsonString());
        }
        File.WriteAllText(Path.Combine(output, "music-width-scenes.json"), scenes.ToJsonString());
        File.WriteAllText(Path.Combine(output, "checks.json"), JsonSerializer.Serialize(new { allPass = true, checks = checks.Count, results = checks, realPreferencesChanged = false, realMediaActions = false }, new JsonSerializerOptions { WriteIndented = true }));
    }
}
