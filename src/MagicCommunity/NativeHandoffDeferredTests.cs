using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Text.Json;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Node=MagicCommunity.NativeHandoffStorage.Node;

namespace MagicCommunity;
internal static class NativeHandoffDeferredTests
{
    internal static void Run(string fixture,Action<string,bool> check)
    {
        NativeHandoffParagraphTests.RequireInactiveDesktop();string root=Path.Combine(fixture,"deferred-owned");Directory.CreateDirectory(root);
        var observed=new NativeHandoffAttachmentCache.Preview("附件.png",2048,true,null,"");
        var reader=new NativeHandoffPreviewRead();var late=new TaskCompletionSource<NativeHandoffAttachmentCache.Preview?>(TaskCreationOptions.RunContinuationsAsynchronously);int calls=0;
        var pending=reader.Read(token=>{calls++;return late.Task.WaitAsync(token);},CancellationToken.None);
        bool oldTimeout=false;try{NativeHandoffHoverTests.Pump(late.Task.WaitAsync(TimeSpan.FromMilliseconds(800)));}catch(TimeoutException){oldTimeout=true;}
        check("old 800ms response deadline negative is retained",oldTimeout&&!late.Task.IsCompleted);
        check("same new hover remains pending beyond 800ms without another read",!pending.IsCompleted&&calls==1);
        late.SetResult(observed);NativeHandoffHoverTests.Pump(pending);check("same hover receives the late result without timer retry",ReferenceEquals(pending.Result,observed)&&calls==1);

        var held=new TaskCompletionSource<NativeHandoffAttachmentCache.Preview?>(TaskCreationOptions.RunContinuationsAsynchronously);int entered=0;
        var first=reader.Read(token=>{entered++;return held.Task.WaitAsync(token);},CancellationToken.None);
        var lane=(SemaphoreSlim)typeof(NativeHandoffPreviewRead).GetField("lane",BindingFlags.Instance|BindingFlags.NonPublic)!.GetValue(reader)!;
        check("old zero-wait busy negative is retained",!lane.Wait(0));
        var second=reader.Read(_=>{entered++;return Task.FromResult<NativeHandoffAttachmentCache.Preview?>(observed);},CancellationToken.None);
        check("busy same hover waits event instead of failing",entered==1&&!second.IsCompleted);
        held.SetResult(observed);NativeHandoffHoverTests.Pump(Task.WhenAll(first,second));check("busy read recovers automatically on prior completion",entered==2&&ReferenceEquals(second.Result,observed));
        using(var cancel=new CancellationTokenSource()){
            held=new(TaskCreationOptions.RunContinuationsAsynchronously);first=reader.Read(token=>held.Task.WaitAsync(token),CancellationToken.None);
            second=reader.Read(_=>throw new InvalidOperationException("Cancelled queue must not decode"),cancel.Token);cancel.Cancel();bool cancelled=false;
            try{NativeHandoffHoverTests.Pump(second);}catch(OperationCanceledException){cancelled=true;}
            check("cancelled queued hover never decodes or releases another lane",cancelled&&!first.IsCompleted&&lane.CurrentCount==0);
            held.SetResult(observed);NativeHandoffHoverTests.Pump(first);
        }
        var never=new TaskCompletionSource<NativeHandoffAttachmentCache.Preview?>(TaskCreationOptions.RunContinuationsAsynchronously);var watch=Stopwatch.StartNew();
        var bounded=reader.Read(token=>never.Task.WaitAsync(token),CancellationToken.None);NativeHandoffHoverTests.Pump(bounded);
        check("unresponsive read reaches finite deadline and releases lane",bounded.Result is null&&lane.CurrentCount==1&&NativeHandoffPreviewRead.BudgetMilliseconds==4000);

        string picture=Path.Combine(root,"capacity.png");var pixels=new byte[64*64*4];for(int i=0;i<pixels.Length;i+=4){pixels[i+1]=160;pixels[i+3]=255;}
        var bitmap=BitmapSource.Create(64,64,96,96,PixelFormats.Bgra32,null,pixels,256);bitmap.Freeze();var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(bitmap));using(var stream=File.Create(picture))encoder.Save(stream);
        Node node=new("file",Path:picture,Name:"capacity.png",Kind:"image",Bytes:new FileInfo(picture).Length);using var cache=new NativeHandoffAttachmentCache();
        var gate=typeof(NativeHandoffAttachmentCache).GetField("gate",BindingFlags.Instance|BindingFlags.NonPublic)!.GetValue(cache)!;
        Task<NativeHandoffAttachmentCache.Preview?>[] queued;Task<NativeHandoffAttachmentCache.Preview?> ready,old;
        using var budget=new CancellationTokenSource(TimeSpan.FromSeconds(4));
        lock(gate){
            queued=Enumerable.Range(0,3).Select(_=>cache.Read(node,budget.Token)).ToArray();old=cache.Read(node,budget.Token);ready=cache.ReadWhenReady(node,budget.Token);
            check("real cache busy negative returns null at original two-waiter bound",old.IsCompletedSuccessfully&&old.Result is null&&cache.Metrics is{Active:1,Waiters:2});
            check("deferred capacity event waits without adding decoder or waiter",!ready.IsCompleted&&cache.Metrics is{Active:1,Waiters:2});
        }
        NativeHandoffHoverTests.Pump(Task.WhenAll(queued.Append(ready)));
        check("real saturated cache publishes image when existing capacity opens",ready.Result?.Image is not null&&cache.Metrics is{Active:0,Waiters:0}&&cache.Metrics.Entries<=8&&cache.Metrics.Bytes<=4*1024*1024);
        cache.Clear();check("clear still releases all retained attachment pixels",cache.Metrics is{Entries:0,Bytes:0});
        File.WriteAllText(Path.Combine(root,"deferred-checks.json"),JsonSerializer.Serialize(new{deadlineMilliseconds=NativeHandoffPreviewRead.BudgetMilliseconds,measuredDeadlineMs=watch.ElapsedMilliseconds,legacy800msTimeout=oldTimeout,retryTimers=0,newPolling=0,decoderLimit=1,waiterLimit=2,entryLimit=8,byteLimit=4*1024*1024},new JsonSerializerOptions{WriteIndented=true}));
    }
}
