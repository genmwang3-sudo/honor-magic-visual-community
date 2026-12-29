using System.Text.Json;

namespace MagicCommunity;

// Device changes can race the panel refresh. The two optional sources are independent.
// A failed *read* may be repeated once. Never replay mixer commands or mask a broken IPC channel.
internal sealed class NativeMediaEndpoints(
    Func<string, object, CancellationToken, CancellationToken, Task<JsonElement>> request,
    Action<string, object> log)
{
    internal const int DeviceInvalidated = unchecked((int)0x88890004);
    private static readonly object Empty = new { };
    private int mixerFailure, inputFailure;

    internal async Task<NativeSystemPresentationSession.Published> Read(
        NativeSystemPresentationSession.Published snapshot, CancellationToken cancellation)
    {
        var providers = new Dictionary<string, JsonElement>(snapshot.Providers);
        // Keep a single async state machine on the normal refresh path.
        for (int source = 0; source < 2; ++source)
        {
            string topic = source == 0 ? "mixer" : "microphone";
            string operation = source == 0 ? "mixer-read" : "microphone-read";
            for (int attempt = 0; ; ++attempt)
            {
                cancellation.ThrowIfCancellationRequested();
                try
                {
                    providers[topic] = await request(operation, Empty, cancellation, default);
                    if (ClearFailure(topic))
                        log("media_endpoint_recovered", new { operation, retried = attempt != 0 });
                    break;
                }
                catch (NativeSystemRequestException error) when (error.Operation == operation)
                {
                    cancellation.ThrowIfCancellationRequested();
                    providers.Remove(topic);
                    bool retry = attempt == 0 && error.ErrorCode == DeviceInvalidated;
                    if (FirstFailure(topic))
                        log("media_endpoint_unavailable", new { operation, errorCode = error.ErrorCode, retry });
                    if (!retry) break;
                }
            }
        }
        return snapshot with { Providers = providers };
    }

    private bool FirstFailure(string topic) =>
        Interlocked.Exchange(ref (topic == "mixer" ? ref mixerFailure : ref inputFailure), 1) == 0;
    private bool ClearFailure(string topic) =>
        Interlocked.Exchange(ref (topic == "mixer" ? ref mixerFailure : ref inputFailure), 0) != 0;
}
