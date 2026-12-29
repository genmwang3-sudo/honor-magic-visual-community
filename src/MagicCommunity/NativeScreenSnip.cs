namespace MagicCommunity;

// Pure ordering contract. Capture/overlay work is injected, never a system URI.
internal static class NativeScreenSnip
{
    internal static async Task<bool> Open(Func<Task<bool>> closeOfferedPanel,
        Func<CancellationToken,Task<bool>> start,CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        if(!await closeOfferedPanel())return false;
        cancellation.ThrowIfCancellationRequested();
        return await start(cancellation);
    }
    internal static async Task<bool> WaitHidden(Func<Task<(bool Current,bool Visible)>> sample,
        CancellationToken cancellation,Func<int,CancellationToken,Task>? delay=null)
    {
        delay??=Task.Delay;
        for(int n=0;n<32;n++)
        {
            cancellation.ThrowIfCancellationRequested();
            var state=await sample();
            if(!state.Current)return false;
            if(!state.Visible)return true;
            await delay(16,cancellation);
        }
        throw new InvalidOperationException("控制中心尚未收起，未开始截图，请重试。");
    }
}
