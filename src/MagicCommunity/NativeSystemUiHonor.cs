namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    // Owned by currentGate. Each opening and each query gets a distinct view.
    // A receipt for an old popup or superseded query is never published.
    private string? honorOwner;
    private NativeSystemPanel.HonorView? honorView;

    private NativeSystemPanel.HonorView? PowerModes(string token, bool visible)
    {
        if (!visible)
        {
            honorOwner = null;
            return honorView = null;
        }
        if (honorOwner != token || honorView == null)
        {
            honorOwner = token;
            honorView = new();
            _ = LoadPowerModes(token, honorView, null);
        }
        return honorView;
    }

    private async Task PowerModeCommand(string token, string command, int mode)
    {
        lock (currentGate)
        {
            if (currentToken != token || honorOwner != token || honorView is not { Busy: false } view ||
                currentPanel?.Data["nativePowerView"]?.GetValue<bool>() != true) return;
            if (!HonorPcManager.ServicesVisible) PowerModes(token, false);
            else if (command == "honor-expand")
            {
                honorView = view with { Expanded = !view.Expanded };
            }
            else
            {
                bool authorize = command == "honor-authorize";
                if (authorize && view.State?.Action != HonorPerformance.Recovery.Authorize) return;
                int? target = command == "honor-select" ? mode : null;
                if (target.HasValue && (!view.Expanded ||
                    view.State?.Modes.Any(m => m.Available && m.Id == mode) != true)) return;
                honorView = new(target.HasValue ? view.State : null, Expanded: true);
                _ = LoadPowerModes(token, honorView, target, authorize);
            }
        }
        await UpdateQuickSettings(token, stop.Token);
    }

    private async Task LoadPowerModes(string token, NativeSystemPanel.HonorView pending, int? target, bool authorize = false)
    {
        bool Current()
        {
            lock (currentGate)
                return !stop.IsCancellationRequested && currentToken == token && honorOwner == token &&
                    ReferenceEquals(pending, honorView) && currentPanel?.Data["nativePowerView"]?.GetValue<bool>() == true;
        }
        try
        {
            var result = await Task.Run(() =>
            {
                if (!Current()) return null;
                var host = HonorPerformance.Local;
                if (authorize) return host.AuthorizeRead(Current, HonorPerformance.RequestAuthorization);
                return target.HasValue ? host.Change(target.Value, Current) : host.Read();
            }, stop.Token);
            lock (currentGate)
            {
                if (result == null || !Current()) return;
                honorView = new(result, pending.Expanded && result.Current >= 0, Busy: false);
            }
            if (result.Current < 0)
                log("honor_mode_unavailable", new { action = result.Action.ToString(), authorize, missing = result.MissingComponent });
            await UpdateQuickSettings(token, stop.Token);
            if (target.HasValue && result.Issue.Length > 0 && !stop.IsCancellationRequested && HonorPcManager.ServicesVisible)
                await send(new { type = "card-notice", title = "荣耀性能模式未切换", text = result.Issue });
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            if (stop.IsCancellationRequested) return;
            log("honor_mode_update_failed", new { type = error.GetType().Name });
            // If a worker failed before publishing a result, never leave the
            // sole row stuck in its busy state. Ignore superseded views.
            lock (currentGate)
            {
                if (!Current()) return;
                honorView = new(new(-1, [], "", HonorPerformance.Recovery.Manager), Busy: false);
            }
            try { await UpdateQuickSettings(token, stop.Token); }
            catch (Exception failed) when (failed is not OutOfMemoryException)
            {
                if (!stop.IsCancellationRequested) log("honor_mode_refresh_failed", new { type = failed.GetType().Name });
            }
        }
    }
}
