using System.Text.Json;

namespace MagicCommunity;

// One on-demand subscription on the already-owned backend. No worker timer,
// microphone capture, global hook, media-key synthesis or transport fallback.
internal sealed class NativeApplicationAudioObserver : IAsyncDisposable
{
    private readonly Func<string, object, CancellationToken, Task<JsonElement>> request;
    private readonly Action changed;
    private readonly Action<string, object>? log;
    private readonly SemaphoreSlim io = new(1, 1);
    private readonly object gate = new();
    private JsonElement state;
    private bool wanted, subscribed, disposed;
    private long epoch, revision;
    internal NativeApplicationAudioObserver(Func<string, object, CancellationToken, Task<JsonElement>> request, Action changed, Action<string, object>? log = null)
    { this.request = request; this.changed = changed; this.log = log; }
    internal JsonElement State { get { lock (gate) return state; } }
    internal (JsonElement State, long Revision) Snapshot { get { lock (gate) return (state, revision); } }
    internal bool Wanted { get { lock (gate) return wanted; } }
    internal object Diagnostics { get { lock (gate) return new { wanted, subscribed, disposed, epoch, polling = false }; } }
    internal async Task Demand(bool enabled, CancellationToken cancellation)
    {
        long stamp;
        lock (gate) { if (disposed) return; if (wanted == enabled && subscribed == enabled) return; wanted = enabled; stamp = ++epoch; if (!enabled) { state = default; ++revision; } }
        await io.WaitAsync(cancellation);
        try {
            lock (gate) if (disposed || stamp != epoch) return;
            var receipt = await request("application-audio-subscribe", new { enabled }, cancellation);
            bool attached = NativeApplicationAudio.Flag(receipt, "subscribed");
            lock (gate) { if (disposed || stamp != epoch) return; subscribed = attached; }
            if (!enabled && attached) log?.Invoke("application_audio_release_unconfirmed", new { reason = "backend-still-subscribed" });
            if (enabled && attached) await Read(stamp, cancellation);
        }
        catch (Exception error) when (error is not OutOfMemoryException && error is not OperationCanceledException) {
            lock (gate) if (!disposed && stamp == epoch) { state = default; ++revision; }
            log?.Invoke("application_audio_subscription_unavailable", new { type = error.GetType().Name });
        }
        finally { io.Release(); changed(); }
    }
    private async Task Read(long stamp, CancellationToken cancellation)
    {
        var value = await request("application-audio-read", new { }, cancellation);
        lock (gate) if (!disposed && wanted && stamp == epoch) { state = value.Clone(); ++revision; }
    }
    internal async Task Refresh(CancellationToken cancellation)
    {
        long stamp; lock (gate) { if (disposed || !wanted || !subscribed) return; stamp = epoch; }
        await io.WaitAsync(cancellation);
        try { lock (gate) if (disposed || !wanted || stamp != epoch) return; await Read(stamp, cancellation); }
        catch (Exception error) when (error is not OutOfMemoryException && error is not OperationCanceledException) {
            lock (gate) if (!disposed && stamp == epoch) { state = default; ++revision; }
            log?.Invoke("application_audio_read_unavailable", new { type = error.GetType().Name });
        }
        finally { io.Release(); }
    }
    public async ValueTask DisposeAsync()
    {
        lock (gate) { if (disposed) return; disposed = true; wanted = false; ++epoch; state = default; ++revision; }
        using var bound = new CancellationTokenSource(TimeSpan.FromSeconds(3));
        bool entered = false;
        try {
            await io.WaitAsync(bound.Token); entered = true;
            var receipt = await request("application-audio-subscribe", new { enabled = false }, bound.Token);
            lock (gate) subscribed = NativeApplicationAudio.Flag(receipt, "subscribed");
            if (subscribed) log?.Invoke("application_audio_release_unconfirmed", new { reason = "backend-still-subscribed" });
        }
        catch (Exception error) when (error is not OutOfMemoryException) { log?.Invoke("application_audio_release_unconfirmed", new { type = error.GetType().Name }); }
        finally { if (entered) io.Release(); }
    }
}
