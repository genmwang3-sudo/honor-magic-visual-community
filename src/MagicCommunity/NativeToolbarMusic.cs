using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

// Session IDs address controls; application IDs only restore a preference after
// a player restarts. Never merge multiple sessions from the same application.
internal sealed class NativeToolbarMusic : IDisposable
{
    private sealed record Preferences(string[] Order, string Pinned, string CustomText = "", bool Always = false, int? TextLimit = null, bool AutoWidth = false, bool? ShowApplicationAudio = null);
    private readonly object gate = new();
    private readonly string? path;
    private readonly Action<string, string>? write;
    private readonly Action changed;
    private readonly NativeToolbarLyrics lookup;
    private readonly Dictionary<string, NativeToolbarLyrics> lyrics = new(StringComparer.Ordinal);
    private List<string> order = [];
    private string[] savedOrder = [];
    private string pinned = "", pinnedApp = "", customText = "";
    private bool customAlways, autoWidth, widthConfigured, showApplicationAudio;
    private int textLimit = NativeToolbarMusicWidth.DefaultLimit;
    private JsonElement[] sources = [];
    private bool disposed, mediaAvailable;

    internal NativeToolbarMusic(Action changed, string? directory = null, Action<string, string>? write = null,
        Func<NativeToolbarLyrics.Track, CancellationToken, Task<NativeToolbarLyrics.Line[]>>? fetch = null)
    {
        this.changed = changed; this.write = write; lookup = new(() => { }, fetch: fetch);
        Fetch = fetch ?? lookup.Fetch;
        if (directory is null) return;
        path = Path.Combine(directory, "toolbar-music.json");
        try {
            // 32 bounded application IDs plus a pin, including JSON Unicode escaping.
            if (File.Exists(path) && new FileInfo(path).Length <= 131072 && (File.GetAttributes(path) & FileAttributes.ReparsePoint) == 0) {
                var stored = JsonSerializer.Deserialize<Preferences>(File.ReadAllText(path));
                savedOrder = (stored?.Order ?? []).Where(ValidApp).Distinct(StringComparer.Ordinal).Take(32).ToArray();
                pinnedApp = ValidApp(stored?.Pinned) ? stored!.Pinned : "";
                customText = ValidCustom(stored?.CustomText) ? stored!.CustomText.Trim() : "";
                customAlways = stored?.Always ?? false;
                showApplicationAudio = stored?.ShowApplicationAudio == true;
                if (stored?.TextLimit is int limit && NativeToolbarMusicWidth.ValidLimit(limit)) {
                    textLimit = limit; autoWidth = stored.AutoWidth; widthConfigured = true;
                }
            }
        } catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) { }
    }
    private readonly Func<NativeToolbarLyrics.Track, CancellationToken, Task<NativeToolbarLyrics.Line[]>> Fetch;
    private static bool ValidApp(string? id) => id is { Length: > 0 and <= 512 } && !id.Any(char.IsControl);
    private static bool ValidCustom(string? text) => NativeToolbarMusicWidth.ValidCustom(text);
    internal void SaveCustom(string text, bool always, int? limit = null, bool? auto = null)
    {
        if (!ValidCustom(text)) throw new InvalidDataException("顶栏文字最多 60 个字符，请使用单行文字。");
        if (limit is int requested && !NativeToolbarMusicWidth.ValidLimit(requested)) throw new InvalidDataException("请选择有效的文字上限档位。");
        text = text.Trim();
        lock (gate) {
            if (disposed) return;
            int nextLimit = limit ?? textLimit; bool nextAuto = auto ?? autoWidth;
            bool configured = widthConfigured || limit.HasValue || auto.HasValue;
            if (path is not null && write is not null)
                write(path, JsonSerializer.Serialize(new Preferences(savedOrder, pinnedApp, text, always, configured ? nextLimit : null, nextAuto, showApplicationAudio)));
            customText = text; customAlways = always;
            textLimit = nextLimit; autoWidth = nextAuto; widthConfigured = configured;
        }
    }
    internal bool ShowApplicationAudio { get { lock (gate) return showApplicationAudio; } }
    internal void SaveApplicationAudio(bool enabled)
    {
        lock (gate) {
            if (disposed) return;
            if (path is not null && write is not null)
                write(path, JsonSerializer.Serialize(new Preferences(savedOrder, pinnedApp, customText, customAlways, widthConfigured ? textLimit : null, autoWidth, enabled)));
            showApplicationAudio = enabled;
        }
    }
    internal JsonElement[] Sources { get { lock (gate) return sources.ToArray(); } }
    internal string Pinned { get { lock (gate) return pinned; } }

    private JsonElement Selected(JsonElement[] rows)
    {
        var explicitPin=rows.FirstOrDefault(r=>Text(r,"id")==pinned);
        if(explicitPin.ValueKind!=JsonValueKind.Object&&pinnedApp.Length>0)
            explicitPin=rows.FirstOrDefault(r=>Text(r,"appId")==pinnedApp);
        if(explicitPin.ValueKind==JsonValueKind.Object)return explicitPin;
        var playing=rows.Where(r=>Number(r,"status")==4).OrderByDescending(r=>Flag(r,"current")).FirstOrDefault();
        return playing.ValueKind==JsonValueKind.Object?playing:rows.FirstOrDefault();
    }
    // Re-evaluate the offered source against the fresh backend snapshot before
    // a control action. Display order is a preference, not an implicit pin.
    internal JsonElement ResolveCardSource(JsonElement media)
    {
        lock(gate){
            if(!Flag(media,"available"))return default;
            var rows=Array(media,"sessions").Where(r=>Text(r,"id").Length>0).DistinctBy(r=>Text(r,"id")).Take(32)
                .OrderBy(r=>{int at=order.IndexOf(Text(r,"id"));return at<0?int.MaxValue:at;}).ToArray();
            return Selected(rows);
        }
    }

    internal void Observe(JsonElement media, bool toolbarVisible, bool panelVisible, JsonObject? applicationNames=null)
    {
        lock (gate) {
            if (disposed) return;
            mediaAvailable = Flag(media, "available");
            var available = Array(media, "sessions").Where(r => Text(r, "id").Length > 0)
                .DistinctBy(r => Text(r, "id")).Take(32).Select(row=>NamedSource(row,applicationNames)).ToArray();
            if (!available.Any(r => Number(r, "status") == 4)) {
                var fallback = NativeDesktopMediaFallback.TryDetect();
                if (fallback is not null) {
                    string stem = Path.GetFileNameWithoutExtension(fallback.ExeName);
                    if (!available.Any(r => Text(r, "appId").Contains(stem, StringComparison.OrdinalIgnoreCase))) {
                        var synthetic = JsonSerializer.SerializeToElement(new {
                            id = "desktop-fallback:" + fallback.ExeName,
                            appId = fallback.ExeName,
                            applicationName = fallback.AppName,
                            title = fallback.Title,
                            artist = fallback.Artist,
                            status = 4,
                            current = true,
                            trackId = fallback.Title + "|" + fallback.Artist,
                            canPlay = false,
                            canPause = false,
                            canPrevious = false,
                            canNext = false
                        });
                        available = [.. available, synthetic];
                        mediaAvailable = true;
                    }
                }
            }
            var ids = available.Select(r => Text(r, "id")).ToHashSet(StringComparer.Ordinal);
            order.RemoveAll(id => !ids.Contains(id));
            int Rank(JsonElement row) { int i = System.Array.IndexOf(savedOrder, Text(row, "appId")); return i < 0 ? int.MaxValue : i; }
            foreach (var row in available.OrderBy(Rank).ThenByDescending(r => Flag(r, "current")).ThenByDescending(r => Number(r, "status") == 4)) {
                string id = Text(row, "id"); if (!order.Contains(id)) order.Add(id);
            }
            if (!ids.Contains(pinned)) pinned = "";
            if (pinned.Length == 0 && pinnedApp.Length > 0)
                pinned = order.FirstOrDefault(id => available.Any(r => Text(r, "id") == id && Text(r, "appId") == pinnedApp)) ?? "";
            if (pinned.Length > 0) { order.Remove(pinned); order.Insert(0, pinned); }
            sources = order.Select(id => available.Single(r => Text(r, "id") == id)).ToArray();
            string selected=Text(Selected(sources),"id");
            var wanted = sources.Where(r => Number(r, "status") == 4 && (panelVisible || toolbarVisible && Text(r,"id")==selected))
                .Select(r => Text(r, "id")).ToHashSet(StringComparer.Ordinal);
            foreach (string id in lyrics.Keys.Where(id => !wanted.Contains(id)).ToArray()) { lyrics[id].Dispose(); lyrics.Remove(id); }
            foreach (var row in sources.Where(r => wanted.Contains(Text(r, "id")))) {
                string id = Text(row, "id");
                if (!lyrics.TryGetValue(id, out var engine)) lyrics[id] = engine = new(changed, fetch: Fetch);
                // One shared, bounded network gate in lookup.Fetch; no fan-out of
                // HTTP requests. Each visible player ticks only at lyric boundaries.
                engine.Observe(true, JsonSerializer.SerializeToElement(new { available = true, sessions = new[] { row } }));
            }
        }
    }
    internal void Project(JsonObject view, JsonElement media, bool panelVisible, bool cardDemand = false)
    {
        var targets = new[] { "left", "center", "right" }.SelectMany(s => view["toolbar"]?[s]?.AsArray() ?? [])
            .Where(r => r?["nativeModule"]?.GetValue<string>() == "magic.music").ToArray();
        bool shown = targets.Length > 0 && view["monitors"]?.AsArray().Any(m => m?["toolbar"]?.GetValue<bool>() == true) == true;
        Observe(media, shown || cardDemand, panelVisible, view["mediaApplicationNames"] as JsonObject);
        lock (gate) foreach (var item in targets) {
            var source = Selected(sources); bool has = source.ValueKind == JsonValueKind.Object;
            item!["hasPlayer"] = has; item["playing"] = has && Number(source, "status") == 4;
            item["nativeSessionId"] = Text(source, "id"); item["nativeTrackId"] = Text(source, "trackId");
            item["label"] = has ? Title(source) : "暂无播放源"; item["artist"] = Text(source, "artist");
            bool custom = customText.Length > 0 && (customAlways || !has);
            item["lyricsText"] = custom ? customText : has ? Display(source) : "暂无播放源";
            item["customTextActive"] = custom;
            item["musicDisplayText"] = NativeToolbarMusicWidth.Display(item["lyricsText"]!.GetValue<string>(), textLimit);
            item["musicTextLimit"] = textLimit; item["musicAutoWidth"] = autoWidth; item["musicWidthConfigured"] = widthConfigured;
            item["sourceCount"] = sources.Length;
            string status = lyrics.TryGetValue(Text(source,"id"),out var engine) ? engine.Status : "idle";
            item["lyricsStatus"] = status;
            string lookupHint = status switch { "loading"=>"正在查找同步歌词", "missing"=>"暂无匹配的同步歌词", "error"=>"歌词源暂时不可用", _=>"" };
            item["tooltip"] = custom ? customText : string.Join(" · ",new[]{has?Title(source):"暂无播放源",Text(source,"artist"),lookupHint,"点击查看所有播放源"}.Where(x=>x.Length>0));
            foreach (string capability in new[] { "canPlay", "canPause", "canPrevious", "canNext" }) item[capability] = Flag(source, capability);
        }
    }
    internal (JsonElement Provider, string Lyrics) CardState()
    {
        lock(gate) {
            var source=Selected(sources);bool has=source.ValueKind==JsonValueKind.Object;
            string line=has&&Number(source,"status")==4&&lyrics.TryGetValue(Text(source,"id"),out var engine)?engine.Text:"";
            return (JsonSerializer.SerializeToElement(new{available=mediaAvailable,sessions=has?new[]{source}:System.Array.Empty<JsonElement>()}),line);
        }
    }
    private static string Title(JsonElement row) => Text(row, "title").Length > 0 ? NativeToolbarLyrics.Limit(Text(row, "title")) : "未提供标题";
    private string Display(JsonElement row) => Number(row, "status") == 4 && lyrics.TryGetValue(Text(row, "id"), out var engine) && engine.Text.Length > 0 ? engine.Text : Title(row);
    private static JsonElement NamedSource(JsonElement source,JsonObject? names)
    {
        string name="媒体应用",id=Text(source,"id");
        if(names?[id] is JsonObject offered&&offered["appId"] is JsonValue app&&app.TryGetValue<string>(out var identity)&&
           identity==Text(source,"appId")&&offered["name"] is JsonValue label&&label.TryGetValue<string>(out var text)&&
           !string.IsNullOrWhiteSpace(text)&&text.Length<=512&&!text.Any(char.IsControl))name=text;
        var row=JsonNode.Parse(source.GetRawText())!.AsObject();row["applicationName"]=name;
        return JsonSerializer.SerializeToElement(row);
    }
    internal NativeSystemPanel Panel()
    {
        lock (gate) {
            var panel = new NativeSystemPanel(); panel.Data["title"] = "音乐"; panel.Data["nativeMusicView"] = true;
            panel.Data["musicCustomText"] = customText;
            panel.Data["musicCustomAlways"] = customAlways;
            panel.Data["musicShowApplicationAudio"] = showApplicationAudio;
            panel.Data["musicTextLimit"] = textLimit; panel.Data["musicAutoWidth"] = autoWidth; panel.Data["musicWidthConfigured"] = widthConfigured;
            var selected = Selected(sources); bool has = selected.ValueKind == JsonValueKind.Object;
            string preview = customText.Length > 0 && (customAlways || !has) ? customText : has ? Display(selected) : "暂无播放源";
            panel.Data["musicPreviewText"] = NativeToolbarMusicWidth.Display(preview, textLimit);
            int[] parts = System.Globalization.StringInfo.ParseCombiningCharacters(preview);
            panel.Data["musicPreviewParts"] = new JsonArray(parts.Take(61).Select((start, i) => (JsonNode?)JsonValue.Create(preview[start..(i + 1 < parts.Length ? parts[i + 1] : preview.Length)])).ToArray());
            panel.Add("music-edit", "编辑顶栏文本", command: Local("music-custom-save"), control: "music-edit");
            foreach (var source in sources) {
                string id = Text(source, "id"), trackId = Text(source, "trackId"); bool playing = Number(source, "status") == 4;
                string app = Text(source, "applicationName", "媒体应用"), artist = Text(source, "artist");
                panel.Add("music-source:" + id, Display(source), artist.Length > 0 ? artist + " · " + app : app,
                    Local("music-source", new { nativeSessionId = id }), "music-source", active: id == pinned);
                panel.Data["rows"]!.AsArray().Last()!["title"] = Title(source);
                void Button(string name, string label, string capability, string action) => panel.Add("music-" + name + ":" + id, label,
                    command: Flag(source, capability) ? Backend("media-action", new { sessionId = id, trackId, action }) : null, control: "music-" + name);
                Button("play", playing ? "暂停" : "播放", playing ? "canPause" : "canPlay", playing ? "pause" : "play");
                panel.Data["rows"]!.AsArray().Last()!["playing"] = playing;
                Button("previous", "上一曲", "canPrevious", "previous"); Button("next", "下一曲", "canNext", "next");
                panel.Add("music-pin:" + id, id == pinned ? "取消固定" : "固定到顶栏", command: Local("music-pin", new { sessionId = id }), control: "music-pin", active: id == pinned);
            }
            if (sources.Length == 0) panel.Add("music-empty", "暂无播放源", "打开音乐或视频应用后，会在这里显示");
            panel.Add("music-custom-text", "顶栏自定义文本", command: Local("music-custom-save"), control: "text");
            panel.Add("music-custom-fallback", "仅无播放源时生效", command: Local("music-custom-save"), control: "music-setting");
            panel.Add("music-custom-always", "始终生效", command: Local("music-custom-save"), control: "music-setting");
            panel.Add("music-custom-auto-width", "根据实际文本调整宽度", command: Local("music-custom-save"), control: "toggle", value: autoWidth ? 1 : 0);
            panel.Add("music-custom-text-limit", "文字上限", command: Local("music-custom-save"), control: "range", value: System.Array.IndexOf(NativeToolbarMusicWidth.Stops, textLimit) / 7.0);
            panel.Add("music-custom-preview", "预览", control: "music-preview");
            panel.Add("music-show-application-audio", "显示应用音频", "仅改变来源列表，不取消已有固定", Local("application-audio-visible"), "toggle", active: showApplicationAudio);
            return panel;
        }
    }
    internal void Change(string id, string? destination = null)
    {
        lock (gate) {
            if (!order.Contains(id)) throw new InvalidOperationException("播放源已关闭，请重新选择。");
            var next = order.ToList(); string nextPin = pinned, nextApp = pinnedApp;
            if (destination is null) {
                nextPin = id == pinned ? "" : id;
                nextApp = nextPin.Length > 0 ? Text(sources.Single(r => Text(r, "id") == id), "appId") : "";
                if (nextPin.Length > 0) { next.Remove(id); next.Insert(0, id); }
            } else {
                if (!order.Contains(destination)) throw new InvalidOperationException("排序目标已变化，请重试。");
                if (id == pinned || id == destination) return;
                int index = next.IndexOf(destination); next.Remove(id);
                next.Insert(Math.Clamp(index, pinned.Length > 0 ? 1 : 0, next.Count), id);
            }
            var apps = next.Select(key => Text(sources.Single(r => Text(r, "id") == key), "appId")).Where(ValidApp).Distinct(StringComparer.Ordinal).ToArray();
            if (path is not null && write is not null) write(path, JsonSerializer.Serialize(new Preferences(apps, nextApp, customText, customAlways, widthConfigured ? textLimit : null, autoWidth, showApplicationAudio)));
            order = next; pinned = nextPin; pinnedApp = nextApp; savedOrder = apps;
            sources = order.Select(key => sources.Single(r => Text(r, "id") == key)).ToArray();
        }
    }
    public void Dispose() { lock (gate) { disposed = true; foreach (var value in lyrics.Values) value.Dispose(); lyrics.Clear(); lookup.Dispose(); } }
}
