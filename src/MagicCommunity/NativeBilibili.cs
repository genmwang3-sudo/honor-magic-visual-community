using System.Globalization;
using System.IO;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows.Media.Imaging;
namespace MagicCommunity;
// Shared by all visible cards. Steady local snapshots every 30 s; QR, initial
// login sync and manual refresh use bounded short reads. Remote throttling stays in the service.
internal sealed class NativeBilibili : IDisposable
{
    internal const string Protocol="Magic.BilibiliDynamic.Card/1";
    private readonly HttpClient http,imagesHttp;
    private readonly bool ownsHttp;
    private readonly BilibiliCompanion? companion;
    private readonly Uri? fixedEndpoint;
    private readonly string fixedToken;
    private readonly Action<object> emit;
    private readonly SemaphoreSlim gate=new(1,1),pulse=new(0,1);
    private sealed record View(JsonElement Data);private View published=new(default);
    internal JsonElement Projection=>Volatile.Read(ref published).Data;
    private readonly object lifetime=new();
    private readonly Dictionary<string,string> avatars=new(StringComparer.Ordinal);
    private CancellationTokenSource? running;
    private bool wanted,disposed,verified;
    private volatile bool removed;
    private byte[]? lastPacket;
    private string? avatarOwner;
    private readonly string sourceSession=Guid.NewGuid().ToString("N");
    private long sourceRevision;
    private JsonObject state=new(){["available"]=false,["message"]="正在准备动态服务…"};
    private DateTimeOffset qrUntil,lastManual,primeUntil;
    internal NativeBilibili(string root,Action<object> emit):this(emit,new(root,AppContext.BaseDirectory)){}
    private NativeBilibili(Action<object> emit,BilibiliCompanion? companion=null,HttpClient? client=null,Uri? endpoint=null,string token="")
    {
        this.emit=emit;this.companion=companion;fixedEndpoint=endpoint;fixedToken=token;
        http=client??new(new HttpClientHandler{AllowAutoRedirect=false,UseProxy=false,UseCookies=false}){Timeout=TimeSpan.FromSeconds(8)};ownsHttp=client is null;
        imagesHttp=new(new HttpClientHandler{AllowAutoRedirect=false,UseCookies=false}){Timeout=TimeSpan.FromSeconds(5)};
    }
    internal static NativeBilibili ForTests(Action<object> emit,HttpClient client,Uri endpoint,string token="")=>new(emit,null,client,endpoint,token);
    internal void Demand(bool active)
    {
        lock(lifetime){wanted=active;if(active)removed=false;if(!active){running?.Cancel();return;}if(!disposed&&running is null){var owner=new CancellationTokenSource();running=owner;_=Task.Run(()=>Run(owner));}}
    }
    // Only called when the final configured card is deleted, not on page
    // changes, display loss or temporary hiding. Never wait on the UI thread.
    internal async Task ReleaseRemoved()
    {
        lock(lifetime)
        {
            if(wanted||disposed)return;
            removed=true;
            Volatile.Write(ref published,new(default));
        }
        await gate.WaitAsync().ConfigureAwait(false);
        try
        {
            lock(lifetime)
            {
                if(wanted||!removed)return;
                avatars.Clear();
                avatarOwner=null;
                lastPacket=null;
                qrUntil=primeUntil=default;
                state=new(){["available"]=false,["message"]="正在准备动态服务…"};
                verified=false;
            }
        }
        finally { gate.Release(); }
    }
    private async Task Run(CancellationTokenSource owner)
    {
        try{
            while(!owner.IsCancellationRequested){
                await gate.WaitAsync(owner.Token);
                try{
                    await Ensure(owner.Token);await Read(owner.Token);
                    if(qrUntil>DateTimeOffset.UtcNow){var p=await Api("api/v1/auth/poll",true,owner.Token);string status=Text(p,"status",24);
                        state["qrMessage"]=status switch{"scanned"=>"已扫码，请在手机上确认", "ok"=>"登录完成，正在同步", "expired"=>"二维码已过期，请刷新",_=>"请用哔哩哔哩 App 扫码并确认"};
                        if(status is "ok" or "expired"){primeUntil=status=="ok"?DateTimeOffset.UtcNow.AddSeconds(45):default;qrUntil=default;state["qrActive"]=false;state.Remove("qrPng");await Read(owner.Token);}
                    }else if(state["qrActive"]?.GetValue<bool>()==true){state["qrActive"]=false;state.Remove("qrPng");state["qrMessage"]="二维码已过期，请刷新";}
                    Publish();
                }catch(OperationCanceledException)when(owner.IsCancellationRequested){throw;}
                catch(Exception e)when(e is not OutOfMemoryException){
                    verified=false;
                    if(qrUntil>DateTimeOffset.UtcNow&&state["qrActive"]?.GetValue<bool>()==true){
                        state["qrMessage"]="扫码状态暂时无法读取，正在重试";
                    }else{
                        state["available"]=false;state["message"]=e is FileNotFoundException?e.Message:"动态服务暂不可用，点击重试";
                        state["qrActive"]=false;state.Remove("qrPng");qrUntil=default;
                    }
                    Publish();
                }
                finally{gate.Release();}
                await pulse.WaitAsync(qrUntil>DateTimeOffset.UtcNow||state["refreshing"]?.GetValue<bool>()==true?TimeSpan.FromSeconds(2):TimeSpan.FromSeconds(30),owner.Token);
            }
        }catch(OperationCanceledException){}
        finally{lock(lifetime){if(ReferenceEquals(running,owner))running=null;owner.Dispose();companion?.Dispose();verified=false;if(wanted&&!disposed){var next=new CancellationTokenSource();running=next;_=Task.Run(()=>Run(next));}}}
    }
    private async Task Ensure(CancellationToken token)
    {
        if(companion is not null&&!companion.Running){companion.Ensure();verified=false;}
        if(verified)return;
        // Startup retries are bounded to this first visible-card activation.
        for(int i=0;;i++)try{var manifest=await Api("api/v1/manifest",false,token);if(Text(manifest,"protocol",80)!=Protocol)throw new InvalidDataException("动态服务协议不匹配。");verified=true;break;}
            catch(HttpRequestException)when(companion is not null&&i<19){await Task.Delay(150,token);}
    }
    private async Task<JsonElement> Api(string path,bool post,CancellationToken token)
    {
        var endpoint=fixedEndpoint??companion?.Endpoint??throw new IOException("动态服务未启动。");
        if(!IsLoopback(endpoint))throw new InvalidDataException("动态服务必须使用本机回环地址。");
        using var request=new HttpRequestMessage(post?HttpMethod.Post:HttpMethod.Get,new Uri(endpoint,path));
        string secret=companion?.Token??fixedToken;if(secret.Length>0)request.Headers.Add("X-Card-Token",secret);
        using var response=await http.SendAsync(request,HttpCompletionOption.ResponseHeadersRead,token);response.EnsureSuccessStatusCode();
        if(response.Content.Headers.ContentLength is >524288)throw new InvalidDataException("动态服务响应过大。");
        await using var stream=await response.Content.ReadAsStreamAsync(token);using var bytes=new MemoryStream((int)(response.Content.Headers.ContentLength??0));byte[] buffer=new byte[8192];int n;
        while((n=await stream.ReadAsync(buffer,token))>0){if(bytes.Length+n>524288)throw new InvalidDataException("动态服务响应过大。");bytes.Write(buffer,0,n);}
        return JsonElement.Parse(bytes.GetBuffer().AsSpan(0,(int)bytes.Length),new(){MaxDepth=24});
    }
    internal static bool IsLoopback(Uri uri)=>uri.Scheme=="http"&&uri.UserInfo.Length==0&&uri.Query.Length==0&&uri.Fragment.Length==0&&uri.AbsolutePath=="/"&&(uri.Host=="127.0.0.1"||uri.Host=="[::1]");
    internal static string SafeUrl(string value,bool image=false)
    {
        if(value.Length is 0 or >2048||!Uri.TryCreate(value,UriKind.Absolute,out var u)||u.Scheme!="https"||!u.IsDefaultPort||u.UserInfo.Length!=0)return "";
        string h=u.IdnHost.ToLowerInvariant();bool bili=h=="bilibili.com"||h.EndsWith(".bilibili.com",StringComparison.Ordinal);
        return (bili||image&&(h=="hdslb.com"||h.EndsWith(".hdslb.com",StringComparison.Ordinal)))?u.AbsoluteUri:"";
    }
    internal static JsonObject Project(JsonElement dynamic,JsonElement following)
    {
        if(Text(dynamic,"schema",80)!="card.bilibili.dynamic/v1"||Text(following,"schema",80)!="card.bilibili.following/v1")throw new InvalidDataException("动态卡片数据格式不匹配。");
        var account=dynamic.TryGetProperty("account",out var a)?a:default;bool logged=Flag(account,"loggedIn");
        JsonArray Rows(JsonElement source,bool follow){var rows=new JsonArray();if(!logged)return rows;
            if(source.TryGetProperty("items",out var items)&&items.ValueKind==JsonValueKind.Array)foreach(var item in items.EnumerateArray().Take(follow?512:24)){
                if(rows.Count==24)break;
                string id=Text(item,follow?"mid":"id",96);if(id.Length==0)continue;
                string tag=Text(item,follow?"status":"tag",16);if(follow?tag is not ("live" or "new" or "idle"):tag is not ("live" or "video" or "article" or "dynamic"))tag=follow?"idle":"dynamic";
                if(follow&&tag=="idle")continue;
                string text=Text(item,"text",512);if(follow&&string.IsNullOrWhiteSpace(text))text=Text(item,"statusLabel",16) is {Length:>0} label?label:tag=="live"?"直播中":"有更新";
                rows.Add(new JsonObject{["id"]=id,["author"]=Text(item,follow?"name":"author",64),["text"]=text,["tag"]=tag,["tagLabel"]=Text(item,follow?"statusLabel":"tagLabel",16),["when"]=Text(item,"when",32),["href"]=SafeUrl(Text(item,"href",2048)),["avatarUrl"]=SafeUrl(Text(item,follow?"avatar":"avatarUrl",2048),true)});
            }return rows;}
        return new(){["available"]=true,["loggedIn"]=logged,["accountName"]=Text(account,"name",64),["accountAvatar"]=SafeUrl(Text(account,"avatar",2048),true),["accountUrl"]=AccountUrl(account),["updatedText"]=Text(dynamic,"updatedText",64),["unread"]=Count(dynamic,"unread"),["remaining"]=Count(dynamic,"remainingUp"),["followingTotal"]=Count(following,"total"),["followingRemaining"]=Count(following,"remaining"),["dynamic"]=Rows(dynamic,false),["following"]=Rows(following,true),["moreUrl"]=SafeUrl(Text(dynamic,"moreUrl",2048)),["followingMoreUrl"]=SafeUrl(Text(following,"moreUrl",2048)),["message"]=logged?"暂无关注动态":"登录后查看关注动态"};
    }
    private static string AccountUrl(JsonElement account)
    {
        string mid=Text(account,"mid",24);
        if(mid.Length==0&&account.ValueKind==JsonValueKind.Object&&account.TryGetProperty("mid",out var value)&&value.ValueKind==JsonValueKind.Number&&value.TryGetInt64(out long numeric)&&numeric>0)mid=numeric.ToString(CultureInfo.InvariantCulture);
        return mid.Length is >0 and <=20&&mid.All(char.IsAsciiDigit)?"https://space.bilibili.com/"+mid:"";
    }
    internal string OpenProfile()=>Flag(Projection,"loggedIn")?SafeUrl(Text(Projection,"accountUrl",2048)):"";
    private async Task Read(CancellationToken token)
    {
        // The original v1 endpoints remain interoperable; no native-only service required.
        JsonElement dynamic,following;bool busy=false;
        try{var combined=await Api("api/v1/native-state",false,token);dynamic=combined.GetProperty("snapshot");following=combined.GetProperty("following");busy=Flag(combined,"refreshing");}
        catch(HttpRequestException e)when(e.StatusCode==System.Net.HttpStatusCode.NotFound){dynamic=await Api("api/v1/snapshot",false,token);following=await Api("api/v1/following",false,token);}
        var projected=Project(dynamic,following);
        if(projected["dynamic"]!.AsArray().Count>0||projected["following"]!.AsArray().Count>0||projected["loggedIn"]?.GetValue<bool>()!=true)primeUntil=default;
        projected["refreshing"]=busy||primeUntil>DateTimeOffset.UtcNow;
        foreach(string field in new[]{"qrPng","qrActive","qrMessage"})if(state[field] is {} value)projected[field]=value.DeepClone();
        bool logged=projected["loggedIn"]!.GetValue<bool>();
        string owner=projected["accountUrl"]!.GetValue<string>();
        if(owner.Length==0)owner=projected["accountName"]!.GetValue<string>();
        if(!logged||avatarOwner!=owner)avatars.Clear();
        avatarOwner=logged?owner:null;
        // Project already checked each URL. Keep the first nine in display order.
        string[] urls=logged?new[]{projected["accountAvatar"]!.GetValue<string>()}
            .Concat(new[]{projected["dynamic"]!.AsArray(),projected["following"]!.AsArray()}
                .SelectMany(a=>a).Select(row=>row!["avatarUrl"]!.GetValue<string>()))
            .Where(u=>u.Length>0).Distinct(StringComparer.Ordinal).Take(9).ToArray():[];
        var images=new JsonObject();
        projected["images"]=images;
        state=projected;
        bool missing=false;
        foreach(string url in urls){
            if(!avatars.TryGetValue(url,out var png))missing=true;
            else if(png.Length>0)images[url]=png;
        }
        // Both callers publish after Read. Only send an intermediate view before network I/O.
        if(!missing)return;
        Publish();
        foreach(string url in urls){
            if(avatars.ContainsKey(url))continue;
            string png;
            try{png=await Avatar(url,token);}
            catch(Exception e)when(e is not OutOfMemoryException&&e is not OperationCanceledException){png="";}
            if(avatars.Count>=24)avatars.Remove(avatars.Keys.First(k=>!urls.Contains(k)));
            avatars[url]=png;
        }
        // Preserve URL order even when a missing image preceded a cache hit.
        images.Clear();
        foreach(string url in urls)if(avatars[url].Length>0)images[url]=avatars[url];
    }
    private async Task<string> Avatar(string url,CancellationToken token)
    {
        using var response=await imagesHttp.GetAsync(url,HttpCompletionOption.ResponseHeadersRead,token);response.EnsureSuccessStatusCode();
        if(response.Content.Headers.ContentLength is >262144)throw new InvalidDataException();await using var stream=await response.Content.ReadAsStreamAsync(token);using var bytes=new MemoryStream((int)(response.Content.Headers.ContentLength??0));byte[] b=new byte[8192];int n;
        while((n=await stream.ReadAsync(b,token))>0){if(bytes.Length+n>262144)throw new InvalidDataException();bytes.Write(b,0,n);}
        bytes.Position=0;return NormalizePng(bytes,48);
    }
    private static string NormalizePng(MemoryStream bytes,int pixels)
    {
        var decoder=BitmapDecoder.Create(bytes,BitmapCreateOptions.DelayCreation,BitmapCacheOption.None);var frame=decoder.Frames[0];if(frame.PixelWidth>4096||frame.PixelHeight>4096)throw new InvalidDataException();
        bytes.Position=0;var scaled=new BitmapImage();scaled.BeginInit();scaled.CacheOption=BitmapCacheOption.OnLoad;scaled.DecodePixelWidth=pixels;scaled.DecodePixelHeight=pixels;scaled.StreamSource=bytes;scaled.EndInit();scaled.Freeze();var png=new PngBitmapEncoder();png.Frames.Add(BitmapFrame.Create(scaled));using var output=new MemoryStream();png.Save(output);return output.Length<=65536?Convert.ToBase64String(output.GetBuffer(),0,(int)output.Length):"";
    }
    internal async Task Action(string action,CancellationToken token)
    {
        await gate.WaitAsync(token);
        try{
            if(removed)return;
            await Ensure(token);
            if(action=="bili-qr"){
                var qr=await Api("api/v1/auth/qr",true,token);string image=Text(qr,"image",100000);const string prefix="data:image/png;base64,";
                if(!image.StartsWith(prefix,StringComparison.Ordinal))throw new InvalidDataException("二维码格式不正确。");byte[] decoded=Convert.FromBase64String(image[prefix.Length..]);if(decoded.Length is <8 or >65536||!decoded.AsSpan(0,8).SequenceEqual(new byte[]{137,80,78,71,13,10,26,10}))throw new InvalidDataException("二维码格式不正确。");
                using var input=new MemoryStream(decoded);state["qrPng"]=NormalizePng(input,192);state["qrActive"]=true;state["qrMessage"]="请用哔哩哔哩 App 扫码并确认";qrUntil=DateTimeOffset.UtcNow.AddSeconds(180);
            }else if(action=="bili-cancel"){qrUntil=default;state["qrActive"]=false;state.Remove("qrPng");}
            else if(action=="bili-logout"){await Api("api/v1/auth/logout",true,token);qrUntil=default;state=new(){["available"]=false,["loggedIn"]=false};avatars.Clear();avatarOwner=null;
                // Logout was confirmed even if fetching the anonymous snapshot now fails.
                try{await Read(token);}catch{Publish();throw;}
            }
            else if(action=="bili-refresh"){
                if(DateTimeOffset.UtcNow-lastManual<TimeSpan.FromSeconds(30))return;lastManual=DateTimeOffset.UtcNow;
                var receipt=await Api("api/v1/native-refresh",true,token);state["refreshing"]=Flag(receipt,"accepted");state["message"]=Flag(receipt,"accepted")?"正在同步动态…":Text(receipt,"reason",64)=="cooldown"?"访问受限，稍后再试":"请先登录";
            }else if(action!="bili-retry")throw new InvalidDataException("未知动态卡片操作。");
            if(action=="bili-retry")await Read(token);Publish();if(pulse.CurrentCount==0)pulse.Release();
        }finally{gate.Release();}
    }
    internal string Open(string view,int index,string expectedId)
    {
        var current=Projection;
        if(view is not ("dynamic" or "following")||!Flag(current,"available")||!Flag(current,"loggedIn"))throw new InvalidDataException("动态内容已变化，请重试。");
        if(index==-1)return SafeUrl(Text(current,view=="following"?"followingMoreUrl":"moreUrl",2048));
        var rows=current.GetProperty(view);if(index<0||index>=rows.GetArrayLength()||Text(rows[index],"id",96)!=expectedId)throw new InvalidDataException("动态内容已更新，请重新点击。");
        return SafeUrl(Text(rows[index],"href",2048));
    }
    private void Publish(){
        // Keep only a digest of the exact wire state, never another UTF-16 copy of all images.
        using var hash=SHA256.Create();
        using(var sink=new CryptoStream(Stream.Null,hash,CryptoStreamMode.Write)){
            JsonSerializer.Serialize(sink,state);
        }
        var digest=hash.Hash!;
        if(lastPacket is not null&&Projection.ValueKind!=JsonValueKind.Undefined&&digest.AsSpan().SequenceEqual(lastPacket))return;
        JsonElement value;
        state["sourceSession"]=sourceSession;state["sourceRevision"]=++sourceRevision;
        try{value=JsonSerializer.SerializeToElement(state);}
        finally{state.Remove("sourceSession");state.Remove("sourceRevision");}
        lock(lifetime)
        {
            if(removed||disposed)return;
            lastPacket=digest;
            Volatile.Write(ref published,new(value));
        }
        emit(value);
    }
    private static string Text(JsonElement value,string key,int max)
    {
        if(value.ValueKind!=JsonValueKind.Object||!value.TryGetProperty(key,out var v)||v.ValueKind!=JsonValueKind.String)return "";
        string text=v.GetString()!;
        return text.Length<=max?text:text[..max];
    }
    private static bool Flag(JsonElement value,string key)=>value.ValueKind==JsonValueKind.Object&&value.TryGetProperty(key,out var v)&&v.ValueKind==JsonValueKind.True;
    private static int Count(JsonElement value,string key)=>value.ValueKind==JsonValueKind.Object&&value.TryGetProperty(key,out var v)&&v.ValueKind==JsonValueKind.Number&&v.TryGetInt32(out int n)?Math.Clamp(n,0,999999):0;
    public void Dispose(){lock(lifetime){disposed=true;wanted=false;running?.Cancel();companion?.Dispose();}imagesHttp.Dispose();if(ownsHttp)http.Dispose();}
}
