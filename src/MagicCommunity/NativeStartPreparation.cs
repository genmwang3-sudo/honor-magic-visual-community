namespace MagicCommunity;

// One on-demand read, immutable cached results, generation-safe invalidation.
// Readers execute on the pool and never run under the caller's lock.
internal sealed class NativeStartPreparation<T> where T : class
{
    private readonly object gate = new();
    private Task<T>? pending;
    private T? cached;
    private long generation;
    internal T? Cached => Volatile.Read(ref cached);
    internal Task<T>? Pending { get { lock(gate) return pending; } }
    internal Task<T> Request(Func<CancellationToken,T> read, CancellationToken cancellation)
    {
        lock(gate)
        {
            if(pending is { IsCompleted: false }) return pending;
            long epoch=generation;
            return pending=Task.Run(() => {
                var result=read(cancellation);
                cancellation.ThrowIfCancellationRequested();
                lock(gate) if(epoch==generation) Volatile.Write(ref cached,result);
                return result;
            },cancellation);
        }
    }
    internal void Clear() { lock(gate){generation++;pending=null;Volatile.Write(ref cached,null);} }
}
