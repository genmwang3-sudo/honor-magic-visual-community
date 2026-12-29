namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private async Task RefreshMobileHotspot(string token)
    {
        // Start outside popupGate; a slow optional provider must not hold up
        // opening the control center or dispatching unrelated controls.
        lock (currentGate)
            if (currentKind != "@magic/quick-settings" || currentPanel?.Data["nativeControlCenter"]?.GetValue<bool>() != true ||
                currentPanel.Data["rows"]?.AsArray().Any(row => row?["centerModule"]?.GetValue<string>() == NativeControlCenter.MobileHotspot) != true) return;
        await Task.Yield();
        // This is global device state: a coalesced read must reach the latest
        // control-center token if the first popup closed while Windows read.
        try { await mobileHotspot.Refresh(stop.Token, () => UpdateQuickSettings(null, stop.Token)); }
        catch (OperationCanceledException) when (stop.IsCancellationRequested) { }
    }

    private bool HotspotControlAllowed(string token)
    {
        lock(currentGate)return currentToken==token&&currentKind=="@magic/quick-settings"&&
            currentPanel?.Data["nativeControlCenter"]?.GetValue<bool>()==true&&currentPanel.Data["centerEditing"]?.GetValue<bool>()!=true&&
            currentPanel.Data["rows"]?.AsArray().Any(row=>row?["centerModule"]?.GetValue<string>()==NativeControlCenter.MobileHotspot)==true;
    }
    private async Task MobileHotspotAction(string token,string action)
    {
        if(!HotspotControlAllowed(token))return;
        if (action == "settings")
        {
            if (mobileHotspot.State is { Active: true, Busy: false, Confirming: false })
            {
                var settings = NativeSystemPanel.Local("settings-uri", new { uri = NativeMobileHotspotState.SettingsUri });
                await LocalCommand(settings, default, token);
            }
            return;
        }
        await mobileHotspot.Invoke(action,stop.Token,()=>UpdateQuickSettings(null,stop.Token));
    }
    private async Task SetMobileHotspot(string token, bool enabled)
    {
        if(!HotspotControlAllowed(token))return;
        await mobileHotspot.Set(enabled, stop.Token, () => UpdateQuickSettings(null, stop.Token));
    }
}
