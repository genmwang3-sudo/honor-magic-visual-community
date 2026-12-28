using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows.Threading;

namespace MagicCommunity;

// Actual session command/projection and framed client, all backed by owned data.
// The uninitialized UI-session shell is never started or disposed as a product.
internal static class NativeNotificationClearTests
{
    private const BindingFlags Fields=BindingFlags.Instance|BindingFlags.Public|BindingFlags.NonPublic;
    private static JsonElement Json(object value)=>JsonSerializer.SerializeToElement(value);
    private static void Set(object owner,string key,object? value)=>owner.GetType().GetField(key,Fields)!.SetValue(owner,value);
    private static object? Get(object owner,string key)=>owner.GetType().GetField(key,Fields)!.GetValue(owner);
    private static async Task Invoke(object owner,string method,params object?[] args)
    {
        Task task;try{task=(Task)owner.GetType().GetMethod(method,Fields)!.Invoke(owner,args)!;}
        catch(TargetInvocationException e){throw e.InnerException??e;}
        await task;
    }
    private static JsonElement Provider(int count)=>Json(new{available=true,canClearAll=true,access="allowed",notifications=Enumerable.Range(1,count).Select(i=>new{
        id="notification:"+i+":"+(133000000000000000L+i),createdFileTime=(133000000000000000L+i).ToString(),appId="Owned.App",appName="Owned notification",text=new[]{"Owned bounded body "+i}})});

