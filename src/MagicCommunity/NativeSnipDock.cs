namespace MagicCommunity;

// One acknowledgement per attempt. The renderer hides all Dock HWNDs first;
// Capture already calls DwmFlush before copying the composed desktop.
internal sealed class NativeSnipDock(Func<object,Task> send) : IDisposable
{
    private readonly string token=Guid.NewGuid().ToString("N");
    private int released;

    internal static async Task<IDisposable> Acquire(Func<object,Task> send,CancellationToken cancellation)
    {
        cancellation.ThrowIfCancellationRequested();
        var hold=new NativeSnipDock(send);
        using var ready=new EventWaitHandle(false,EventResetMode.ManualReset,
            @"Local\Magic.SnipDock."+hold.token,out bool created);
        if(!created)throw new InvalidOperationException("截图准备失败，请重试。");
        try
        {
            await send(new {type="snip-dock",hold.token,begin=true}).ConfigureAwait(false);
            int signal=await Task.Run(()=>WaitHandle.WaitAny([ready,cancellation.WaitHandle],1500)).ConfigureAwait(false);
            cancellation.ThrowIfCancellationRequested();
            if(signal!=0)throw new InvalidOperationException("底部应用栏尚未收起，未开始截图，请重试。");
            return hold;
        }
        catch {hold.Dispose();throw;}
    }
    public void Dispose()
    {
        if(Interlocked.Exchange(ref released,1)==0)_=Release();
    }
    private async Task Release()
    {
        try {await send(new {type="snip-dock",token,begin=false}).ConfigureAwait(false);}
        catch(OperationCanceledException) { }
        catch(ObjectDisposedException) { }
    }
}
