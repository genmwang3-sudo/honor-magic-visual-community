using System.IO;
using System.Net.Http;
using System.Net.Http.Json;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading.Channels;

namespace MagicCommunity;

// One authenticated event stream per enabled receiver. File/network/manual
// events resume a bounded retry burst; an exhausted session does not poll.
internal sealed class InterconnectNativeSession : IDisposable
{
    internal sealed record Notice(long Generation,long Sequence,bool Online,string? Instance,JsonElement Snapshot,string Reason);
    private sealed record Endpoint(Uri Url,string Secret,string Identity);
    private sealed class Lease(Endpoint endpoint,long generation):IDisposable
    {
        internal readonly Endpoint Endpoint=endpoint;
        internal readonly long Generation=generation;
        internal readonly CancellationTokenSource Stop=new();
        private int disposed;
        internal readonly HttpClient Http=new(new SocketsHttpHandler{UseProxy=false,AllowAutoRedirect=false,UseCookies=false,ConnectTimeout=TimeSpan.FromSeconds(3),MaxConnectionsPerServer=4}){BaseAddress=endpoint.Url,Timeout=Timeout.InfiniteTimeSpan};
        internal void Initialize()=>Http.DefaultRequestHeaders.Add("X-Interconnect-Native",Endpoint.Secret);
        public void Dispose(){if(Interlocked.Exchange(ref disposed,1)!=0)return;Stop.Cancel();Http.Dispose();Stop.Dispose();}
    }
    private readonly object gate=new();
    private readonly string directory;
    private readonly Func<string,string> decode;
    private readonly Func<TimeSpan,CancellationToken,Task> delay;
    private readonly CancellationTokenSource stop=new();
    private readonly Channel<bool> wake=Channel.CreateBounded<bool>(new BoundedChannelOptions(1){FullMode=BoundedChannelFullMode.DropWrite,SingleReader=true});
    private readonly FileSystemWatcher? files;
    private CancellationTokenSource? attempt,fileDebounce;
    private Lease? current;
    private TaskCompletionSource<Lease> connected=Signal();
    private Task? worker;
    private long generation,sequence;
    private bool disposed,networkReady=true;
    private string? authenticatedIdentity;

