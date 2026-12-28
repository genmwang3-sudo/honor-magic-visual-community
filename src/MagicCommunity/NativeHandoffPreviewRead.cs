namespace MagicCommunity;

// One serial desktop hover read, bounded across both queueing and decoding.
// Actual decode ownership remains with the shared 1-worker/2-waiter cache.
internal sealed class NativeHandoffPreviewRead
{
    internal const int BudgetMilliseconds=4000;
    private readonly SemaphoreSlim lane=new(1,1);
    internal async Task<NativeHandoffAttachmentCache.Preview?> Read(
        Func<CancellationToken,Task<NativeHandoffAttachmentCache.Preview?>> read,CancellationToken cancel)
    {
        using var deadline=CancellationTokenSource.CreateLinkedTokenSource(cancel);deadline.CancelAfter(BudgetMilliseconds);
        bool entered=false;
        try{await lane.WaitAsync(deadline.Token).ConfigureAwait(false);entered=true;return await read(deadline.Token).WaitAsync(deadline.Token).ConfigureAwait(false);}
        catch(OperationCanceledException)when(!cancel.IsCancellationRequested){return null;}
        finally{if(entered)lane.Release();}
    }
}
