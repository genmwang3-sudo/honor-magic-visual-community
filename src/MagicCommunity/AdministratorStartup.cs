namespace MagicCommunity;

// Manual launch awaits this pass before the entrance. Logon schedules it after handoff.
// Never wait for either elevation dialog on the UI thread or in the hotkey path.
internal sealed class AdministratorStartup
{
    private int started;

    internal Task Begin(bool installedDesktop, bool readOnly, Func<CommunityPreferences?> load,
        Func<CancellationToken,Task> windows, Func<bool> honorVisible, Func<Func<bool>,bool> honor,
        Action<string,object> log, CancellationToken token)
    {
        if (!installedDesktop || readOnly || token.IsCancellationRequested ||
            Interlocked.Exchange(ref started,1) != 0) return Task.CompletedTask;
        return Task.Run(async () =>
        {
            try
            {
                if (token.IsCancellationRequested || load() is not {} settings) return;
                if (settings.RequestWindowAccessOnStartup)
                {
                    try { await windows(token).ConfigureAwait(false); }
                    catch (Exception e) when (e is not OutOfMemoryException && !token.IsCancellationRequested)
                    {
                        log("window_helper_startup_unavailable", new { reason = e.GetType().Name });
                    }
                }
                // Recheck login and user choice after a potentially long UAC wait.
                bool Current() => !token.IsCancellationRequested && honorVisible();
                if (!settings.RequestHonorAccessOnStartup || !Current() ||
                    load()?.RequestHonorAccessOnStartup != true || !Current()) return;
                var ready = honor(Current);
                if (Current()) log("honor_host_startup",new { ready });
            }
            catch (Exception e) when (e is not OutOfMemoryException)
            {
                if (!token.IsCancellationRequested)
                    log("administrator_startup_unavailable",new { reason = e.GetType().Name });
            }
        });
    }
}
