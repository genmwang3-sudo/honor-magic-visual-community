using System.IO;
using System.Net.Http;
using System.Text.Json;
using System.Windows.Threading;

namespace MagicCommunity;

// One public, cookie-free subscription shared by every visible hot-search card.
// Network work and the five-minute wake-up stop when the last card is hidden.
internal sealed class NativeWeibo : IDisposable
{
    internal sealed record Entry(string Id,int Rank,string Word,long Heat,string Badge,string Color,string Url);
    internal const string Endpoint="https://weibo.com/ajax/side/hotSearch";
    private readonly HttpClient http;
    private readonly bool ownsHttp;
    private readonly Action<object> emit;
    private readonly TimeProvider clock;
    private readonly DispatcherTimer timer=new();
    private CancellationTokenSource? request;
    private Entry[] entries=[];
    private bool active,disposed,loading,error;
    private long generation;
    private DateTimeOffset updated,lastRequest;
    internal NativeWeibo(Action<object> emit,HttpClient? client=null,TimeProvider? time=null)
    {
        this.emit=emit;clock=time??TimeProvider.System;
        http=client??new(new HttpClientHandler{AllowAutoRedirect=false,UseCookies=false}){Timeout=TimeSpan.FromSeconds(10)};
        ownsHttp=client is null;timer.Interval=TimeSpan.FromMinutes(5);timer.Tick+=(_,_)=>{timer.Interval=TimeSpan.FromMinutes(5);if(!loading)_=Fetch();};
    }
    internal void Demand(bool wanted)
    {
        if(disposed||active==wanted)return;active=wanted;++generation;
        if(!wanted){timer.Stop();request?.Cancel();loading=false;return;}
        Publish();timer.Interval=TimeSpan.FromMinutes(5);
        if(updated==default||clock.GetUtcNow()-updated>=TimeSpan.FromMinutes(5)){var wait=TimeSpan.FromSeconds(10)-(clock.GetUtcNow()-lastRequest);if(lastRequest==default||wait<=TimeSpan.Zero)_=Fetch();else timer.Interval=wait;}
        timer.Start();
    }
    internal string Refresh()
    {
        if(!active||disposed)return "卡片当前不可见。";
        if(loading)return "正在刷新热搜…";
        if(lastRequest!=default&&clock.GetUtcNow()-lastRequest<TimeSpan.FromSeconds(10))return "刚刚刷新过，请稍后再试。";
        _=Fetch();return "正在刷新热搜…";
    }
    internal string Open(string id)
    {
        if(!active||disposed)throw new InvalidOperationException("热搜卡片当前不可见。");
        return entries.SingleOrDefault(e=>e.Id==id)?.Url??throw new InvalidOperationException("这条热搜已更新，请重新选择。");
    }
    internal static Entry[] Parse(JsonElement json)
    {
        if(!json.TryGetProperty("ok",out var ok)||ok.ValueKind!=JsonValueKind.Number||!ok.TryGetInt32(out int status)||status!=1||
           !json.TryGetProperty("data",out var data)||!data.TryGetProperty("realtime",out var rows)||rows.ValueKind!=JsonValueKind.Array)
            throw new InvalidDataException("微博接口暂未返回热搜数据。");
        string Text(JsonElement row,string key,int max)=>row.TryGetProperty(key,out var v)&&v.ValueKind==JsonValueKind.String?(v.GetString()??"")[..Math.Min(v.GetString()!.Length,max)]:"";
        var result=new List<Entry>();var seen=new HashSet<string>(StringComparer.Ordinal);
        foreach(var row in rows.EnumerateArray()){
            if(result.Count>=50)break;if(row.ValueKind!=JsonValueKind.Object)continue;
            string word=Text(row,"note",160);if(word.Length==0)word=Text(row,"word",160);
            if(string.IsNullOrWhiteSpace(word)||word.Any(char.IsControl)||!seen.Add(word))continue;
            string id=Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(word)))[..24];
            int rank=result.Count+1;if(row.TryGetProperty("realpos",out var pos)&&pos.ValueKind==JsonValueKind.Number&&pos.TryGetInt32(out int n)&&n is >0 and <=100)rank=n;
            long heat=0;if(row.TryGetProperty("num",out var num)){if(num.ValueKind==JsonValueKind.Number)num.TryGetInt64(out heat);else if(num.ValueKind==JsonValueKind.String)long.TryParse(num.GetString(),out heat);}
            string badge=Text(row,"label_name",8);if(badge.Length==0)badge=Text(row,"icon_desc",8);
            string color=badge.Contains('新')?"#ff3852":badge.Contains('沸')?"#f86400":"#ff9406";
            // Never open a URL supplied by an untrusted API response. Use the
            // official search destination with a single escaped query value.
            result.Add(new(id,rank,word,Math.Max(0,heat),badge,color,"https://s.weibo.com/weibo?q="+Uri.EscapeDataString(word)));
        }
        if(result.Count==0)throw new InvalidDataException("微博接口返回了空热搜列表。");
        return result.ToArray();
    }
    internal async Task Fetch()
    {
        if(disposed||!active||loading)return;loading=true;lastRequest=clock.GetUtcNow();long epoch=generation;
        using var cancel=new CancellationTokenSource(TimeSpan.FromSeconds(10));request=cancel;Publish();
        try{
            using var message=new HttpRequestMessage(HttpMethod.Get,Endpoint);
            message.Headers.UserAgent.ParseAdd("Mozilla/5.0 MagicCommunity/"+AppController.Version);
            message.Headers.Referrer=new Uri("https://weibo.com/");message.Headers.Accept.ParseAdd("application/json");
            using var response=await http.SendAsync(message,HttpCompletionOption.ResponseHeadersRead,cancel.Token);
            response.EnsureSuccessStatusCode();await response.Content.LoadIntoBufferAsync(256*1024,cancel.Token);
            using var json=JsonDocument.Parse(await response.Content.ReadAsByteArrayAsync(cancel.Token),new JsonDocumentOptions{MaxDepth=20});
            var next=Parse(json.RootElement);if(disposed||!active||generation!=epoch)return;
            entries=next;updated=clock.GetUtcNow();error=false;
        }catch(OperationCanceledException)when(cancel.IsCancellationRequested){if(generation==epoch&&active&&!disposed)error=true;}
        catch(Exception e)when(e is HttpRequestException or OperationCanceledException or IOException or JsonException or InvalidOperationException){if(generation==epoch&&active&&!disposed)error=true;}
        finally{if(ReferenceEquals(request,cancel))request=null;if(generation==epoch){loading=false;Publish();}}
    }
    private void Publish(){if(active&&!disposed)emit(new{loading,error,stale=error&&entries.Length>0,updatedAt=updated==default?"":updated.ToLocalTime().ToString("HH:mm"),entries=entries.Select(e=>new{id=e.Id,rank=e.Rank,word=e.Word,heat=e.Heat,badge=e.Badge,color=e.Color})});}
    public void Dispose(){if(disposed)return;disposed=true;++generation;timer.Stop();request?.Cancel();entries=[];if(ownsHttp)http.Dispose();}
}
