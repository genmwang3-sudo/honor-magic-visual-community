using System.Windows.Threading;

namespace MagicCommunity;

public sealed partial class CompositionDesktopRuntime
{
    private bool appearancePreferencesQueued;

    private void AppearancePreferencesChanged(string root)
    {
        if (disposed || !connected || !StringComparer.OrdinalIgnoreCase.Equals(root, controller.Root) ||
            ui.HasShutdownStarted) return;
        if (!ui.CheckAccess())
        {
            _ = ui.BeginInvoke(new Action(() => AppearancePreferencesChanged(root)));
            return;
        }
        if (appearancePreferencesQueued) return;
        appearancePreferencesQueued = true;
        _ = ui.BeginInvoke(DispatcherPriority.Background, new Action(async () =>
        {
            appearancePreferencesQueued = false;
            if (disposed || !connected || stop.IsCancellationRequested) return;
            try
            {
                // Same normalized source as initial/state Snapshot.preferences.
                // This narrow packet is independent of deferred card/topology replies.
                await Send(new { type = "preferences", preferences = InterconnectPreferences() });
            }
            catch (Exception error) when (error is not OutOfMemoryException)
            {
                if (!disposed) controller.Log("composition_preferences_error", new { type = error.GetType().Name });
            }
        }));
    }
}
