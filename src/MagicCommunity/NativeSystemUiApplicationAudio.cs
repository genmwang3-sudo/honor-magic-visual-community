using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private readonly NativeApplicationAudioObserver applicationAudio;
    private readonly NativeApplicationAudioPin applicationAudioPins;
    private readonly object applicationAudioGate = new();
    private NativeApplicationAudio.Name[] applicationAudioNames = [];
    private readonly Dictionary<string, string> applicationAudioNameCache = new(StringComparer.Ordinal);
    private NativeApplicationAudio.Source[] applicationAudioSources = [];
    private long applicationAudioRevision = -1, applicationAudioNamesRevision, applicationAudioBuiltNames = -1;
    private readonly NativeApplicationAudioDisclosure applicationAudioDisclosure = new();
    private volatile bool applicationAudioDockVisible;
    private readonly NativeApplicationAudioDemand applicationAudioDemand;
    private readonly NativeMusicCardProjection applicationAudioCardProjection = new();
    private Task? applicationAudioNameWork;
    private DateTimeOffset applicationAudioNamesAt;

    private NativeApplicationAudio.Source[] ApplicationAudioSources()
    {
        var observed = applicationAudio.Snapshot;
        lock (applicationAudioGate) {
            if (applicationAudioRevision != observed.Revision || applicationAudioBuiltNames != applicationAudioNamesRevision) {
                string Resolve(string exe, string aumid, string display, bool packaged) {
                    string key = NativeApplicationAudio.PathKey(exe) + "\n" + aumid + "\n" + packaged;
                    if (applicationAudioNameCache.TryGetValue(key, out var found)) return found;
                    if (applicationAudioNameCache.Count >= 128) applicationAudioNameCache.Clear();
                    return applicationAudioNameCache[key] = NativeApplicationAudio.Friendly(exe, aumid, display, applicationAudioNames,
                        path => ApplicationName(path, "", false), packaged);
                }
                applicationAudioSources = NativeApplicationAudio.Read(observed.State, resolveName: Resolve);
                applicationAudioRevision = observed.Revision; applicationAudioBuiltNames = applicationAudioNamesRevision;
            }
            return applicationAudioSources;
        }
    }
    private Task WarmApplicationAudioNames()
    {
        lock (applicationAudioGate) {
            if (applicationAudioNameWork is { IsCompleted: false }) return applicationAudioNameWork;
            if (DateTimeOffset.UtcNow - applicationAudioNamesAt < TimeSpan.FromMinutes(5)) return Task.CompletedTask;
            applicationAudioNamesAt = DateTimeOffset.UtcNow;
            applicationAudioNameWork = Task.Run(async () => {
                try {
                    WindowsStartCatalog? cached; lock (appScanGate) cached = startCatalog;
                    var catalog = cached ?? await WindowsStartCatalog.ReadApplications(stop.Token);
                    var apps = catalog.All.Concat(catalog.SearchOnly).Concat(catalog.ProgramFolders.SelectMany(x => x.Children ?? []));
                    var names = apps.Where(x => x.Available).Select(x => {
                        string exe = NativeApplicationAudio.PathKey(x.ResolvedExecutable).Length > 0 ? x.ResolvedExecutable : x.Target;
                        return new NativeApplicationAudio.Name(exe, x.Aumid, x.Name);
                    }).Where(x => (NativeApplicationAudio.PathKey(x.Executable).Length > 0 || !string.IsNullOrWhiteSpace(x.Aumid)) &&
                        !ApplicationIconIdentity.DedicatedBrowserApp(x.Executable, x.Aumid)).Distinct().Take(4096).ToArray();
                    lock (applicationAudioGate) { applicationAudioNames = names; applicationAudioNameCache.Clear(); ++applicationAudioNamesRevision; }
                    if (!stop.IsCancellationRequested) QueueExtensionProjection();
                } catch (Exception error) when (error is not OutOfMemoryException) {
                    if (!stop.IsCancellationRequested) log("application_audio_names_unavailable", new { type = error.GetType().Name });
                }
            });
            return applicationAudioNameWork;
        }
    }
    private bool ApplicationAudioWanted()
    {
        if (Volatile.Read(ref closing) != 0 || stop.IsCancellationRequested) return false;
        if (applicationAudioDisclosure.Wanted(music.ShowApplicationAudio) || mediaCardWanted && applicationAudioPins.Card is not null) return true;
        if (!applicationAudioDockVisible) return false;
        var state = presentation.State;
        return applicationAudioPins.Dock.Any(link => NativeApplicationAudioDock.Current(state.Configuration, state.Providers.GetValueOrDefault("launches"), link));
    }
    private void QueueApplicationAudioDemand() => _ = applicationAudioDemand.Set(ApplicationAudioWanted());
    private Task BeginApplicationAudioPanel(bool wanted, long generation)
    {
        applicationAudioDisclosure.Open(wanted ? generation : 0);
        QueueApplicationAudioDemand();
        return Task.CompletedTask;
    }
    private void EndApplicationAudioPanel(long generation)
    {
        if (applicationAudioDisclosure.Close(generation)) QueueApplicationAudioDemand();
    }
    private async Task ObserveApplicationAudio(JsonObject view, bool projectionOnly, CancellationToken cancellation)
    {
        applicationAudioDockVisible = view["monitors"]?.AsArray().Any(m => m?["dock"]?.GetValue<bool>() == true) == true;
        QueueApplicationAudioDemand();
        if (!projectionOnly && presentation.ChangedTopics.Contains("application-audio")) await applicationAudio.Refresh(cancellation);
        var state = presentation.State;
        NativeApplicationAudioDock.Project(view, state.Configuration, state.Providers.GetValueOrDefault("launches"), applicationAudioPins.Dock, ApplicationAudioSources());
    }
    private NativeSystemPanel MusicSourcesPanel()
    {
        var state = presentation.State;
        bool expanded = applicationAudioDisclosure.Wanted(music.ShowApplicationAudio);
        return NativeApplicationAudioPanel.Compose(music, expanded, expanded ? ApplicationAudioSources() : [], applicationAudioPins,
            state.Configuration, state.Providers.GetValueOrDefault("launches"), Flag(applicationAudio.State, "available"));
    }
    private NativeApplicationAudio.Identity? FindApplicationAudio(string key)
    {
        var current = ApplicationAudioSources().FirstOrDefault(x => x.App.Key == key)?.App;
        current ??= applicationAudioPins.Card is { } card && card.Key == key ? card : null;
        current ??= applicationAudioPins.Dock.FirstOrDefault(x => x.App.Key == key)?.App;
        return NativeApplicationAudio.Valid(current) ? current : null;
    }
    private NativeApplicationAudio.Identity RequireApplicationAudio(string key) => FindApplicationAudio(key) ?? throw new InvalidOperationException("应用音频会话已结束，请重新打开来源列表。");
    private JsonObject ApplicationAudioCard(JsonObject standard, JsonElement provider)
    {
        var app = applicationAudioPins.Card;
        if (app is null) { applicationAudioCardProjection.Reset(); return standard; }
        var state = presentation.State;
        var media = NativeSystemPresentation.ApplicationMedia(provider, state.Snapshot, app.Executable, app.Aumid, app.PackageFamily.Length > 0);
        if (media.ValueKind == JsonValueKind.Object) { var result=applicationAudioCardProjection.Project(
            JsonSerializer.SerializeToElement(new { available = true, sessions = new[] { media } }), "", Environment.TickCount64, DateTimeOffset.UtcNow.ToUnixTimeMilliseconds());result["applicationName"]=ApplicationAudioSources().FirstOrDefault(x=>x.App.Key==app.Key)?.App.Name??app.Name;result["applicationAudioPin"]="application-audio:"+app.Key;return result;}
        applicationAudioCardProjection.Reset();
        return NativeApplicationAudio.Card(app, ApplicationAudioSources().FirstOrDefault(x => x.App.Key == app.Key));
    }
    private async Task PublishApplicationAudioPanel(string token, string? key = null)
    {
        NativeSystemPanel panel;
        if (key is null) panel = MusicSourcesPanel();
        else {
            var state = presentation.State;
            panel = FindApplicationAudio(key) is { } app ? NativeApplicationAudioPanel.Targets(app, applicationAudioPins, state.Configuration, state.Providers.GetValueOrDefault("launches")) : MusicSourcesPanel();
        }
        panel.Data["hostPid"] = Environment.ProcessId;
        lock (currentGate) { if (currentToken != token) return; currentPanel = panel; }
        await popups.Update(JsonSerializer.SerializeToElement(new { token, data = panel.Data }), stop.Token);
    }
    private async Task ApplyApplicationAudioPin(Command action, JsonElement result, NativeApplicationAudio.Identity app)
    {
        await configurationGate.WaitAsync(stop.Token);
        try {
            await NativeApplicationAudioActions.Apply(action, result, app, applicationAudioPins, async () => {
                var read = await backend.Request("configuration-read", new { }, stop.Token);
                var launches = await backend.Request("configuration-launch-targets", new { }, stop.Token);
                return (read.GetProperty("configuration"), launches);
            }, SaveConfiguration);
        } finally { configurationGate.Release(); }
    }
    private async Task<bool> ApplicationAudioCommand(Command action, JsonElement result, string token)
    {
        if (!action.Local.StartsWith("application-audio-", StringComparison.Ordinal)) return false;
        var args = JsonSerializer.SerializeToElement(action.Arguments);
        if (action.Local is "application-audio-visible" or "application-audio-expand") {
            long generation;
            lock (currentGate) {
                if (currentToken != token || currentPanel?.Data["nativeMusicView"]?.GetValue<bool>() != true) throw new InvalidOperationException("音乐来源面板已关闭，请重新打开。");
                generation = applicationAudioDisclosure.Generation;
            }
            try {
                bool enabled = NativeApplicationAudioPanel.Toggle(result);
                if (action.Local == "application-audio-visible") {
                    music.SaveApplicationAudio(enabled); applicationAudioDisclosure.Set(generation, false);
                } else {
                    if (!music.ShowApplicationAudio || !applicationAudioDisclosure.Set(generation, enabled)) throw new InvalidOperationException("请先开启显示应用音频，再展开列表。");
                    if (enabled) _ = WarmApplicationAudioNames();
                }
                await applicationAudioDemand.Set(ApplicationAudioWanted(), retry: action.Local == "application-audio-expand" && enabled);
            } finally { QueueApplicationAudioDemand(); await PublishApplicationAudioPanel(token); }
            return true;
        }
        if (action.Local == "application-audio-back") { await PublishApplicationAudioPanel(token); return true; }
        if (action.Local == "application-audio-retry") {
            try {
                if (!applicationAudioDisclosure.Wanted(music.ShowApplicationAudio)) throw new InvalidOperationException("应用音频列表已收起，请展开后重试。");
                await applicationAudioDemand.Set(ApplicationAudioWanted(), retry: true); await applicationAudio.Refresh(stop.Token);
                await PublishApplicationAudioPanel(token); QueueExtensionProjection(); return true;
            } finally { QueueApplicationAudioDemand(); }
        }
        await applicationAudio.Refresh(stop.Token);
        var app = RequireApplicationAudio(Text(args, "key"));
        if (action.Local == "application-audio-targets") { await PublishApplicationAudioPanel(token, app.Key); return true; }
        if (action.Local == "application-audio-open") {
            await popups.Update(JsonSerializer.SerializeToElement(new { token, close = true }), stop.Token);
            await OpenApplicationAudio(app); return true;
        }
        await ApplyApplicationAudioPin(action, result, app);
        QueueApplicationAudioDemand(); QueueExtensionProjection();
        await PublishApplicationAudioPanel(token, app.Key); return true;
    }
    private async Task OpenApplicationAudio(NativeApplicationAudio.Identity app)
    {
        var snapshot = await backend.Request("snapshot", new { includeSystem = false }, stop.Token);
        await NativeApplicationAudioWindows.Open(notificationWindows, app, snapshot,
            target => PerformWindowAction(JsonSerializer.SerializeToElement(new { nativeWindowId = Text(target, "id"), hwnd = long.Parse(Text(target, "hwnd"), CultureInfo.InvariantCulture) }), "activate"),
            () => ActivateResidentApplication(app.PackageFamily.Length > 0 ? app.Aumid : "", [app.Executable]),
            NativeNotificationWindows.WindowAppId);
    }
    private async Task<bool> ApplicationAudioCardAction(string kind, string sessionId)
    {
        if (kind == "media-sources") { await Open("@magic/media-popup", JsonSerializer.SerializeToElement(new { nativeMusicView = true })); return true; }
        if (kind == "media-unpin-application") { if (applicationAudioPins.Card is not { } pinned || sessionId != "application-audio:" + pinned.Key) throw new InvalidOperationException("音乐卡片的固定来源已变化。"); applicationAudioPins.Set(null); QueueApplicationAudioDemand(); QueueExtensionProjection(); return true; }
        if (applicationAudioPins.Card is not { } app) return false;
        if (!sessionId.StartsWith("application-audio:", StringComparison.Ordinal)) {
            var state = presentation.State;
            var media = NativeSystemPresentation.ApplicationMedia(state.Providers.GetValueOrDefault("media"), state.Snapshot, app.Executable, app.Aumid, app.PackageFamily.Length > 0);
            if (Text(media, "id") != sessionId) throw new InvalidOperationException("音乐卡片的来源已变化，请重新操作。");
            return false; // MediaCardAction validates the fresh track and capability.
        }
        if (sessionId != "application-audio:" + app.Key) throw new InvalidOperationException("音乐卡片的来源已变化，请重新操作。");
        if (kind == "media-retry") { await applicationAudio.Refresh(stop.Token); EmitMediaCard(); return true; }
        if (kind == "media-open") { await OpenApplicationAudio(app); return true; }
        throw new InvalidOperationException("此应用音频来源没有提供媒体播放控制。");
    }
}
