using System.Text.Json;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private int desktopAuthorizationHint;

    // Called on the dispatcher after desktop handoff. The window helper also
    // serves Dock when Win+D is disabled or the keyboard service is unavailable.
    internal void StartAdministratorAccess(AppController controller, bool requestedBeforeEntrance)
    {
        var token = stop.Token;
        if (!deployment.Installed || !deployment.Continuous || !Environment.UserInteractive ||
            token.IsCancellationRequested || Volatile.Read(ref closing) != 0) return;

        void Refresh()
        {
            if (token.IsCancellationRequested || Volatile.Read(ref closing) != 0) return;
            var status = elevatedWindows.Access;
            if (status == WindowAccess.Ready) Interlocked.Exchange(ref desktopAuthorizationHint,0);
            controller.SetWindowAccess(status);
        }
        elevatedWindows.AccessChanged += () =>
        {
            if (!token.IsCancellationRequested && !ui.HasShutdownStarted)
                ui.InvokeAsync(Refresh);
        };
        controller.AuthorizeDesktopWindows = async () =>
        {
            if (token.IsCancellationRequested) return;
            log("window_helper_settings_requested",new { state=elevatedWindows.Access.ToString() });
            try { await Task.Run(() => elevatedWindows.Ensure(token),token); }
            catch (Exception e) when (e is not OutOfMemoryException &&
                (token.IsCancellationRequested || e.InnerException is System.ComponentModel.Win32Exception { NativeErrorCode: 1223 })) { }
            finally { Refresh(); }
        };
        if (deployment.Files.ContainsKey("MagicWindowAction.exe")) Refresh();
        else controller.SetWindowAccess(WindowAccess.Missing);
        if (!requestedBeforeEntrance) _ = RequestStartupAccess(controller,deployment,elevatedWindows,token);
    }

    internal static Task RequestStartupAccess(AppController controller, NativeSystemDeployment deployment,
        ElevatedWindowActions elevatedWindows, CancellationToken token)
    {
        return new AdministratorStartup().Begin(deployment.Installed && deployment.Continuous,
            controller.Store.ReadOnly, () => CommunityPreferences.TryLoad(controller.Root),
            ct => deployment.Files.ContainsKey("MagicWindowAction.exe")
                ? elevatedWindows.Ensure(ct, startup:true) : Task.CompletedTask,
            () => HonorPcManager.ServicesVisible,
            current => HonorPerformance.RequestAuthorization(current, startup:true), controller.Log, token);
    }
    private void ReceiveDesktopEvents(JsonElement update, ShortcutPreferences preferences)
    {
        // Start the transfer before refreshing tray/media providers. Never log
        // the raw request, image path, desktop IDs, input stamps or window title.
        if (update.TryGetProperty("winDMove", out var move))
            _ = TransferDesktop(move.Clone(), preferences);
        if (update.TryGetProperty("winDTrace", out var rows))
            log("desktop_shortcut", new { stages = rows, lost = update.TryGetProperty("winDLost", out var n) ? n.GetInt32() : 0 });
    }

    private async Task TransferDesktop(JsonElement move, ShortcutPreferences preferences)
    {
        string outcome = "declined", reason = "inactive";
        try
        {
            string? request = move.GetProperty("request").GetString();
            var clock = System.Diagnostics.Stopwatch.StartNew();
            if (preferences.WinD && preferences.ReservedDesktop != Guid.Empty &&
                Guid.TryParseExact(move.GetProperty("reserved").GetString(), "B", out var destination) &&
                destination == preferences.ReservedDesktop)
                (outcome,reason) = await elevatedWindows.TransferDesktop(move,stop.Token).ConfigureAwait(false);
            long helperMs=clock.ElapsedMilliseconds;
            var response = await backend.Request("window-action", new { action = "wind-result", request, outcome }, stop.Token)
                .ConfigureAwait(false);
            log("desktop_shortcut_helper", new { outcome, reason, helperMs, back = move.GetProperty("back").GetBoolean(),
                received = response.GetProperty("accepted").GetBoolean() });
            if (reason == "not_authorized" && Interlocked.Exchange(ref desktopAuthorizationHint,1) == 0)
                await send(new { type = "card-notice", title = "Win+D 需要窗口授权",
                    text = "此应用以管理员身份运行，请在设置 → 桌面 → 快捷键中为窗口助手授权后重试。" });
        }
        catch (Exception e) when (e is not OutOfMemoryException)
        {
            if (!stop.IsCancellationRequested)
                log("desktop_shortcut_helper_failed",new { outcome, reason, type=e.GetType().Name });
        }
    }
}