    // Used once after an inconclusive startup attach. A refused TCP connection
    // is distinct from a live receiver denying our protected local credential.
    internal async Task<bool> RegisteredEndpointAbsent(CancellationToken cancellation)
    {
        var endpoint=ReadEndpoint();
        using var probe=new Lease(endpoint,0);
        probe.Initialize();
        bool absent;
        try{
            var state=await Post(probe,"/settings/state",new{},cancellation,TimeSpan.FromSeconds(4));
            if(!state.TryGetProperty("running",out var running)||running.ValueKind!=JsonValueKind.True)
                throw new InvalidDataException("本机端点未确认互联服务。");
            absent=false;
        }catch(HttpRequestException error)when(error.GetBaseException() is System.Net.Sockets.SocketException {SocketErrorCode:System.Net.Sockets.SocketError.ConnectionRefused}){
            absent=true;
        }
        cancellation.ThrowIfCancellationRequested();
        if(ReadEndpoint().Identity!=endpoint.Identity)throw new IOException("本机端点在核对期间已变化。");
        return absent;
    }
    private JsonElement raw=JsonSerializer.SerializeToElement(new{ready=false,online=false,job=(object?)null});
    private Notice status=new(0,0,false,null,JsonSerializer.SerializeToElement(new{ready=false,online=false,job=(object?)null}),"互联未连接");
    internal event EventHandler<Notice>? Changed;
    internal Notice Status{get{lock(gate)return status;}}
    internal long Generation{get{lock(gate)return generation;}}
    internal bool Online{get{lock(gate)return current is not null&&status.Online;}}
    internal bool NetworkReady{get{lock(gate)return networkReady;}}
    internal InterconnectNativeSession(string directory,Func<string,string>? decode=null,Func<TimeSpan,CancellationToken,Task>? delay=null,bool watchFiles=true)
    {
        this.directory=Path.GetFullPath(directory);
        this.decode=decode??Decode;
        this.delay=delay??Task.Delay;
        if(watchFiles){
            files=new(this.directory,"topdrop-native.json"){NotifyFilter=NotifyFilters.FileName|NotifyFilters.LastWrite|NotifyFilters.Size};
            files.Changed+=FileChanged;files.Created+=FileChanged;files.Deleted+=FileChanged;files.Renamed+=FileChanged;
            files.Error+=(_,_)=>FileChanged(this,new FileSystemEventArgs(WatcherChangeTypes.All,this.directory,"topdrop-native.json"));
            files.EnableRaisingEvents=true;
        }
    }
    private static TaskCompletionSource<Lease> Signal()=>new(TaskCreationOptions.RunContinuationsAsynchronously);
    private static string Decode(string value)=>Encoding.UTF8.GetString(ProtectedData.Unprotect(Convert.FromBase64String(value),Encoding.UTF8.GetBytes("MagicCalendarLab-v2-CurrentUser"),DataProtectionScope.CurrentUser));
    private Endpoint ReadEndpoint()
    {
        string file=Path.Combine(directory,"topdrop-native.json");
        using var stream=new FileStream(file,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete);
        if(stream.Length is <2 or >32768)throw new InvalidDataException("本机控制信息大小无效。");
        using var document=JsonDocument.Parse(stream);
        var data=document.RootElement;string? address=data.GetProperty("url").GetString();
        if(!Uri.TryCreate(address,UriKind.Absolute,out var url)||url.Scheme!="http"||url.Host!="127.0.0.1"||url.Port is <1024 or >65535||url.AbsolutePath!="/"||url.UserInfo.Length!=0||url.Query.Length!=0||url.Fragment.Length!=0)throw new InvalidDataException("本机控制地址无效。");
        string encrypted=data.GetProperty("protected").GetString()??"";
        if(encrypted.Length is <1 or >16384)throw new InvalidDataException("本机控制凭据无效。");
        string secret=decode(encrypted);
        if(secret.Length!=64||secret.Any(c=>c is not (>= '0' and <= '9' or >= 'a' and <= 'f')))throw new InvalidDataException("本机控制凭据无效。");
        string identity=Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(url.AbsoluteUri+"\n"+encrypted)));
        return new(url,secret,identity);
    }
    internal void Start()
    {
        lock(gate){ObjectDisposedException.ThrowIf(disposed,this);worker??=Task.Run(Pump);}
        RequestReconnect();
    }
    internal void RequestReconnect()
    {
        lock(gate){if(disposed)return;wake.Writer.TryWrite(true);try{attempt?.Cancel();}catch(ObjectDisposedException){}}
    }
    private void FileChanged(object sender,FileSystemEventArgs args)=>ScheduleReconnect();
    internal void ScheduleReconnect()
    {
        CancellationTokenSource next;
        lock(gate){if(disposed)return;fileDebounce?.Cancel();fileDebounce?.Dispose();fileDebounce=next=CancellationTokenSource.CreateLinkedTokenSource(stop.Token);}
        _=Debounce(next.Token);
    }
    private async Task Debounce(CancellationToken token){try{await Task.Delay(180,token);RequestReconnect();}catch(OperationCanceledException){}}
    private JsonElement Filter(JsonElement value,bool online)
    {
        using var bytes=new MemoryStream();using(var writer=new Utf8JsonWriter(bytes)){
            writer.WriteStartObject();
            foreach(var property in value.EnumerateObject())if(property.Name is not ("ready" or "online"))property.WriteTo(writer);
            bool ready=online&&networkReady&&value.TryGetProperty("ready",out var r)&&r.ValueKind==JsonValueKind.True;
            bool phoneOnline=online&&networkReady&&value.TryGetProperty("online",out var o)&&o.ValueKind==JsonValueKind.True;
            writer.WriteBoolean("ready",ready);writer.WriteBoolean("online",phoneOnline);writer.WriteEndObject();
        }
        using var document=JsonDocument.Parse(bytes.ToArray());return document.RootElement.Clone();
    }
    private void Notify(Notice value)
    {
        foreach(var handler in Changed?.GetInvocationList()??[])try{((EventHandler<Notice>)handler)(this,value);}catch(Exception error)when(error is not OutOfMemoryException){}
    }
    private void Publish(Lease lease,JsonElement value,string reason)
    {
        Notice next;lock(gate){if(disposed||current!=lease||lease.Stop.IsCancellationRequested)return;raw=value;status=next=new(lease.Generation,++sequence,true,authenticatedIdentity,Filter(value,true),reason);}
        Notify(next);
    }
    private void Offline(Lease? lease,string reason)
    {
        Notice next;Lease? release=null;
        lock(gate){
            if(disposed||lease is not null&&current is not null&&current!=lease)return;
            if(current is not null){release=current;current=null;connected=Signal();}
            ++generation;
            status=next=new(generation,++sequence,false,authenticatedIdentity,Filter(raw,false),reason);
        }
        release?.Dispose();Notify(next);
    }
    internal void SetNetworkReady(bool value)
    {
        Notice next;lock(gate){if(disposed||networkReady==value)return;networkReady=value;status=next=status with{Sequence=++sequence,Snapshot=Filter(raw,status.Online)};}
        Notify(next);
    }
    private static async Task<JsonElement> Post(Lease lease,string route,object payload,CancellationToken cancellation,TimeSpan deadline)
    {
        using var bounded=CancellationTokenSource.CreateLinkedTokenSource(cancellation,lease.Stop.Token);bounded.CancelAfter(deadline);
        using var response=await lease.Http.PostAsJsonAsync(route,payload,bounded.Token);response.EnsureSuccessStatusCode();
        if(response.Content.Headers.ContentLength is >524288)throw new InvalidDataException("本机响应过大。");
        byte[] bytes=await response.Content.ReadAsByteArrayAsync(bounded.Token);if(bytes.Length>524288)throw new InvalidDataException("本机响应过大。");
        using var document=JsonDocument.Parse(bytes);if(document.RootElement.ValueKind!=JsonValueKind.Object)throw new InvalidDataException("本机响应无效。");return document.RootElement.Clone();
    }
    internal async Task<JsonElement> Call(string route,object payload,CancellationToken cancellation,TimeSpan? deadline=null)
    {
        Task<Lease> available;
        lock(gate){ObjectDisposedException.ThrowIf(disposed,this);available=current is {} live?Task.FromResult(live):connected.Task;}
        using var wait=CancellationTokenSource.CreateLinkedTokenSource(cancellation,stop.Token);wait.CancelAfter(deadline??TimeSpan.FromSeconds(6));
        var lease=await available.WaitAsync(wait.Token);
        var result=await Post(lease,route,payload,wait.Token,deadline??TimeSpan.FromSeconds(6));
        lock(gate){if(disposed||current!=lease||lease.Generation!=generation)throw new IOException("本机接收端实例已变化，请核对当前状态。");}
        return result;
    }
    internal static bool StableForRetryReset(int frames,long elapsed)=>frames>=2&&elapsed>=30000;
    private async Task Pump()
    {
        try{
            while(await wake.Reader.WaitToReadAsync(stop.Token)){
                while(wake.Reader.TryRead(out _)){}
                for(int failures=0;failures<6&&!stop.IsCancellationRequested;failures++){
                    if(wake.Reader.TryPeek(out _))break;
                    using var request=CancellationTokenSource.CreateLinkedTokenSource(stop.Token);
                    lock(gate){if(disposed)return;attempt=request;}
                    Lease? lease=null;long healthySince=0;int healthyFrames=0;
                    try{
                        var endpoint=ReadEndpoint();long epoch;lock(gate)epoch=++generation;
                        lease=new(endpoint,epoch);lease.Initialize();
                        var settings=await Post(lease,"/settings/state",new{},request.Token,TimeSpan.FromSeconds(6));
                        if(!settings.TryGetProperty("running",out var running)||running.ValueKind!=JsonValueKind.True||!settings.TryGetProperty("ready",out var ready)||ready.ValueKind is not (JsonValueKind.True or JsonValueKind.False))throw new InvalidDataException("本机接收端未确认服务状态。");
                        lock(gate){request.Token.ThrowIfCancellationRequested();if(disposed)return;current=lease;authenticatedIdentity=endpoint.Identity;connected.TrySetResult(lease);}
                        Publish(lease,settings,"本机接收端已连接");
                        using var response=await lease.Http.GetAsync("/events",HttpCompletionOption.ResponseHeadersRead,request.Token);response.EnsureSuccessStatusCode();
                        if(response.Content.Headers.ContentType?.MediaType!="application/x-ndjson")throw new InvalidDataException("本机状态流类型无效。");
                        using var reader=new StreamReader(await response.Content.ReadAsStreamAsync(request.Token));
                        while(await reader.ReadLineAsync(request.Token).AsTask().WaitAsync(TimeSpan.FromSeconds(25),request.Token) is {} line){
                            request.Token.ThrowIfCancellationRequested();if(line.Length>32768)throw new InvalidDataException("本机状态过大。");using var document=JsonDocument.Parse(line);
                            if(document.RootElement.ValueKind!=JsonValueKind.Object||!document.RootElement.TryGetProperty("ready",out var field)||field.ValueKind is not (JsonValueKind.True or JsonValueKind.False))throw new InvalidDataException("本机状态无效。");
                            if(healthyFrames++==0)healthySince=Environment.TickCount64;
                            Publish(lease,document.RootElement.Clone(),"本机接收端已连接");
                        }
                        throw new IOException("本机状态连接已结束。");
                    }catch(OperationCanceledException)when(stop.IsCancellationRequested){break;}
                    catch(OperationCanceledException)when(request.IsCancellationRequested){Offline(lease,"正在重新连接本机接收端");break;}
                    catch(Exception error)when(error is not OutOfMemoryException){
                        Offline(lease,failures==5?"本机连接暂不可用，等待网络、组件变化或重新开启":"本机状态连接中断，正在恢复");
                        if(StableForRetryReset(healthyFrames,Environment.TickCount64-healthySince))failures=-1;
                        if(failures<5)try{await delay(TimeSpan.FromSeconds(Math.Min(16,1<<Math.Max(0,failures))),request.Token);}catch(OperationCanceledException){}
                    }finally{
                        lock(gate){if(attempt==request)attempt=null;}
                        // Offline owns disposal for authenticated leases.
                        if(lease is not null){bool owns;lock(gate)owns=current==lease;if(!owns)try{lease.Dispose();}catch(ObjectDisposedException){}}
                    }
                }
            }
        }catch(OperationCanceledException){}
    }
    public void Dispose()
    {
        Lease? release;lock(gate){if(disposed)return;disposed=true;release=current;current=null;fileDebounce?.Cancel();attempt?.Cancel();stop.Cancel();wake.Writer.TryComplete();connected.TrySetCanceled(stop.Token);}
        files?.Dispose();release?.Dispose();fileDebounce?.Dispose();
    }
}