    private sealed class Backend:IAsyncDisposable
    {
        internal NativeSystemClient Client=null!;
        internal int Remaining;
        internal bool Accepted=true;
        internal readonly List<string> Calls=[];
        internal readonly TaskCompletionSource ClearStarted=new(TaskCreationOptions.RunContinuationsAsynchronously);
        internal readonly TaskCompletionSource ReleaseClear=new(TaskCreationOptions.RunContinuationsAsynchronously);
        internal bool HoldRead;
        internal readonly TaskCompletionSource ReadStarted=new(TaskCreationOptions.RunContinuationsAsynchronously);
        internal readonly TaskCompletionSource ReleaseRead=new(TaskCreationOptions.RunContinuationsAsynchronously);
        private readonly CancellationTokenSource stop=new();
        private NamedPipeServerStream pipe=null!;
        private Task work=Task.CompletedTask;
        internal static async Task<Backend> Connect()
        {
            var result=new Backend();string name="MagicOwnedNoticeClear-"+Guid.NewGuid().ToString("N");
            result.pipe=new(name,PipeDirection.InOut,1,PipeTransmissionMode.Byte,PipeOptions.Asynchronous|PipeOptions.CurrentUserOnly);
            result.Client=(NativeSystemClient)Activator.CreateInstance(typeof(NativeSystemClient),Fields,null,[Process.GetCurrentProcess(),name,null],null)!;
            using var deadline=new CancellationTokenSource(TimeSpan.FromSeconds(4));var ready=result.pipe.WaitForConnectionAsync(deadline.Token);
            try{await ((NamedPipeClientStream)Get(result.Client,"control")!).ConnectAsync(2000,deadline.Token);await ready;}
            catch{deadline.Cancel();try{await ready;}catch(OperationCanceledException){}result.pipe.Dispose();throw;}
            result.work=Task.Run(result.Pump);return result;
        }
        private async Task Pump()
        {
            try{while(!stop.IsCancellationRequested){
                byte[] header=new byte[4];await pipe.ReadExactlyAsync(header,stop.Token);int length=BitConverter.ToInt32(header);
                if(length is <1 or >1048576)throw new InvalidDataException("Owned frame exceeds bound");
                byte[] bytes=new byte[length];await pipe.ReadExactlyAsync(bytes,stop.Token);using var document=JsonDocument.Parse(bytes);var request=document.RootElement;
                string operation=request.GetProperty("operation").GetString()!;lock(Calls)Calls.Add(operation);object value;
                if(operation=="notifications-clear"){
                    if(!request.GetProperty("arguments").GetProperty("confirmed").GetBoolean())throw new InvalidDataException("Missing clear consent");
                    ClearStarted.TrySetResult();await ReleaseClear.Task.WaitAsync(stop.Token);
                    value=new{accepted=Accepted,remaining=Accepted?0:Remaining,removed=256-Remaining,errorCode=Accepted?0:unchecked((int)0x80004005)};
                }
                else if(operation=="notifications-read"){
                    value=HoldRead?Provider(256):Provider(Remaining);
                    if(HoldRead){HoldRead=false;ReadStarted.TrySetResult();await ReleaseRead.Task.WaitAsync(stop.Token);}
                }
                else throw new InvalidDataException("Unexpected owned request: "+operation);
                byte[] reply=JsonSerializer.SerializeToUtf8Bytes(new{protocol=NativeSystemClient.Protocol,id=request.GetProperty("id").GetString(),ok=true,result=value});
                await pipe.WriteAsync(BitConverter.GetBytes(reply.Length),stop.Token);await pipe.WriteAsync(reply,stop.Token);await pipe.FlushAsync(stop.Token);
            }}catch(OperationCanceledException)when(stop.IsCancellationRequested){}
        }
        public async ValueTask DisposeAsync()
        {
            ReleaseClear.TrySetResult();ReleaseRead.TrySetResult();stop.Cancel();try{await work.WaitAsync(TimeSpan.FromSeconds(3));}catch(OperationCanceledException){}
            pipe.Dispose();foreach(string key in new[]{"control","events","urgent","wifi","bluetooth","controlGate","eventGate","lifetime"})((IDisposable)Get(Client,key)!).Dispose();
            stop.Dispose(); // Never DisposeAsync on Client: its child identity is this process.
        }
    }
    private sealed class Fixture:IDisposable
    {
        internal readonly NativeSystemUiSession Session;
        internal readonly List<JsonElement> Packets=[];
        internal readonly CancellationTokenSource Stop=new();
        internal readonly CompositionPopupSession Popups;
        internal Action<JsonElement>? OnPacket;
        internal bool Healthy=true;
        internal readonly TaskCompletionSource BusyAck=new(TaskCreationOptions.RunContinuationsAsynchronously);
        internal const string Token="owned-notification-token";
        internal Fixture(Backend backend,string root,int count)
        {
            var state=new NativeSystemPresentationSession.Published(Json(new{}),Json(new{}),new Dictionary<string,JsonElement>{{"notifications",Provider(count)}});
            var presentation=(NativeSystemPresentationSession)RuntimeHelpers.GetUninitializedObject(typeof(NativeSystemPresentationSession));Set(presentation,"published",state);
            Popups=new(root,["@magic/notifications"],Dispatcher.CurrentDispatcher,value=>{
                var packet=Json(value);Packets.Add(packet);
                if(packet.GetProperty("data").TryGetProperty("notificationClearing",out _))BusyAck.TrySetResult();
                OnPacket?.Invoke(packet);return Task.CompletedTask;
            },()=>Healthy);
            var receiptType=typeof(CompositionPopupSession).GetNestedType("Receipt",BindingFlags.NonPublic)!;
            var receipt=Activator.CreateInstance(receiptType,[Token,"@magic/notifications"])!;Set(Popups,"current",receipt);
            Session=(NativeSystemUiSession)RuntimeHelpers.GetUninitializedObject(typeof(NativeSystemUiSession));
            Set(Session,"currentGate",new object());Set(Session,"captureGate",new object());Set(Session,"backend",backend.Client);Set(Session,"popups",Popups);Set(Session,"presentation",presentation);
            Set(Session,"stop",Stop);Set(Session,"ui",Dispatcher.CurrentDispatcher);Set(Session,"log",new Action<string,object>((_,_)=>{}));
            Set(Session,"currentToken",Token);Set(Session,"currentKind","@magic/notifications");Set(Session,"currentPanel",NativeSystemPanel.Build("@magic/notifications",state));
            Set(Session,"captureNotices",new NativeCaptureNotices());Set(Session,"capturePending",new NativeCaptureQueue());Set(Session,"capturePreviewPending",new NativeCaptureQueue());
            Set(Session,"captureOffers",Array.Empty<NativeCaptureNotices.Offer>());Set(Session,"captureIds",Array.Empty<string>());Set(Session,"captureCollect",Task.CompletedTask);
        }
        internal Task Clear()=>Invoke(Session,"PanelCommand",new NativeSystemPanel.Command("notifications-clear",new JsonObject{["confirmed"]=true}),Json(new{}),Token);
        internal Task Refresh()=>Invoke(Session,"RefreshNotificationPanel",Token,null);
        internal bool BusyVisible=>Packets.Any(p=>p.TryGetProperty("data",out var data)&&data.TryGetProperty("notificationClearing",out var busy)&&busy.ValueKind==JsonValueKind.True&&
            NativeSystemPanel.Array(data,"rows").Any(row=>NativeSystemPanel.Text(row,"id")=="clear"&&!NativeSystemPanel.Flag(row,"enabled"))&&
            NativeSystemPanel.Array(data,"rows").Where(row=>NativeSystemPanel.Text(row,"id").StartsWith("dismiss:",StringComparison.Ordinal)).All(row=>!NativeSystemPanel.Flag(row,"enabled")));
        internal int NoticeCount=>((NativeSystemPanel)Get(Session,"currentPanel")!).Data["rows"]!.AsArray().Count(row=>row!["id"]!.GetValue<string>().StartsWith("notification:",StringComparison.Ordinal));
        internal NativeCaptureNotices History=>(NativeCaptureNotices)Get(Session,"captureNotices")!;
        internal void Captures(int count,string prefix="old")
        {
            var created=DateTime.UtcNow.AddMinutes(-1);History.Collect(Enumerable.Range(0,count).Select(i=>new NativeCaptureNotices.Offer(prefix+i,created.AddTicks(i))).ToArray(),default,_=>null);
            History.Attach((NativeSystemPanel)Get(Session,"currentPanel")!);
        }
        public void Dispose(){Stop.Cancel();Popups.Dispose();Stop.Dispose();}
    }
    internal static async Task Run(string directory,Action<string,bool> check)
    {
        NativeHandoffParagraphTests.RequireInactiveDesktop();Directory.CreateDirectory(directory);var timing=new List<object>();
        foreach(int count in new[]{0,32,256}){
            await using var backend=await Backend.Connect();using var fixture=new Fixture(backend,directory,count);var clock=Stopwatch.StartNew();
            var before=Json(((NativeSystemPanel)Get(fixture.Session,"currentPanel")!).Data);
            var clear=fixture.Clear();await backend.ClearStarted.Task.WaitAsync(TimeSpan.FromSeconds(3));double clearSentMs=clock.Elapsed.TotalMilliseconds;
            check("clear presents bounded busy feedback before backend returns "+count,fixture.BusyVisible);
            var refreshes=Enumerable.Range(0,64).Select(_=>fixture.Refresh()).ToArray();
            check("provider and capture refresh burst completes without queuing during clear "+count,refreshes.All(task=>task.IsCompletedSuccessfully));
            backend.ReleaseClear.TrySetResult();await clear.WaitAsync(TimeSpan.FromSeconds(8));await Task.WhenAll(refreshes).WaitAsync(TimeSpan.FromSeconds(8));
            check("one clear and one fresh read for whole batch "+count,backend.Calls.SequenceEqual(new[]{"notifications-clear","notifications-read"}));
            check("ordinary rows never rebuild from stale presentation after clear "+count,fixture.NoticeCount==0);
            check("busy scope is released after final actual-state projection "+count,Get(fixture.Session,"notificationClearingToken") is null&&!fixture.Packets.Last().GetProperty("data").TryGetProperty("notificationClearing",out _));
            check("busy and committed panels remain within row and transport limits "+count,fixture.Packets.All(p=>p.GetRawText().Length<196608&&p.GetProperty("data").GetProperty("rows").GetArrayLength()<=192));
            timing.Add(new{count,refreshBurst=64,clearSentMs,totalMs=clock.Elapsed.TotalMilliseconds,calls=backend.Calls.ToArray(),popupUpdates=fixture.Packets.Count,busyBeforeReply=fixture.BusyVisible});
            if(count==256)File.WriteAllText(Path.Combine(directory,"native-panels.json"),JsonSerializer.Serialize(new{token=Fixture.Token,before,updates=fixture.Packets}));
        }
        {
            await using var backend=await Backend.Connect();backend.Accepted=false;backend.Remaining=5;using var fixture=new Fixture(backend,directory,256);
            fixture.Captures(32);
            bool rejected=false;int? errorCode=null;var clear=fixture.Clear();await backend.ClearStarted.Task.WaitAsync(TimeSpan.FromSeconds(3));backend.ReleaseClear.TrySetResult();
            try{await clear;}catch(NativeSystemRequestException e){rejected=true;errorCode=e.ErrorCode;}
            check("partial clear reports failure and rebuilds actual remaining rows",rejected&&fixture.NoticeCount==37&&fixture.History.HistoryUsage.Count==32);
            check("partial failure retains the actual backend HRESULT",errorCode==unchecked((int)0x80004005));
            check("partial failure still has exactly one fresh actual read",backend.Calls.SequenceEqual(new[]{"notifications-clear","notifications-read"}));
        }
        {
            await using var backend=await Backend.Connect();using var fixture=new Fixture(backend,directory,256);var clear=fixture.Clear();
            await backend.ClearStarted.Task.WaitAsync(TimeSpan.FromSeconds(3));int before=fixture.Packets.Count;Set(fixture.Session,"currentToken","replacement-token");Set(fixture.Session,"currentKind","@magic/media-popup");
            backend.ReleaseClear.TrySetResult();await clear;
            check("late clear cannot update a replaced panel or restore its old token",fixture.Packets.Count==before);
        }
        {
            await using var backend=await Backend.Connect();using var fixture=new Fixture(backend,directory,256);backend.HoldRead=true;
            var prior=fixture.Refresh();await backend.ReadStarted.Task.WaitAsync(TimeSpan.FromSeconds(3));var clear=fixture.Clear();
            // Wait for the actual send receipt, not an arbitrary Dispatcher yield:
            // Update has two dispatcher stages before its send callback.
            await fixture.BusyAck.Task.WaitAsync(TimeSpan.FromSeconds(3));
            int busy=fixture.Packets.FindIndex(p=>p.GetProperty("data").TryGetProperty("notificationClearing",out _));
            backend.ReleaseRead.TrySetResult();await prior;await backend.ClearStarted.Task.WaitAsync(TimeSpan.FromSeconds(3));
            check("a read started before clear cannot overwrite its busy epoch",busy>=0&&fixture.Packets.Count==busy+1);
            backend.ReleaseClear.TrySetResult();await clear;
            check("fresh clear result wins the stale in-flight read",fixture.NoticeCount==0&&backend.Calls.SequenceEqual(new[]{"notifications-read","notifications-clear","notifications-read"}));
        }
        {
            await using var backend=await Backend.Connect();using var fixture=new Fixture(backend,directory,256);fixture.Captures(32);var clear=fixture.Clear();
            await backend.ClearStarted.Task.WaitAsync(TimeSpan.FromSeconds(3));var duplicate=fixture.Clear();
            check("duplicate clear is bounded while the same action is in flight",duplicate.IsCompletedSuccessfully&&backend.Calls.Count==1);
            fixture.Captures(1,"new");backend.ReleaseClear.TrySetResult();await clear;
            check("capture arriving after the clear snapshot retains its own identity",fixture.History.HistoryUsage.Count==1&&fixture.NoticeCount==1);
        }
        foreach(bool cancel in new[]{false,true}){
            await using var backend=await Backend.Connect();using var fixture=new Fixture(backend,directory,256);
            fixture.OnPacket=p=>{if(p.GetProperty("data").TryGetProperty("notificationClearing",out _)){
                if(cancel)fixture.Stop.Cancel();else{Set(fixture.Session,"currentToken","new-token");Set(fixture.Session,"currentKind","@magic/media-popup");}
            }};
            await fixture.Clear();check("ownership and cancellation are rechecked after feedback ack "+cancel,backend.Calls.Count==0&&Get(fixture.Session,"notificationClearingToken") is null);
        }
        {
            await using var backend=await Backend.Connect();using var fixture=new Fixture(backend,directory,256);fixture.Healthy=false;
            await fixture.Clear();check("rejected popup busy receipt cannot start backend clear",backend.Calls.Count==0&&fixture.Packets.Count==0&&Get(fixture.Session,"notificationClearingToken") is null);
        }
        File.WriteAllText(Path.Combine(directory,"timings.json"),JsonSerializer.Serialize(timing,new JsonSerializerOptions{WriteIndented=true}));
    }
}
