using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private readonly SemaphoreSlim inputHintChanges = new(1, 1);
    private bool? inputHintPreference;
    private (bool Enabled, long Revision)? inputHintMaster;

    // Called from the normal UI-session constructor, before Initialize/Pump.
    private bool InitialInputFeedbackDemand(bool master = true)
    {
        bool wanted = master && notificationHints.Committed.InputMethod;
        inputHintPreference = wanted;
        inputHintMaster = (master, -1);
        return wanted;
    }
    private static (bool Enabled, long Revision) ReadInputFeedbackMaster(JsonObject projected)
    {
        bool enabled = true; long revision = -1;
        if (projected["flyouts"] is JsonObject flyouts && flyouts["enabled"] is JsonValue flag && flag.TryGetValue<bool>(out var value)) enabled = value;
        if (projected["configurationRevision"] is JsonValue number)
        {
            if (number.TryGetValue<long>(out var integer)) revision = integer;
            else if (number.TryGetValue<double>(out var real) && double.IsFinite(real) && real >= 0 && real < long.MaxValue && real == Math.Truncate(real)) revision = (long)real;
        }
        return (enabled, revision);
    }
    private (bool Enabled, long Revision) CurrentInputFeedbackMaster()
    {
        var view = CurrentView; var flyouts = Object(view, "flyouts");
        bool master = flyouts.ValueKind != JsonValueKind.Object || !flyouts.TryGetProperty("enabled", out var flag) || flag.ValueKind != JsonValueKind.False;
        long revision = view.ValueKind == JsonValueKind.Object && view.TryGetProperty("configurationRevision", out var number) && number.TryGetInt64(out var value) ? value : -1;
        return (master, revision);
    }
    // Publish supplies the new projection's two scalars. Never clone/retain a
    // large view, and never let an older configuration reverse newer demand.
    private async Task SyncInputFeedbackDemand(CancellationToken cancellation, (bool Enabled, long Revision)? projectedMaster = null)
    {
        await inputHintChanges.WaitAsync(cancellation);
        try
        {
            var candidate = projectedMaster ?? CurrentInputFeedbackMaster();
            if (inputHintMaster is not { } prior || candidate.Revision >= prior.Revision) inputHintMaster = candidate;
            for (;;)
            {
                bool wanted = inputHintMaster.Value.Enabled && notificationHints.Committed.InputMethod;
                if (inputHintPreference == wanted) return;
                await presentation.SetInputFeedbackDemand(wanted, cancellation);
                inputHintPreference = wanted;
                // A settings toggle may commit while the backend was replying.
                // Reconcile that actual latest preference, not the captured one.
                var current = CurrentInputFeedbackMaster();
                if (current.Revision > inputHintMaster.Value.Revision) inputHintMaster = current;
            }
        }
        catch (Exception error) when (error is not OutOfMemoryException && !cancellation.IsCancellationRequested)
        {
            log("input_hint_subscription_unavailable", new { type = error.GetType().Name });
        }
        finally { inputHintChanges.Release(); }
    }
}
