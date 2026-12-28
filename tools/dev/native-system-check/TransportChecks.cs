using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO.Pipes;
using System.Reflection;
using System.Text.Json;
using MagicCommunity;

internal static class TransportChecks
{
    internal static async Task Run(string output)
    {
        var checks=new Dictionary<string,bool>();
        void Check(string name,bool value){Console.WriteLine(name+"="+value);checks[name]=value;if(!value)throw new InvalidOperationException(name);}
        using var process=Process.GetCurrentProcess();
        string name="MagicOwnedTransport-"+Guid.NewGuid().ToString("N");
        var records = new ConcurrentQueue<(string Name, JsonElement Detail)>();
        Action<string, object> diagnostics = (eventName, detail) => records.Enqueue((eventName, JsonSerializer.SerializeToElement(detail)));
        var owner=(NativeSystemClient)Activator.CreateInstance(typeof(NativeSystemClient),BindingFlags.NonPublic|BindingFlags.Instance,null,[process,name,diagnostics],null)!;
        object Field(string field)=>typeof(NativeSystemClient).GetField(field,BindingFlags.NonPublic|BindingFlags.Instance)!.GetValue(owner)!;
        using var control=new NamedPipeServerStream(name,PipeDirection.InOut,1,PipeTransmissionMode.Byte,PipeOptions.Asynchronous|PipeOptions.CurrentUserOnly);
        using var devices=new NamedPipeServerStream(name+"-devices",PipeDirection.InOut,1,PipeTransmissionMode.Byte,PipeOptions.Asynchronous|PipeOptions.CurrentUserOnly);
        using var bluetooth=new NamedPipeServerStream(name+"-bluetooth",PipeDirection.InOut,1,PipeTransmissionMode.Byte,PipeOptions.Asynchronous|PipeOptions.CurrentUserOnly);
        using var urgent=new NamedPipeServerStream(name+"-urgent",PipeDirection.InOut,1,PipeTransmissionMode.Byte,PipeOptions.Asynchronous|PipeOptions.CurrentUserOnly);
        async Task<JsonElement> Read(Stream stream){byte[] size=new byte[4];await stream.ReadExactlyAsync(size);byte[] data=new byte[BitConverter.ToInt32(size)];await stream.ReadExactlyAsync(data);return JsonSerializer.Deserialize<JsonElement>(data);}
        async Task Reply(Stream stream,JsonElement request){byte[] data=JsonSerializer.SerializeToUtf8Bytes(new{protocol=NativeSystemClient.Protocol,id=request.GetProperty("id").GetString(),ok=true,result=new{accepted=true}});await stream.WriteAsync(BitConverter.GetBytes(data.Length));await stream.WriteAsync(data);await stream.FlushAsync();}
        try{
            await Task.WhenAll(control.WaitForConnectionAsync(),((NamedPipeClientStream)Field("control")).ConnectAsync(2000)).WaitAsync(TimeSpan.FromSeconds(3));
            async Task Healthy(string operation = "configuration-read")
            {
                var work = owner.Request(operation, new { });
                var request = await Read(control).WaitAsync(TimeSpan.FromSeconds(1));
                if (request.GetProperty("operation").GetString() != operation)
                    throw new InvalidOperationException("Unexpected request on the shared control pipe.");
                await Reply(control, request);
                await work.WaitAsync(TimeSpan.FromSeconds(1));
            }
            foreach(var (server,operation,next) in new[]{(devices,"wifi-read","wifi-read"),(bluetooth,"bluetooth-read","bluetooth-read"),(urgent,"window-action","health-fast")}){
                using var deadline=new CancellationTokenSource();
                var connected=server.WaitForConnectionAsync();var slow=owner.Request(operation,new{},deadline.Token);
                await connected.WaitAsync(TimeSpan.FromSeconds(2));
                var request=await Read(server).WaitAsync(TimeSpan.FromSeconds(2));
                Check(operation+"-independent-pipe",request.GetProperty("operation").GetString()==operation);
                await Healthy();Check(operation+"-does-not-block-control",!slow.IsCompleted);
                deadline.Cancel();bool rejected=false;try{await slow;}catch(NativeSystemRequestException){rejected=true;}
                Check(operation+"-scoped-timeout",rejected);
                await Healthy();Check(operation+"-control-survives-timeout",true);
                server.Disconnect();connected=server.WaitForConnectionAsync();
                // No implicit resend after disconnect, including a mutation.
                await Task.Delay(60);Check(operation+"-not-replayed",!connected.IsCompleted);
                var again=owner.Request(next,new{});await connected.WaitAsync(TimeSpan.FromSeconds(2));
                request=await Read(server).WaitAsync(TimeSpan.FromSeconds(1));
                Check(operation+"-explicit-request-reconnects",request.GetProperty("operation").GetString()==next);
                await Reply(server,request);await again.WaitAsync(TimeSpan.FromSeconds(1));
                Check(operation+"-fresh-response-accepted",true);
            }
            Check("recoverable-errors-do-not-mark-shared-transport-failed", owner.FirstTransportFailure is null && records.IsEmpty);

            var holder = owner.Request("notifications-request-access", new { });
            var holdingRequest = await Read(control).WaitAsync(TimeSpan.FromSeconds(2));
            bool timedOutInQueue = false;
            try { await owner.Request("media-read", new { }).WaitAsync(TimeSpan.FromSeconds(16)); }
            catch (OperationCanceledException) { timedOutInQueue = true; }
            Check("shared-request-can-time-out-before-writing", timedOutInQueue && owner.FirstTransportFailure is null);
            var queued = records.Single(row => row.Name == "native_system_request_queue_timeout").Detail.GetProperty("failure");
            Check("queue-timeout-identifies-operation-without-claiming-a-frame",
                queued.GetProperty("Operation").GetString() == "media-read" &&
                queued.GetProperty("Phase").GetString() == "wait-for-slot" &&
                queued.GetProperty("Reason").GetString() == "deadline" &&
                queued.GetProperty("RequestId").ValueKind == JsonValueKind.Null &&
                queued.GetProperty("ExchangeMs").ValueKind == JsonValueKind.Null);
            await Reply(control, holdingRequest);
            await holder.WaitAsync(TimeSpan.FromSeconds(2));
            await Healthy();

            foreach (string operation in new[] { "media-artwork", "media-read" })
            {
                using var superseded = new CancellationTokenSource();
                var inFlight = owner.Request(operation, new { }, cancelBeforeSend: superseded.Token);
                var receivedMedia = await Read(control).WaitAsync(TimeSpan.FromSeconds(2));
                Check($"{operation}-frame-delivered-before-track-change", receivedMedia.GetProperty("operation").GetString() == operation);

                var queuedArtwork = owner.Request("media-artwork", new { }, cancelBeforeSend: superseded.Token);
                superseded.Cancel();
                bool skipped = false;
                try { await queuedArtwork.WaitAsync(TimeSpan.FromSeconds(2)); }
                catch (OperationCanceledException) { skipped = true; }
                Check($"{operation}-superseded-queued-work-is-cancelled", skipped);

                await Reply(control, receivedMedia);
                var response = await inFlight.WaitAsync(TimeSpan.FromSeconds(2));
                Check($"{operation}-superseded-response-is-drained-without-transport-fault",
                    response.GetProperty("accepted").GetBoolean() && owner.FirstTransportFailure is null && records.Count == 1);
                await Healthy("media-action");
                Check($"{operation}-next-media-action-uses-the-same-pipe", true);
            }

            using var cancelArtwork = new CancellationTokenSource();
            const string privateMarker = "private-artwork-session-fixture-do-not-log";
            var artwork = owner.Request("media-artwork", new { sessionId = privateMarker }, cancelArtwork.Token);
            var received = await Read(control).WaitAsync(TimeSpan.FromSeconds(2));
            Check("artwork-request-was-delivered-before-cancellation", received.GetProperty("operation").GetString() == "media-artwork");
            using (var queuedCancel = new CancellationTokenSource())
            {
                var queuedRead = owner.Request("media-read", new { }, queuedCancel.Token);
                queuedCancel.Cancel();
                try { await queuedRead; } catch (OperationCanceledException) { }
                Check("intentional-cancel-before-writing-keeps-transport", owner.FirstTransportFailure is null);
            }
            cancelArtwork.Cancel();
            bool cancelledInFlight = false;
            try { await artwork.WaitAsync(TimeSpan.FromSeconds(2)); }
            catch (OperationCanceledException) { cancelledInFlight = true; }
            var first = owner.FirstTransportFailure;
            Check("in-flight-artwork-cancel-retains-first-failure", cancelledInFlight && first is
                { Operation: "media-artwork", Channel: "control", Phase: "read-header", Reason: "caller-cancelled", ShutdownRequested: false } &&
                first.RequestId == received.GetProperty("id").GetString() && first.ExchangeMs.HasValue);
            bool seenGenericFailure = false;
            try { await owner.Request("next", new { }); }
            catch (IOException error) when (error.Message == "Native system connection is no longer usable.") { seenGenericFailure = true; }
            Check("later-event-request-preserves-the-original-cause", seenGenericFailure && ReferenceEquals(owner.FirstTransportFailure, first));
            var recorded = records.Single(row => row.Name == "native_system_transport_failed").Detail;
            Check("first-fault-log-includes-process-state-without-request-data",
                recorded.GetProperty("backendPid").GetInt32() == process.Id &&
                recorded.GetProperty("backend").GetProperty("State").GetString() == "running" &&
                !recorded.GetRawText().Contains(privateMarker, StringComparison.Ordinal));
            Directory.CreateDirectory(output);
            File.WriteAllText(Path.Combine(output,"checks.json"),JsonSerializer.Serialize(new{allPass=true,checks,
                diagnostics = records.ToArray().Select(row => new { name = row.Name, value = row.Detail }),
                scope="Owned private authenticated pipe fixtures only; no backend, radios or desktop actions."},
                new JsonSerializerOptions{WriteIndented=true}));
        }finally{foreach(string field in new[]{"control","events","urgent","wifi","bluetooth"})((IDisposable)Field(field)).Dispose();}
    }
}
