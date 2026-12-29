using System.Diagnostics;
using System.IO.Pipes;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;
using MagicCommunity;

internal static class InputCapsSessionChecks
{
    private const BindingFlags Fields=BindingFlags.Instance|BindingFlags.NonPublic;
    private static JsonElement Json(object value)=>JsonSerializer.SerializeToElement(value);
    private sealed class Backend:IAsyncDisposable
    {
        internal readonly NativeSystemClient Client;
        internal readonly JsonObject Configuration=NativeSystemBarDefaults.CreateInstalledConfiguration(false);
        internal JsonElement Input=Sample(false);
        internal string[] Topics=["input"];
        internal string[] HeldTopics=[];
        internal int InputReads,InputWakeCount,NextRequests,WakeReplyDelayMs;internal bool InputSubscribed,HoldNext,HoldSecondNext,RejectWake;
        internal TaskCompletionSource NextWaiting=new(TaskCreationOptions.RunContinuationsAsynchronously),ReleaseNext=new(TaskCreationOptions.RunContinuationsAsynchronously);
        internal readonly TaskCompletionSource SecondWaiting=new(TaskCreationOptions.RunContinuationsAsynchronously),ReleaseSecond=new(TaskCreationOptions.RunContinuationsAsynchronously);
        internal readonly List<bool> Subscriptions=[];
        private readonly CancellationTokenSource stop=new();
        private readonly NamedPipeServerStream control,events,urgent;
        private Task[] work=[];private long revision=1;
        private object Field(string key)=>typeof(NativeSystemClient).GetField(key,Fields)!.GetValue(Client)!;
        private Backend(string name)
        {
            NamedPipeServerStream Pipe(string suffix)=>new(name+suffix,PipeDirection.InOut,1,PipeTransmissionMode.Byte,PipeOptions.Asynchronous|PipeOptions.CurrentUserOnly);
            control=Pipe("");events=Pipe("-events");urgent=Pipe("-urgent");
            Client=(NativeSystemClient)Activator.CreateInstance(typeof(NativeSystemClient),Fields,null,[Process.GetCurrentProcess(),name,null],null)!;
            foreach(string surface in new[]{"toolbar","dock"})foreach(string section in new[]{"left","center","right"})Configuration[surface]!["sections"]![section]=new JsonArray();
            if(Configuration["dock"]!["appearance"] is not JsonObject)Configuration["dock"]!["appearance"]=new JsonObject();
            Configuration["dock"]!["appearance"]!["enabled"]=false;Configuration["revision"]=1;
        }
        internal static async Task<Backend> Connect()
        {
            var result=new Backend("MagicOwnedCaps-"+Guid.NewGuid().ToString("N"));
            foreach(var (server,key) in new[]{(result.control,"control"),(result.events,"events")}){
                var ready=server.WaitForConnectionAsync();await ((NamedPipeClientStream)result.Field(key)).ConnectAsync(2000);await ready.WaitAsync(TimeSpan.FromSeconds(3));
            }
            result.work=[result.Pump(result.control,false),result.Pump(result.events,false),result.Pump(result.urgent,true)];return result;
        }
        private object Snapshot()=>new{protocol=NativeSystemClient.Protocol,revision,windows=Array.Empty<object>(),displays=Array.Empty<object>(),inputForegroundWindow="20",displayEpoch=1};
        private async Task Pump(NamedPipeServerStream pipe,bool connect)
        {
            try{
                if(connect)await pipe.WaitForConnectionAsync(stop.Token);
                while(!stop.IsCancellationRequested){
                    byte[] header=new byte[4];await pipe.ReadExactlyAsync(header,stop.Token);int count=BitConverter.ToInt32(header);if(count is <1 or >1048576)throw new InvalidDataException("Owned input frame bound");
                    byte[] body=new byte[count];await pipe.ReadExactlyAsync(body,stop.Token);var packet=JsonSerializer.Deserialize<JsonElement>(body);string op=packet.GetProperty("operation").GetString()!;object value;
                    switch(op){
                        case "configuration-read":value=new{present=true,configuration=Configuration};break;
                        case "configuration-launch-targets":value=new{targets=Array.Empty<object>()};break;
                        case "subscribe":InputSubscribed=packet.GetProperty("arguments").GetProperty("input").GetBoolean();Subscriptions.Add(InputSubscribed);value=new{accepted=true};break;
                        case "unsubscribe":InputSubscribed=false;ReleaseNext.TrySetResult();value=new{accepted=true};break;
                        case "input-feedback-wake":++InputWakeCount;if(!RejectWake)ReleaseNext.TrySetResult();if(WakeReplyDelayMs>0)await Task.Delay(WakeReplyDelayMs,stop.Token);value=new{accepted=!RejectWake};break;
                        case "snapshot":value=Snapshot();break;
                        case "next":++NextRequests;var topics=Topics;if(NextRequests==2&&HoldSecondNext){SecondWaiting.TrySetResult();await ReleaseSecond.Task.WaitAsync(stop.Token);topics=HeldTopics;}if(HoldNext){HoldNext=false;NextWaiting.TrySetResult();await ReleaseNext.Task.WaitAsync(stop.Token);topics=HeldTopics;}++revision;value=new{revision,changed=true,changedTopics=topics,snapshot=Snapshot()};break;
                        case "brightness-subscribe":value=new{available=true,subscribed=true};break;
                        case "brightness-read":value=new{available=true,displays=Array.Empty<object>()};break;
                        case "input-read":++InputReads;value=Input;break;
                        default:throw new InvalidDataException("Unexpected owned input operation: "+op);
                    }
                    byte[] reply=JsonSerializer.SerializeToUtf8Bytes(new{protocol=NativeSystemClient.Protocol,id=packet.GetProperty("id").GetString(),ok=true,result=value});await pipe.WriteAsync(BitConverter.GetBytes(reply.Length),stop.Token);await pipe.WriteAsync(reply,stop.Token);await pipe.FlushAsync(stop.Token);
                }
            }catch(OperationCanceledException)when(stop.IsCancellationRequested){}catch(EndOfStreamException)when(stop.IsCancellationRequested){}
        }
        public async ValueTask DisposeAsync()
        {
            ReleaseNext.TrySetResult();ReleaseSecond.TrySetResult();stop.Cancel();await Task.WhenAll(work).WaitAsync(TimeSpan.FromSeconds(3));control.Dispose();events.Dispose();urgent.Dispose();
            // Client's fake child is this process; never call Client.DisposeAsync.
            foreach(string key in new[]{"control","events","urgent","wifi","bluetooth","controlGate","eventGate","lifetime"})((IDisposable)Field(key)).Dispose();stop.Dispose();
        }
    }
    private static JsonElement Sample(bool locked,bool known=true,bool ime=true,bool native=true)=>Json(new{available=true,foregroundWindow="20",capsLockAvailable=known,capsLock=locked,capsLockEvent=true,capsLockSource="owned-controlled-input",imeAvailable=ime,imeOpen=native,imeNative=native,layouts=new[]{new{id="a",locale="zh-CN",name="Owned input",selected=true}}});
    internal static async Task<int> Run(string output)
    {
        var checks=new Dictionary<string,bool>();void Check(string name,bool pass){checks[name]=pass;if(!pass)throw new InvalidOperationException(name);}
        await using var backend=await Backend.Connect();await using(var session=new NativeSystemPresentationSession(backend.Client,interactive:true)){
            var first=await session.Initialize();Check("hidden keyboard with hint off has no input subscription",!backend.InputSubscribed&&backend.InputReads==0&&!first.ContainsKey("inputNotice"));
            await session.SetInputFeedbackDemand(true,CancellationToken.None);Check("hint enable subscribes with hidden module and reads baseline",backend.InputSubscribed&&backend.InputReads==1&&session.State.Providers.ContainsKey("input"));
            var unchanged=await session.Next();Check("first baseline is not replayed by next input event",unchanged is not null&&!unchanged.ContainsKey("inputNotice"));
            backend.Input=Sample(true,native:false);var locked=await session.Next();Check("actual framed input read projects one lock notice",locked?["inputNotice"]?["title"]?.GetValue<string>()=="大写锁定"&&locked["inputNotice"]?["detail"]?.GetValue<string>()=="已开启 · ABC");
            await session.SetInputFeedbackDemand(false,CancellationToken.None);int reads=backend.InputReads;backend.Input=Sample(false);var disabled=await session.Next();Check("disabled hidden input unsubscribes and ignores late events",!backend.InputSubscribed&&!session.State.Providers.ContainsKey("input")&&backend.InputReads==reads&&disabled is not null&&!disabled.ContainsKey("inputNotice"));
            backend.Input=Sample(true);await session.SetInputFeedbackDemand(true,CancellationToken.None);var resumed=await session.Next();Check("reenable baselines current lock without old state replay",resumed is not null&&!resumed.ContainsKey("inputNotice"));
            backend.Input=Sample(false);var unlocked=await session.Next();Check("subsequent actual framed unlock emits once",unlocked?["inputNotice"]?["detail"]?.GetValue<string>()=="已关闭 · abc");
            ConfigurationKeyboard(backend.Configuration);await session.SetInputFeedbackDemand(false,CancellationToken.None);reads=backend.InputReads;backend.Input=Sample(true);var visible=await session.Next();Check("visible keyboard keeps provider while hint is disabled",backend.InputSubscribed&&backend.InputReads>reads&&session.State.Providers.ContainsKey("input")&&visible is not null&&!visible.ContainsKey("inputNotice"));
            await session.SetInputFeedbackDemand(true,CancellationToken.None);var noReplay=await session.Next();Check("visible module hint reenable also has no old notice",noReplay is not null&&!noReplay.ContainsKey("inputNotice"));
            backend.Input=Sample(false,ime:false);var retained=await session.Next();Check("actual keepMode retains IME and latest lock fields",session.State.Providers["input"].GetProperty("imeAvailable").GetBoolean()&&!session.State.Providers["input"].GetProperty("capsLock").GetBoolean()&&retained?["inputNotice"]?["detail"]?.GetValue<string>()=="已关闭 · abc");
            backend.Input=Sample(true,known:false,native:false);var failed=await session.Next();string? last=(string?)failed?["inputNotice"]?["key"];backend.Input=Sample(true,native:false);var recovered=await session.Next();Check("failed lock sampling does not invent false notification",failed?["inputNotice"]?["detail"]?.GetValue<string>()=="已关闭 · abc"&&recovered?["inputNotice"]?["detail"]?.GetValue<string>()=="已开启 · ABC"&&(string?)recovered?["inputNotice"]?["key"]!=last);
        }
        Check("dispose unsubscribes actual presentation session",!backend.InputSubscribed);
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(output))!);File.WriteAllText(output,JsonSerializer.Serialize(new{allPass=true,checks,count=checks.Count,subscriptions=backend.Subscriptions,realFramedClient=true,realPresentationSession=true,controlledBackend=true,physicalKeyboardValidated=false,scope="Owned CurrentUserOnly pipes, production framed client and presentation demand/projection. No native keyboard subscription, UI, settings files, keypresses or real notifications."},new JsonSerializerOptions{WriteIndented=true}));return 0;
    }
    internal static async Task<int> Hot(string output,bool expectOldFailure)
    {
        await using var backend=await Backend.Connect();
        bool held=false,completed=false,oldBlocked=false,wakeSilent=false;double elapsedMs=0;
        await using(var session=new NativeSystemPresentationSession(backend.Client,interactive:true)){
            await session.Initialize();backend.HoldNext=true;var next=session.Next(10000);await backend.NextWaiting.Task.WaitAsync(TimeSpan.FromSeconds(2));held=!next.IsCompleted;
            var clock=Stopwatch.StartNew();var enable=session.SetInputFeedbackDemand(true,CancellationToken.None);
            if(expectOldFailure){await Task.WhenAny(enable,Task.Delay(250));oldBlocked=!enable.IsCompleted&&backend.InputWakeCount==0&&!backend.InputSubscribed;backend.ReleaseNext.TrySetResult();}
            await enable.WaitAsync(TimeSpan.FromSeconds(1));elapsedMs=clock.Elapsed.TotalMilliseconds;var woke=await next.WaitAsync(TimeSpan.FromSeconds(1));wakeSilent=woke is not null&&!woke.ContainsKey("inputNotice");completed=backend.InputSubscribed&&session.State.Providers.ContainsKey("input");
        }
        bool disableSilent=true,masterOffStartup=true;double disableMs=0;
        if(!expectOldFailure){
            await using(var active=await Backend.Connect()){
                ConfigurationKeyboard(active.Configuration);
                await using var session=new NativeSystemPresentationSession(active.Client,interactive:true,inputFeedbackDemand:true);
                await session.Initialize();active.HoldNext=true;
                var changed=JsonNode.Parse(active.Input.GetRawText())!.AsObject();changed["layouts"]![0]!["id"]="b";active.Input=JsonSerializer.SerializeToElement(changed);
                var next=session.Next(10000);await active.NextWaiting.Task.WaitAsync(TimeSpan.FromSeconds(2));var clock=Stopwatch.StartNew();
                await session.SetInputFeedbackDemand(false,CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(1));disableMs=clock.Elapsed.TotalMilliseconds;
                var woke=await next.WaitAsync(TimeSpan.FromSeconds(1));disableSilent=woke is not null&&!woke.ContainsKey("inputNotice")&&active.InputSubscribed&&active.InputWakeCount==1&&disableMs<1000;
            }
            await using(var inactive=await Backend.Connect()){
                await using var session=new NativeSystemPresentationSession(inactive.Client,interactive:false,inputFeedbackDemand:true);
                var initial=await session.Initialize();masterOffStartup=!inactive.InputSubscribed&&inactive.InputReads==0&&!initial.ContainsKey("inputNotice");
            }
        }
        bool expected=expectOldFailure?oldBlocked:held&&completed&&wakeSilent&&disableSilent&&masterOffStartup&&backend.InputWakeCount==1&&elapsedMs<1000;
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(output))!);File.WriteAllText(output,JsonSerializer.Serialize(new{allPass=!expectOldFailure&&expected,expectedFailureObserved=expectOldFailure&&expected,nextActuallyHeldGate=held,hotEnableCompleted=completed,pureWakeCreatedNoNotice=wakeSilent,activeModuleDisableDidNotInventNotice=disableSilent,masterOffStartup,disableMs,inputWakeRequests=backend.InputWakeCount,elapsedMs,oldBlockedBeforeOwnedRelease=oldBlocked,realFramedClient=true,realPresentationSession=true,controlledBackend=true,physicalKeyboardValidated=false,scope="Actual Next(10000) holds production gate while owned event pipe is pending; only the explicit control wake or control cleanup releases it. No polling input, real keyboard or notifications."},new JsonSerializerOptions{WriteIndented=true}));return expected?0:1;
    }
    internal static async Task<int> Race(string output,bool expectOldFailure)
    {
        bool reacquireBlocked=false,completedBeforeSecondRelease=false,noNotice=false,rejectedWakeReleasedWaiter=false,cancelledWakeReleasedWaiter=false;
        double elapsedMs=0;
        await using(var backend=await Backend.Connect()){
            await using var session=new NativeSystemPresentationSession(backend.Client,interactive:true);
            await session.Initialize();backend.HoldNext=true;backend.HoldSecondNext=true;backend.WakeReplyDelayMs=80;
            async Task<JsonObject?> PumpTwice(){await session.Next(10000);return await session.Next(10000);}
            var pump=PumpTwice();await backend.NextWaiting.Task.WaitAsync(TimeSpan.FromSeconds(2));
            var clock=Stopwatch.StartNew();var enable=session.SetInputFeedbackDemand(true,CancellationToken.None);
            await Task.WhenAny(enable,Task.Delay(350));completedBeforeSecondRelease=enable.IsCompletedSuccessfully;
            reacquireBlocked=!enable.IsCompleted&&backend.SecondWaiting.Task.IsCompleted;
            backend.ReleaseSecond.TrySetResult();await enable.WaitAsync(TimeSpan.FromSeconds(1));elapsedMs=clock.Elapsed.TotalMilliseconds;
            var view=await pump.WaitAsync(TimeSpan.FromSeconds(1));noNotice=view is not null&&!view.ContainsKey("inputNotice");
        }
        if(!expectOldFailure){
            await using var backend=await Backend.Connect();await using var session=new NativeSystemPresentationSession(backend.Client,interactive:true);
            await session.Initialize();backend.HoldNext=true;backend.RejectWake=true;var next=session.Next(10000);await backend.NextWaiting.Task.WaitAsync(TimeSpan.FromSeconds(2));
            bool rejected=false;try{await session.SetInputFeedbackDemand(true,CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(1));}catch(IOException){rejected=true;}
            backend.ReleaseNext.TrySetResult();await next.WaitAsync(TimeSpan.FromSeconds(1));backend.RejectWake=false;
            await session.SetInputFeedbackDemand(true,CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(1));
            var gate=(SemaphoreSlim)typeof(NativeSystemPresentationSession).GetField("gate",Fields)!.GetValue(session)!;
            rejectedWakeReleasedWaiter=rejected&&backend.InputSubscribed&&gate.CurrentCount==1;
        }
        if(!expectOldFailure){
            await using var backend=await Backend.Connect();await using var session=new NativeSystemPresentationSession(backend.Client,interactive:true);
            await session.Initialize();backend.HoldNext=true;var next=session.Next(10000);await backend.NextWaiting.Task.WaitAsync(TimeSpan.FromSeconds(2));
            var controlGate=(SemaphoreSlim)typeof(NativeSystemClient).GetField("controlGate",Fields)!.GetValue(backend.Client)!;
            await controlGate.WaitAsync();bool cancelled=false;
            using(var cancellation=new CancellationTokenSource(30)){
                try{await session.SetInputFeedbackDemand(true,cancellation.Token).WaitAsync(TimeSpan.FromSeconds(1));}catch(OperationCanceledException){cancelled=true;}
                finally{controlGate.Release();}
            }
            backend.ReleaseNext.TrySetResult();await next.WaitAsync(TimeSpan.FromSeconds(1));
            await session.SetInputFeedbackDemand(true,CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(1));
            var gate=(SemaphoreSlim)typeof(NativeSystemPresentationSession).GetField("gate",Fields)!.GetValue(session)!;
            cancelledWakeReleasedWaiter=cancelled&&backend.InputWakeCount==0&&backend.Client.FirstTransportFailure is null&&backend.InputSubscribed&&gate.CurrentCount==1;
        }
        bool pass=expectOldFailure?reacquireBlocked&&!completedBeforeSecondRelease:completedBeforeSecondRelease&&!reacquireBlocked&&noNotice&&rejectedWakeReleasedWaiter&&cancelledWakeReleasedWaiter;
        File.WriteAllText(output,JsonSerializer.Serialize(new{allPass=!expectOldFailure&&pass,expectedFailureObserved=expectOldFailure&&pass,completedBeforeSecondRelease,reacquireBlocked,noNotice,rejectedWakeReleasedWaiter,cancelledWakeReleasedWaiter,elapsedMs,realFramedClient=true,realPresentationSession=true,controlledBackend=true,physicalKeyboardValidated=false,scope="Immediate Pump Next reentry while control wake reply is delayed; queued waiter priority and rejection cleanup. No real input or UI."},new JsonSerializerOptions{WriteIndented=true}));return pass?0:1;
    }
    private static void ConfigurationKeyboard(JsonObject config)=>config["toolbar"]!["sections"]!["left"]!.AsArray().Add(new JsonObject{["id"]="owned-keyboard",["kind"]="module",["module"]="magic.keyboard"});
}
