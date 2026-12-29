using System.Runtime.InteropServices;
using System.Text.Json;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private sealed record TrayHoverRequest(string Source, string Lease, string Icon, int Version, string Window,
        JsonElement Bounds, double X, double Y);
    private readonly object trayHoverChanges = new();
    private readonly SemaphoreSlim trayHoverTransport = new(1, 1);
    private TrayHoverRequest? trayHoverDesired, trayHoverActive;
    private static bool KnownTrayVersion(double version) => version is 0 or 3 or 4;
    private static bool SameTrayHover(TrayHoverRequest? left, TrayHoverRequest right) =>
        left is not null && left.Source == right.Source && left.Lease == right.Lease && left.Icon == right.Icon;
    private static TrayHoverRequest? ReadTrayHover(JsonElement command, string source)
    {
        string lease = Text(command, "hoverLease"), icon = Text(command, "hoverIcon"), window = Text(command, "hoverWindow");
        double version = Number(command, "hoverVersion", -1), x = Number(command, "x", double.NaN), y = Number(command, "y", double.NaN);
        var bounds = Object(command, "hoverBounds");
        if (lease.Length is < 3 or > 96 || lease.Any(c => c is not (>= '0' and <= '9') and not '-') ||
            icon.Length is < 1 or > 64 || !ulong.TryParse(window, out var hwnd) || hwnd == 0 ||
            !KnownTrayVersion(version) || !double.IsFinite(x) || !double.IsFinite(y) || bounds.ValueKind != JsonValueKind.Object) return null;
        return new(source, lease, icon, (int)version, window, bounds.Clone(), x, y);
    }
    private bool TrayHoverSourceAlive(TrayHoverRequest request)
    {
        var window = new IntPtr(unchecked((long)ulong.Parse(request.Window)));
        TrayHoverWindowProcess(window, out var pid);
        return pid == renderer && TrayHoverWindowVisible(window);
    }
    private async Task ShellTrayHover(JsonElement command, bool enter)
    {
        var request = ReadTrayHover(command, "bar:" + Text(command, "hoverWindow"));
        if (request is null) return;
        if (enter)
        {
            var offered = Offered(Text(command, "id"));
            if (offered is not { } row || Text(row, "type") != "Tray" || !Flag(row, "enabled") ||
                Text(row, "nativeTrayId") != request.Icon || Number(row, "nativeTrayVersion", -1) != request.Version ||
                !TrayHoverSourceAlive(request)) return;
        }
        await DispatchTrayHover(request, enter);
    }
    private async Task PopupTrayHover(JsonElement arguments, JsonElement command, string token, bool enter)
    {
        var request = ReadTrayHover(command, "popup:" + token);
        if (request is null || Text(arguments, "iconId") != request.Icon) return;
        if (enter)
        {
            lock (currentGate)
            {
                if (currentToken != token || currentKind != "@magic/system-tray" || currentPanel is null) return;
                var row = currentPanel.Data["rows"]!.AsArray().Select(x => x!.AsObject()).FirstOrDefault(x => x["id"]?.GetValue<string>() == Text(command, "id"));
                if (row is null || row["control"]?.GetValue<string>() != "tray" || row["enabled"]?.GetValue<bool>() != true || row["nativeTrayId"]?.GetValue<string>() != request.Icon ||
                    row["nativeTrayVersion"]?.GetValue<double>() != request.Version) return;
            }
            if (!TrayHoverSourceAlive(request)) return;
        }
        await DispatchTrayHover(request, enter);
    }
    private async Task<JsonElement> SendTrayHover(TrayHoverRequest request, bool enter) =>
        await backend.Request("tray-action", new {
            iconId = request.Icon, action = enter ? "hover-enter" : "hover-leave", x = request.X, y = request.Y,
            hoverLease = request.Lease, hoverVersion = request.Version, hoverWindow = request.Window,
            hoverSourcePid = renderer, hoverBounds = request.Bounds
        }, stop.Token);
    private async Task DispatchTrayHover(TrayHoverRequest request, bool enter)
    {
        lock (trayHoverChanges)
        {
            if (enter) trayHoverDesired = request;
            else
            {
                if (!SameTrayHover(trayHoverDesired, request) && !SameTrayHover(trayHoverActive, request)) return;
                if (SameTrayHover(trayHoverDesired, request)) trayHoverDesired = null;
            }
        }
        bool held = false;
        try
        {
            await trayHoverTransport.WaitAsync(stop.Token); held = true;
            lock (trayHoverChanges)
                if (enter ? !SameTrayHover(trayHoverDesired, request) : !SameTrayHover(trayHoverActive, request)) return;
            // Hover is passive: neither adapter nor backend grants foreground.
            // The old capture DLL rejects the new verbs instead of clicking.
            var response = await SendTrayHover(request, enter);
            bool posted = Flag(response, "accepted");
            bool obsolete;
            lock (trayHoverChanges)
            {
                obsolete = enter && !SameTrayHover(trayHoverDesired, request);
                if (enter && !obsolete && posted) trayHoverActive = request;
                else if (!enter && SameTrayHover(trayHoverActive, request)) trayHoverActive = null;
                if (enter && !posted && SameTrayHover(trayHoverDesired, request)) trayHoverDesired = null;
            }
            // Record the dispatch result, never individual mouse moves. A posted
            // callback does not prove that a third-party window was displayed.
            string reason = Text(response, "reason", posted ? "callback-posted" : "rejected");
            log("independent_tray_hover_result", new { entering = enter, callbackPosted = posted,
                source = request.Source.StartsWith("bar:", StringComparison.Ordinal) ? "bar" : "popup",
                version = request.Version, superseded = obsolete, reason = reason.Length <= 64 ? reason : "rejected" });
            if (obsolete && posted && !stop.IsCancellationRequested)
                await SendTrayHover(request, false);
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            if (!stop.IsCancellationRequested) log("independent_tray_hover_unavailable", new { entering = enter,
                type = error.GetType().Name, hresult = error.HResult,
                errorCode = (error as NativeSystemRequestException)?.ErrorCode });
        }
        finally { if (held) trayHoverTransport.Release(); }
    }
    private void CancelTrayHoverSource(string source)
    {
        TrayHoverRequest? request;
        lock (trayHoverChanges)
            request = trayHoverDesired?.Source == source ? trayHoverDesired : trayHoverActive?.Source == source ? trayHoverActive : null;
        if (request is not null) _ = DispatchTrayHover(request, false);
    }
    private Task StopTrayHover()
    {
        // Release closes capture's hover before unhooking. Start no exchange
        // after stop.Cancel(); normal backend disposal owns this cleanup.
        lock (trayHoverChanges) { trayHoverDesired = trayHoverActive = null; }
        return Task.CompletedTask;
    }
    [DllImport("user32.dll", EntryPoint = "GetWindowThreadProcessId")]
    private static extern uint TrayHoverWindowProcess(IntPtr window, out uint pid);
    [DllImport("user32.dll", EntryPoint = "IsWindowVisible")]
    [return: MarshalAs(UnmanagedType.Bool)] private static extern bool TrayHoverWindowVisible(IntPtr window);
}
