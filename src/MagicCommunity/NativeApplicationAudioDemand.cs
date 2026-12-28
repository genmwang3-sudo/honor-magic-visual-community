namespace MagicCommunity;

// A coalesced edge, not a per-projection Task.Run. Failure retries require a
// new demand edge or explicit user retry. No timer and no idle worker.
internal sealed class NativeApplicationAudioDemand
{
    private readonly object gate = new();
    private readonly Func<bool, Task> apply;
    private readonly Action<Exception> failed;
    private bool wanted;
    private long revision, workers;
    private Task? work;
    internal NativeApplicationAudioDemand(Func<bool, Task> apply, Action<Exception> failed)
    { this.apply = apply; this.failed = failed; }
    internal long Workers { get { lock (gate) return workers; } }
    internal Task Set(bool next, bool retry = false)
    {
        lock (gate) {
            if (next == wanted && !retry) return work ?? Task.CompletedTask;
            wanted = next; ++revision;
            if (work is null) { ++workers; work = Task.Run(Run); }
            return work;
        }
    }
    private async Task Run()
    {
        while (true) {
            bool next; long stamp;
            lock (gate) { next = wanted; stamp = revision; }
            try { await apply(next); }
            catch (Exception error) when (error is not OutOfMemoryException) { failed(error); }
            lock (gate) { if (stamp == revision) { work = null; return; } }
        }
    }
}
