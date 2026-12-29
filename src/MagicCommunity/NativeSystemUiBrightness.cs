using System.Diagnostics;
using System.Text.Json;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private async Task RefreshPopupBrightness()
    {
        // Run outside the popup gate. The initial panel already has its token
        // and an actionable audio section even if a display driver is slow.
        await Task.Yield();
        var clock = Stopwatch.StartNew();
        JsonElement brightness = default;
        try
        {
            brightness = await backend.Request("brightness-read", new { refresh = true }, stop.Token);
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            if (!stop.IsCancellationRequested) log("independent_popup_brightness_failed", new { type = error.GetType().Name });
        }
        if (stop.IsCancellationRequested) return;
        log("independent_popup_brightness_timing", new { elapsedMs = clock.Elapsed.TotalMilliseconds, received = brightness.ValueKind == JsonValueKind.Object });

        try { await UpdateQuickSettings(null, stop.Token, discoveryFinished: true, brightness: brightness); }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            if (!stop.IsCancellationRequested) log("independent_popup_brightness_publish_failed", new { type = error.GetType().Name });
        }
    }

    private async Task UpdateQuickSettings(string? expectedToken, CancellationToken cancellation,
        bool? displayOverride = null, bool discoveryFinished = false, JsonElement brightness = default,
        bool? centerEditing = null, string? centerView = null, NativeControlCenter.Change? centerChange = null,
        bool themeRefresh = false, bool? resolvedTheme = null)
    {
        // Order provider, theme and discovery updates with each other and
        // with opening a new token. No hardware call is made with the gate held.
        await popupGate.WaitAsync(cancellation);
        try
        {
            string token;
            NativeSystemPanel panel;
            lock (currentGate)
            {
                if (discoveryFinished) brightnessDiscovering = false;
                if (currentToken is null || currentKind != "@magic/quick-settings" || currentPanel is null ||
                    (expectedToken is not null && currentToken != expectedToken)) return;
                if (themeRefresh && currentPanel.Data["nativeDisplayView"]?.GetValue<bool>() != true) return;
                bool atCenter = currentPanel.Data["nativeControlCenter"]?.GetValue<bool>() == true;
                bool editing = currentPanel.Data["centerEditing"]?.GetValue<bool>() == true;
                if ((centerEditing is not null || centerChange is not null) && !atCenter) return;
                var projection = CurrentView;
                if (centerChange is not null && !controlCenter.Apply(projection, centerChange, editing)) return;
                bool powerView = centerView is null ? currentPanel.Data["nativePowerView"]?.GetValue<bool>() == true : centerView == "power";
                bool centerSubview = centerView is null ? currentPanel.Data["centerSubview"]?.GetValue<bool>() == true : centerView != "home";
                if (discoveryFinished && powerView) return;
                token = currentToken;
                var state = presentation.State;
                if (brightness.ValueKind == JsonValueKind.Object)
                {
                    var providers = new Dictionary<string, JsonElement>(state.Providers) { ["brightness"] = brightness };
                    state = state with { Providers = providers };
                }
                bool displayView = centerView is null
                    ? displayOverride ?? (currentPanel.Data["nativeDisplayView"]?.GetValue<bool>() == true)
                    : centerView == "display";
                var center = powerView || displayView ? null : controlCenter.Snapshot(projection, centerEditing ?? editing);
                bool honor = powerView && HonorPcManager.ServicesVisible;
                panel = NativeSystemPanel.Build(currentKind, NetworkState(state), powerView, NotificationBannersMuted,
                    displayView, honor, brightnessDiscovering, windowsNotificationQuiet, center, centerSubview,
                    NativeSystemPanel.Flag(projection, NativeSystemPresentation.StagePreference), stageDisplays: projection, mobileHotspot: mobileHotspot.State,
                    honorMode: PowerModes(token, honor), pendingTheme: themeChange.Pending, resolvedTheme: resolvedTheme);
                panel.Data["hostPid"] = Environment.ProcessId;
                currentPanel = panel;
            }
            await popups.Update(JsonSerializer.SerializeToElement(new { token, data = panel.Data }), cancellation);
        }
        finally { popupGate.Release(); }
    }
}
