using System.IO;
using System.Text.Json;
using System.Windows.Threading;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private volatile string effectiveStartMenuMode = NativeWindowsStart.Community;
    private NativeWindowsStart? windowsStart;
    private AppController? startController;
    private Func<NativeWindowsStart>? startAdapterFactory;
    private Func<string, Task>? applyStartMode;
    private long startModeGeneration, nativeStartRequests, nativeStartFallbacks, startCatalogReads, startPanelBuilds;
    private long nativeShortcutSequence;
    private bool UsesWindowsStart => effectiveStartMenuMode == NativeWindowsStart.Windows;
    internal object StartDiagnostics => new { mode = effectiveStartMenuMode, visible = windowsStart?.IsVisible ?? false,
        generation = Interlocked.Read(ref startModeGeneration), nativeRequests = Interlocked.Read(ref nativeStartRequests),
        fallbacks = Interlocked.Read(ref nativeStartFallbacks), catalogReads = Interlocked.Read(ref startCatalogReads),
        panelBuilds = Interlocked.Read(ref startPanelBuilds) };

    private void DisposeStartMenu()
    {
        if(startController is {} owner && ReferenceEquals(owner.ApplyStartMenuMode,applyStartMode))owner.ApplyStartMenuMode=null;
        ResetStartCatalogDemand(shutdown:true);
        var previous=windowsStart;windowsStart=null;
        try { previous?.Dispose(); }
        catch(Exception error) when(error is not OutOfMemoryException) { LogStart("native_start_release_failed",new{reason=error.GetType().Name}); }
    }
    private async Task ObserveStartShortcut(JsonElement snapshot)
    {
        var delivery=NativeShortcutDelivery.Read(snapshot);
        if(delivery.Ordered){
            // Consume every epoch even for an already-seen ordered packet; a
            // snapshot taken across a broker delivery must not replay a mode.
            startMenuEpoch=Math.Max(startMenuEpoch,(long)Number(snapshot,"startMenuEpoch"));
            quickSettingsEpoch=Math.Max(quickSettingsEpoch,(long)Number(snapshot,"quickSettingsEpoch"));
            notificationsEpoch=Math.Max(notificationsEpoch,(long)Number(snapshot,"notificationsEpoch"));
            if(delivery.Sequence<=nativeShortcutSequence)return;
            nativeShortcutSequence=delivery.Sequence;
            LogStart("independent_start_shortcut",new{delivery.Sequence,delivery.Mode,source="ordered-native"});
            if(delivery.Mode==8){await HandleScreenSnipShortcut();return;}
            if(delivery.Mode!=1||!UsesWindowsStart)
                await Open(delivery.Mode==1?"@magic/apps-menu":delivery.Mode==2?"@magic/quick-settings":"@magic/notifications",default);
            return;
        }
        long epoch=(long)Number(snapshot,"startMenuEpoch");
        if(epoch<=startMenuEpoch)return;
        startMenuEpoch=epoch;
        if(!UsesWindowsStart)await Open("@magic/apps-menu",default);
    }
    private async Task InitializeStartMenu(AppController controller)
    {
        startController = controller;
        startAdapterFactory ??= () => NativeWindowsStart.Create(ui);
        if (NativeWindowsStart.ExperimentEnabled && CommunityPreferences.Load(controller.Root).StartMenuMode == NativeWindowsStart.Windows)
        {
            // A missing visibility adapter is an unavailable native experiment,
            // not permission to silently select a different Start implementation.
            effectiveStartMenuMode = NativeWindowsStart.Windows;
            try { windowsStart = await CreateStartAdapter(); effectiveStartMenuMode = NativeWindowsStart.Windows; }
            catch (Exception e) when (e is not OutOfMemoryException)
            { LogStart("native_start_unavailable", new { reason = e.GetType().Name }); }
        }
        await ui.InvokeAsync(() => controller.EffectiveStartMenuMode = effectiveStartMenuMode);
    }

    private async Task<NativeWindowsStart> CreateStartAdapter()
    {
        var adapter = await ui.InvokeAsync(() => startAdapterFactory!());
        adapter.VisibilityChanged += StartVisibilityChanged;
        return adapter;
    }
    private void LogStart(string name,object data)
    {
        try { log(name,data); } catch(Exception e) when(e is not OutOfMemoryException) { }
    }
    private void StartVisibilityChanged(bool visible)
    {
        LogStart("native_start_visibility", new { visible });
        if (visible) startStyle?.Visible();
    }
    private async Task ReleaseStartAdapter(NativeWindowsStart? adapter)
    {
        if (adapter is null) return;
        try { await ui.InvokeAsync(() => { adapter.VisibilityChanged -= StartVisibilityChanged; adapter.Dispose(); }); }
        catch(Exception e) when(e is not OutOfMemoryException) { LogStart("native_start_release_failed",new{reason=e.GetType().Name}); }
    }
    private ShortcutPreferences EffectiveKeyboard(ShortcutPreferences value, string? mode = null) =>
        (mode ?? effectiveStartMenuMode) == NativeWindowsStart.Windows ? value with { Win = false } : value;

    // Shares the keyboard transaction lock with physical Win mode changes and
    // all Start opens/actions. Old queued commands cannot cross a mode epoch.
    private async Task ChangeStartMenu(AppController controller, string requested)
    {
        if (requested != NativeWindowsStart.Normalize(requested)) throw new InvalidDataException("未知开始菜单模式。");
        if (requested == NativeWindowsStart.Windows && !NativeWindowsStart.ExperimentEnabled)
            throw new InvalidOperationException("Windows 开始菜单实验未启用。");
        await keyboardChanges.WaitAsync(stop.Token);
        NativeWindowsStart? candidate = null;
        try
        {
            if (Volatile.Read(ref closing) != 0) throw new ObjectDisposedException(nameof(NativeSystemUiSession));
            if (controller.Store.ReadOnly || ShortcutPreferences.IsReadOnly(controller.Root)) throw new IOException("当前配置为只读。");
            if (requested == effectiveStartMenuMode && CommunityPreferences.Load(controller.Root).StartMenuMode == requested) return;
            if (requested == NativeWindowsStart.Windows) candidate = await CreateStartAdapter();
            string before = effectiveStartMenuMode;
            try
            {
                await SetKeyboardModes(controller.KeyboardPreferences, stop.Token, requested);
                await popupGate.WaitAsync(stop.Token);
                try
                {
                    bool custom; lock (currentGate) custom = currentKind == "@magic/apps-menu";
                    if (custom) await CloseOwnedStartPopup();
                    await CommitStartMode(controller, requested, candidate, persist:true);
                    candidate = null;
                }
                finally { popupGate.Release(); }
            }
            catch
            {
                // Preference/route failure must not leave physical Win in the
                // new mode while Dock/Bar are still using the old one.
                if(!stop.IsCancellationRequested&&Volatile.Read(ref closing)==0)
                    await SetKeyboardModes(controller.KeyboardPreferences, stop.Token, before);
                // stop is session-owned and cancelled only by Dispose; that
                // path releases the adapter and the backend's keyboard lease.
                throw;
            }
        }
        finally { await ReleaseStartAdapter(candidate); keyboardChanges.Release(); }
    }

    private async Task CommitStartMode(AppController controller, string mode, NativeWindowsStart? adapter, bool persist=false)
    {
        NativeWindowsStart? previous=null;
        // There is no await, status callback or shutdown cancellation point
        // between a successful atomic preference write and route publication.
        // Dispatcher rejection before this block leaves the old route intact.
        await ui.InvokeAsync(() =>
        {
            stop.Token.ThrowIfCancellationRequested();
            if(Volatile.Read(ref closing)!=0)throw new ObjectDisposedException(nameof(NativeSystemUiSession));
            long epoch=Math.Max(startMenuEpoch,(long)Number(presentation.State.Snapshot,"startMenuEpoch"));
            if(persist)
            {
                var preferences=CommunityPreferences.TryLoad(controller.Root)??throw new IOException("无法读取当前界面设置。");
                preferences.StartMenuMode=mode;
                StateStore.AtomicWrite(Path.Combine(controller.Root,CommunityPreferences.RelativePath),JsonSerializer.Serialize(preferences),null);
            }
            previous=windowsStart;
            Interlocked.Increment(ref startModeGeneration);
            effectiveStartMenuMode=mode;windowsStart=adapter;
            ResetStartCatalogDemand();startMenuEpoch=epoch;
            nativeShortcutSequence=Math.Max(nativeShortcutSequence,NativeShortcutDelivery.Read(presentation.State.Snapshot).Sequence);
            quickSettingsEpoch=Math.Max(quickSettingsEpoch,(long)Number(presentation.State.Snapshot,"quickSettingsEpoch"));
            notificationsEpoch=Math.Max(notificationsEpoch,(long)Number(presentation.State.Snapshot,"notificationsEpoch"));
            controller.EffectiveStartMenuMode=mode;
            ConfigureStartStyle(sampleVisibility: true);
            try { controller.SetStatus(mode==NativeWindowsStart.Windows?"已启用 Windows 开始（实验）。":"已切回社区版开始菜单。"); }
            catch(Exception error) when(error is not OutOfMemoryException)
            { LogStart("native_start_status_failed",new{reason=error.GetType().Name}); }
        });
        await ReleaseStartAdapter(previous);
        LogStart("native_start_mode",StartDiagnostics);
    }
    private async Task CloseOwnedStartPopup()
    {
        await popups.Close(stop.Token);
        bool musicClosed;
        lock (currentGate)
        {
            musicClosed = currentPanel?.Data["nativeMusicView"]?.GetValue<bool>() == true;
            if (currentKind == "@magic/apps-menu") CancelIndexSearch();
            currentToken = currentKind = null; currentPanel = null;
        }
        Interlocked.Increment(ref popupGeneration);
        if (mediaPopupSubscribed) await SetMediaPopupSubscription(false);
        if (musicClosed) QueueExtensionProjection();
    }

    private async Task Open(string kind, JsonElement trigger)
    {
        kind = NativePopupIds.Canonical(kind);
        if (kind != "@magic/apps-menu") { await OpenPanel(kind, trigger); return; }
        long epoch = Interlocked.Read(ref startModeGeneration);
        await keyboardChanges.WaitAsync(stop.Token);
        try
        {
            if (epoch != Interlocked.Read(ref startModeGeneration) || Volatile.Read(ref closing) != 0) return;
            if (UsesWindowsStart)
            {
                // Renderer measurement must never activate an OS-owned panel.
                if (Text(trigger, "id") == "__measure-popup") return;
                await popupGate.WaitAsync(stop.Token);
                try { await CloseOwnedStartPopup(); }
                finally { popupGate.Release(); }
                Interlocked.Increment(ref nativeStartRequests);
                try
                {
                    await (windowsStart ?? throw new IOException("Windows 开始菜单连接已失效。")).Activate(stop.Token);
                    LogStart("native_start_opened", StartDiagnostics);
                    return;
                }
                catch (Exception e) when (e is not OutOfMemoryException && !stop.IsCancellationRequested)
                {
                    var controller = startController ?? throw new IOException("开始菜单设置未就绪。", e);
                    LogStart("native_start_open_unconfirmed", new { reason = e.GetType().Name, retainedPreference = true, communityFallback = false });
                    throw new IOException("Windows 开始菜单打开未确认，请重试。", e);
                }
            }
            await OpenPanel(kind, trigger);
        }
        finally { keyboardChanges.Release(); }
    }
}
