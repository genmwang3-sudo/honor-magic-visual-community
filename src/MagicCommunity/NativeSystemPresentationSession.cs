using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace MagicCommunity;

// Explicit isolated session over an already-owned independent backend. The
// existing formal runtime does not construct this class or select this provider.
internal sealed class NativeSystemPresentationSession : IAsyncDisposable
{
    private readonly NativeSystemClient backend;
    internal readonly NotificationOrigins Origins = new();
    internal Action<JsonElement>? DesktopEvents { get; set; }
    private readonly bool interactive;
    internal sealed record Published(JsonElement Configuration,JsonElement Snapshot,IReadOnlyDictionary<string,JsonElement> Providers)
    {
        internal JsonElement SystemSample { get; init; } = NativeSystemPanel.Object(Snapshot, "system");
        internal long SystemSampleAt { get; init; }
    }
    internal JsonElement LatestSystemSample
    {
        get
        {
            var state = Volatile.Read(ref published);
            return state is not null && Environment.TickCount64 - state.SystemSampleAt <= 15_000 ? state.SystemSample : default;
        }
    }
    internal Func<JsonElement,JsonElement>? TrayProjection;
    internal bool TrayCaptureAvailable { get; init; } = true;
    internal CommunitySettingsDock? SettingsDock;
    private long settingsMigrationRevision=-1;
    internal Func<IReadOnlyDictionary<string, string>>? ReadDisplayIdentities;
    internal Action<string, object>? InputDiagnostic;
    internal IReadOnlySet<string> ChangedTopics {get;private set;}=new HashSet<string>();
    private Published? published;
    internal JsonElement LastSnapshot => Volatile.Read(ref published)?.Snapshot ?? default;
    internal Published State => Volatile.Read(ref published) ?? throw new InvalidOperationException("Native session is not initialized.");
    private readonly Dictionary<string, JsonElement> providers = new();
    private readonly NativeInputNotice inputNotice = new();
    private string inputForeground = "";
    private (int Input, int Ime, int Raw, int Shell) inputErrors;
    private readonly HashSet<string> modules = new(StringComparer.Ordinal);
    private readonly HashSet<string> subscribed = new(StringComparer.Ordinal);
    internal static bool NeedsNotifications(IReadOnlySet<string> placedModules) =>
        placedModules.Contains("magic.notifications") || placedModules.Contains("magic.quick-settings");
    private readonly SemaphoreSlim gate = new(1, 1);
    private JsonElement configuration, snapshot, systemSample;
    private long systemSampleAt;
    private long cursor;
    private long updates;private readonly System.Collections.Concurrent.ConcurrentDictionary<string,long> topicCounts=new();
    internal object Diagnostics {get{var state=Volatile.Read(ref published);return new { updates=Interlocked.Read(ref updates),topics=topicCounts.ToArray().ToDictionary(x=>x.Key,x=>x.Value),backend=state is null ? new Dictionary<string,double>() : new[]{"revision","windowEvents","systemSamples","nativeHooks","windowEnumerations"}.ToDictionary(x=>x,x=>state.Snapshot.TryGetProperty(x,out var v)&&v.TryGetDouble(out var n)?n:0)};}}
    private bool initialized, closed,mediaCardDemand,encoCardDemand,volumeFeedbackDemand,inputFeedbackDemand;
    private int disposing;
    private readonly TaskCompletionSource disposed = new(TaskCreationOptions.RunContinuationsAsynchronously);
    private readonly Dictionary<string, string> failures = new();
    internal readonly Dictionary<string,double> InitialProviderMs=new(StringComparer.Ordinal);
    private readonly Func<JsonObject>? firstRunConfiguration;
    private readonly bool? previousShowPages;
    internal NativeSystemPresentationSession(NativeSystemClient ownedBackend, bool interactive = false,
        Func<JsonObject>? firstRunConfiguration = null, bool? previousShowPages = null, bool inputFeedbackDemand = false)
    {
        backend = ownedBackend;
        this.interactive = interactive;
        this.firstRunConfiguration = firstRunConfiguration;
        this.previousShowPages = previousShowPages;
        this.inputFeedbackDemand = InputFeedbackEnabled(inputFeedbackDemand, interactive);
    }

    internal async Task<JsonObject> Initialize(CancellationToken cancellation = default)
    {
        await gate.WaitAsync(cancellation);
        try
        {
            ObjectDisposedException.ThrowIf(closed || Volatile.Read(ref disposing) != 0, this);
            if (initialized) throw new InvalidOperationException("Presentation session already initialized.");
            await LoadConfiguration(cancellation);
            snapshot = await backend.Request("snapshot", new { includeSystem = true }, cancellation);
            await UpgradeSettingsPins(cancellation);
            ReceiveSystemSample(snapshot);
            cursor = snapshot.GetProperty("revision").GetInt64();
            await RefreshProviders(null, cancellation);
            initialized = true;
            return Project();
        }
        catch { try { await backend.Request("unsubscribe", new { }, CancellationToken.None); } catch (Exception cleanup) when (cleanup is IOException or ObjectDisposedException or OperationCanceledException) { } subscribed.Clear(); throw; }
        finally { gate.Release(); }
    }
    internal async Task<JsonObject?> Next(int timeoutMs = 5000, CancellationToken cancellation = default)
    {
        if (timeoutMs < 1 || timeoutMs > 10000) throw new ArgumentOutOfRangeException(nameof(timeoutMs));
        await gate.WaitAsync(cancellation);
        try
        {
            ObjectDisposedException.ThrowIf(closed || Volatile.Read(ref disposing) != 0, this);
            if (!initialized) throw new InvalidOperationException("Presentation session not initialized.");
            var update = await backend.Request("next", new { afterRevision = cursor, timeoutMs }, cancellation);
            if (Volatile.Read(ref disposing) != 0) return null;
            cursor = update.GetProperty("revision").GetInt64();
            if (!update.GetProperty("changed").GetBoolean()) return null;
            if (update.TryGetProperty("winDMove",out _) || update.TryGetProperty("winDTrace",out _))
                DesktopEvents?.Invoke(update);
            if (update.TryGetProperty("winDOnly",out var only) && only.GetBoolean()) return null;
            var topics = update.GetProperty("changedTopics").EnumerateArray().Select(x => x.GetString()!).ToHashSet(StringComparer.Ordinal);
            ChangedTopics=topics;Interlocked.Increment(ref updates);foreach(string topic in topics)topicCounts.AddOrUpdate(topic,1,(_,value)=>value+1);
            bool reconfigured = topics.Contains("configuration");
            if (reconfigured) await LoadConfiguration(cancellation);
            snapshot = update.GetProperty("snapshot");
            await UpgradeSettingsPins(cancellation);
            ReceiveSystemSample(snapshot);
            await RefreshProviders(reconfigured ? null : topics, cancellation);
            return Project();
        }
        finally { gate.Release(); }
    }
    // Retain only the small system record separately from the changing window
    // list. Copy it on arrival so it cannot keep that packet's windows alive.
    private void ReceiveSystemSample(JsonElement incoming)
    {
        var sample = UpdateSystemSample(incoming, systemSample);
        if (sample.Equals(systemSample)) return;
        systemSample = sample;
        systemSampleAt = Environment.TickCount64;
    }
    internal static JsonElement UpdateSystemSample(JsonElement incoming, JsonElement previous) =>
        incoming.TryGetProperty("system", out var sample) ? JsonSerializer.SerializeToElement(sample) : previous;
    internal static bool InputFeedbackEnabled(bool preference, bool master) => preference && master;
    internal static bool RequiresInput(IReadOnlySet<string> placedModules, bool feedbackDemand) =>
        feedbackDemand || placedModules.Contains("magic.keyboard");
    internal async Task SetInputFeedbackDemand(bool wanted, CancellationToken cancellation)
    {
        ObjectDisposedException.ThrowIf(closed || Volatile.Read(ref disposing) != 0, this);
        wanted = InputFeedbackEnabled(wanted, interactive);
        // Queue our waiter before waking Next: otherwise Pump can reacquire
        // the gate while the control reply is still in flight and wait again.
        using var waiting = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        Task entering = gate.WaitAsync(waiting.Token);
        bool entered = false;
        try {
            if (!entering.IsCompleted && initialized) {
                var receipt = await backend.Request("input-feedback-wake", new { }, cancellation);
                if (!NativeSystemPanel.Flag(receipt, "accepted")) throw new IOException("Input feedback reconciliation was not acknowledged.");
            }
            await entering; entered = true;
            ObjectDisposedException.ThrowIf(closed || Volatile.Read(ref disposing) != 0, this);
            bool before = inputFeedbackDemand;
            if (before == wanted) return;
            inputFeedbackDemand = wanted;
            try {
                await LoadConfiguration(cancellation);
                inputNotice.Reset(); inputForeground = "";
                await RefreshProviders(new(StringComparer.Ordinal) { "input" }, cancellation, inputBaseline: true);
                Project();
            } catch { inputFeedbackDemand = before; throw; }
        } finally {
            if (entered) gate.Release();
            else {
                // A failed/cancelled wake must not leave a queued/acquired
                // semaphore slot behind. Release only our own successful wait.
                waiting.Cancel();
                try { await entering; gate.Release(); }
                catch (OperationCanceledException) { }
            }
        }
    }
    internal async Task SetVolumeFeedbackDemand(bool wanted, CancellationToken cancellation)
    {
        await gate.WaitAsync(cancellation);
        try {
            ObjectDisposedException.ThrowIf(closed || Volatile.Read(ref disposing) != 0, this);
            if (volumeFeedbackDemand == wanted) return;
            volumeFeedbackDemand = wanted;
            await LoadConfiguration(cancellation);
            await RefreshProviders(new(StringComparer.Ordinal) { "audio" }, cancellation);
            Project();
        } finally { gate.Release(); }
    }
    internal async Task<JsonObject> SetMediaCardDemand(bool wanted,CancellationToken cancellation){
        await gate.WaitAsync(cancellation);try{ObjectDisposedException.ThrowIf(closed||Volatile.Read(ref disposing)!=0,this);if(mediaCardDemand!=wanted){mediaCardDemand=wanted;await LoadConfiguration(cancellation);await RefreshProviders(new(StringComparer.Ordinal){"media"},cancellation);}return Project();}finally{gate.Release();}
    }
    internal async Task<JsonObject> SetEncoCardDemand(bool wanted,CancellationToken cancellation){
        await gate.WaitAsync(cancellation);try{ObjectDisposedException.ThrowIf(closed||Volatile.Read(ref disposing)!=0,this);if(encoCardDemand!=wanted){encoCardDemand=wanted;await LoadConfiguration(cancellation);await RefreshProviders(new(StringComparer.Ordinal){"audio"},cancellation);}return Project();}finally{gate.Release();}
    }
    private async Task LoadConfiguration(CancellationToken cancellation)
    {
        var read = await backend.Request("configuration-read", new { }, cancellation);
        if (!read.GetProperty("present").GetBoolean() && !initialized && firstRunConfiguration is not null)
        {
            try
            {
                await backend.Request("configuration-write", new { expectedRevision = 0, configuration = firstRunConfiguration() }, cancellation);
            }
            catch (NativeSystemRequestException)
            {
                // Another writer may have initialized this profile first. Preserve its revision.
                read = await backend.Request("configuration-read", new { }, cancellation);
                if (!read.GetProperty("present").GetBoolean()) throw;
            }
            if (!read.GetProperty("present").GetBoolean())
                read = await backend.Request("configuration-read", new { }, cancellation);
        }
        if (!read.GetProperty("present").GetBoolean()) throw new InvalidDataException("Independent configuration is absent; legacy fallback is not implicit.");
        configuration = read.GetProperty("configuration").Clone();
        if (!initialized && (firstRunConfiguration is not null || previousShowPages.HasValue))
        {
            var storedJson = configuration.GetRawText();
            var setup = JsonNode.Parse(storedJson)!.AsObject();
            bool changed = firstRunConfiguration is not null && NativeSystemBarDefaults.EnsureDockPinDefault(setup);
            if (firstRunConfiguration is not null) changed |= NativeSystemBarDefaults.MigrateScreenshots(setup, storedJson);
            if (previousShowPages is bool showPages) changed |= NativeSystemBarDefaults.MigratePageModule(setup, showPages);
            if (changed)
            {
                long revision = configuration.GetProperty("revision").GetInt64();
                setup["revision"] = revision + 1;
                try
                {
                    await backend.Request("configuration-write", new { expectedRevision = revision, configuration = setup }, cancellation);
                }
                catch (NativeSystemRequestException)
                {
                    // A simultaneous edit wins the revision. Reload the saved layout.
                    var latest = await backend.Request("configuration-read", new { }, cancellation);
                    if (latest.GetProperty("configuration").GetProperty("revision").GetInt64() == revision) throw;
                }
                read = await backend.Request("configuration-read", new { }, cancellation);
                configuration = read.GetProperty("configuration").Clone();
            }
        }
        providers["launches"]=await backend.Request("configuration-launch-targets",new{},cancellation);
        modules.Clear();
        foreach (string surface in new[] { "toolbar", "dock" }) foreach (string section in new[] { "left", "center", "right" })
            foreach (var row in configuration.GetProperty(surface).GetProperty("sections").GetProperty(section).EnumerateArray())
                if (row.GetProperty("kind").GetString() == "module") modules.Add(row.GetProperty("module").GetString()!);
        bool system = modules.Overlaps(["magic.cpu", "magic.memory", "magic.battery", "magic.network-usage","magic.gpu","magic.storage"]);
        bool input = RequiresInput(modules, inputFeedbackDemand);
        await backend.Request("subscribe", new { windows = true, system, input, gpu=modules.Contains("magic.gpu"), storage=modules.Contains("magic.storage"), intervalMs = 10000 }, cancellation);
        var wanted = new HashSet<string>(StringComparer.Ordinal){"brightness"};
        if (encoCardDemand || volumeFeedbackDemand || modules.Overlaps(["magic.audio", "magic.quick-settings"])) wanted.Add("audio");
        bool dockEnabledForProgress=interactive&&(!configuration.GetProperty("dock").TryGetProperty("appearance",out var appearance)||appearance.ValueKind!=JsonValueKind.Object||
            !appearance.TryGetProperty("enabled",out var dockEnabled)||dockEnabled.GetBoolean());
        if (mediaCardDemand||dockEnabledForProgress||modules.Overlaps(["magic.player","magic.audio","magic.lyrics","magic.music"])) wanted.Add("media");
        if (dockEnabledForProgress) wanted.Add("dock-progress");
        if (modules.Overlaps(["magic.network", "magic.quick-settings"])) wanted.Add("wifi");
        if (modules.Overlaps(["magic.bluetooth", "magic.quick-settings"])) wanted.Add("bluetooth");
        if (NeedsNotifications(modules)) wanted.Add("notifications");
        if(interactive && TrayCaptureAvailable && modules.Contains("magic.tray"))wanted.Add("tray");
        foreach (string topic in subscribed.Except(wanted).ToArray()) { await backend.Request(topic + "-subscribe", new { enabled = false }, cancellation); subscribed.Remove(topic); providers.Remove(topic); failures.Remove(topic); }
        foreach (string topic in wanted.Except(subscribed).ToArray())
        {
            var elapsed=System.Diagnostics.Stopwatch.StartNew();
            try
            {
                var result = await backend.Request(topic + "-subscribe", topic=="tray" ? (object)new { enabled=true,production=true,initializeExisting=true } : new { enabled = true }, cancellation);
                if (!SubscriptionActive(topic,result)) failures[topic] = "unavailable";
                else subscribed.Add(topic);
            }
            catch (NativeSystemRequestException e) { failures[topic] = e.ErrorCode?.ToString() ?? "unavailable"; }
            finally{if(!initialized)InitialProviderMs[topic]=elapsed.Elapsed.TotalMilliseconds;}
        }
        if (!input)
        {
            providers.Remove("input");
            inputNotice.Reset();
            inputForeground = "";
            inputErrors = default;
        }
    }
    // External-only desktops have no discovered brightness at logon. Retain
    // the active watcher so the first explicit DDC refresh and later writes
    // keep publishing state, rather than dropping the panel's brightness rows.
    internal static bool SubscriptionActive(string topic,JsonElement status)=>
        topic=="brightness"&&status.TryGetProperty("subscribed",out var observing)&&observing.ValueKind==JsonValueKind.True||
        !status.TryGetProperty("available",out var available)||available.GetBoolean();
    private async Task RefreshProviders(HashSet<string>? topics, CancellationToken cancellation, bool inputBaseline = false)
    {
        if (topics?.Contains("notifications") == true && NeedsNotifications(modules)) {
            try{
                var status=await backend.Request("notifications-subscribe",new{enabled=true},cancellation);
                if(status.TryGetProperty("available",out var available)&&!available.GetBoolean()){subscribed.Remove("notifications");providers["notifications"]=await backend.Request("notifications-read",new{},cancellation);failures["notifications"]=providers["notifications"].GetProperty("access").GetString()??"unavailable";}
                else subscribed.Add("notifications");
            }catch(NativeSystemRequestException error){
                // Reasserting optional notification demand has the same failure
                // boundary as reading it below. Preserve the desktop session;
                // transport/identity failures still propagate to normal cleanup.
                providers.Remove("notifications");failures["notifications"]=error.ErrorCode?.ToString()??"unavailable";
            }
        }
        foreach (string topic in subscribed.ToArray())
        {
            if (topics is not null && !topics.Contains(topic)) continue;
            try { providers[topic] = await backend.Request(topic + "-read", new { }, cancellation); if(topic=="notifications")providers[topic]=await Origins.Enrich(providers[topic],cancellation); if(topic=="tray"&&TrayProjection is not null)providers[topic]=TrayProjection(providers[topic]); failures.Remove(topic); }
            catch (NativeSystemRequestException e) { providers.Remove(topic); failures[topic] = e.ErrorCode?.ToString() ?? "unavailable"; }
        }
        if (!RequiresInput(modules, inputFeedbackDemand)) return;
        string focused = NativeSystemPanel.Text(snapshot, "inputForegroundWindow");
        if (focused.Length == 0)
            focused = NativeSystemPanel.Text(NativeSystemPanel.Array(snapshot,"windows").FirstOrDefault(window=>NativeSystemPanel.Flag(window,"focused")),"hwnd");
        bool inputEvent = !inputBaseline && topics?.Contains("input") == true;
        if (topics is null || inputEvent || focused != inputForeground)
        {
            var observed = await backend.Request("input-read", new { }, cancellation);
            var previous = providers.GetValueOrDefault("input");
            bool available = NativeSystemPanel.Flag(observed, "available");
            bool keepMode = !NativeSystemPanel.Flag(observed, "imeAvailable") &&
                NativeSystemPanel.Flag(previous, "imeAvailable") && NativeInputNotice.SameSelection(previous, observed);
            if (available) providers["input"] = NativeInputNotice.RetainConfirmedIme(observed, previous);
            bool changed = inputNotice.Observe(observed, inputEvent);
            var errors = (Input: (int)NativeSystemPanel.Number(observed, "inputError"),
                Ime: (int)NativeSystemPanel.Number(observed, "imeError"),
                Raw: (int)NativeSystemPanel.Number(snapshot, "inputRawError"),
                Shell: (int)NativeSystemPanel.Number(snapshot, "inputShellError"));
            if (changed || errors != inputErrors)
                InputDiagnostic?.Invoke("independent_input_observation", new
                {
                    changed, inputEvent, available, keptMode = keepMode, errors = new { errors.Input, errors.Ime, errors.Raw, errors.Shell },
                    source = NativeSystemPanel.Text(observed, "sampleSource"),
                    locale = NativeSystemPanel.Text(NativeInputNotice.Selected(observed), "locale")
                });
            inputErrors = errors;
            inputForeground = focused;
        }
    }
    private async Task UpgradeSettingsPins(CancellationToken cancellation)
    {
        if(SettingsDock is null)return;
        long revision=configuration.GetProperty("revision").GetInt64();
        if(settingsMigrationRevision==revision||SettingsDock.UpgradeLegacy(configuration,snapshot) is not {} next)return;
        settingsMigrationRevision=revision;next["revision"]=revision+1;
        try{await backend.Request("configuration-write",new{expectedRevision=revision,configuration=next},cancellation);}
        catch(NativeSystemRequestException){/* A concurrent edit or rejected write wins; never replace it. */}
        var read=await backend.Request("configuration-read",new{},cancellation);configuration=read.GetProperty("configuration").Clone();
        providers["launches"]=await backend.Request("configuration-launch-targets",new{},cancellation);
    }
    private long displayEpoch = -1;
    private IReadOnlyDictionary<string, string>? displayIdentities;
    private JsonObject Project()
    {
        var nextDisplayEpoch = (long)NativeSystemPanel.Number(snapshot, "displayEpoch");
        if (interactive && nextDisplayEpoch != displayEpoch)
        {
            displayEpoch = nextDisplayEpoch;
            try
            {
                displayIdentities = ReadDisplayIdentities?.Invoke();
            }
            catch (System.ComponentModel.Win32Exception) { displayIdentities = null; }
        }
        Volatile.Write(ref published, new(configuration,snapshot,new Dictionary<string,JsonElement>(providers)) { SystemSample = systemSample, SystemSampleAt = systemSampleAt });
        var view = NativeSystemPresentation.Project(snapshot, configuration, providers, interactive, backend.ProcessId, systemSample, displayIdentities,SettingsDock);
        if (inputFeedbackDemand && inputNotice.Current is { } notice) view["inputNotice"] = notice.DeepClone();
        var errors = new JsonObject(); foreach (var (key, value) in failures) errors[key] = value;
        view["providerFailures"] = errors;
        return view;
    }
    public async ValueTask DisposeAsync()
    {
        if (Interlocked.Exchange(ref disposing, 1) != 0) { await disposed.Task; return; }
        try
        {
            // Independent control transport wakes an outstanding next request;
            // waiting for the session gate first would delay release by 10 s.
            try { await backend.Request("unsubscribe", new { }, CancellationToken.None); }
            finally
            {
                await gate.WaitAsync();
                try
                {
                    closed = true;
                    try { await backend.Request("unsubscribe", new { }, CancellationToken.None); }
                    finally { subscribed.Clear(); providers.Clear(); failures.Clear(); modules.Clear(); configuration = default; snapshot = default; systemSample = default; }
                }
                finally { gate.Release(); }
            }
        }
        finally { disposed.TrySetResult(); }
    }
}
