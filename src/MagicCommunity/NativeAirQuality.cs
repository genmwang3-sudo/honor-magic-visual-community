using System.Globalization;
using System.IO;
using System.Net.Http;
using System.Text.Json;
using System.Windows.Threading;
namespace MagicCommunity;

// Forecast only, explicitly US EPA AQI. Same city shares one five-day result.
// There is no location lookup, background work when hidden, or second HTTP client.
internal sealed class NativeAirQuality : IDisposable
{
    internal sealed record City(string Key,double Latitude,double Longitude);
    internal sealed record Day(string Date,int Value,string Label,string Color);
    private sealed class Entry(City city){internal City City=city;internal Day[] Days=[];internal DateTimeOffset Last,Attempt;internal bool Loading,Error;internal long Epoch;internal CancellationTokenSource? Cancel;}
    private readonly Dictionary<string,Entry> entries=new(StringComparer.Ordinal);
    private HashSet<string> wanted=new(StringComparer.Ordinal);
    private readonly Func<string,CancellationToken,Task<JsonElement>> fetch;
    private readonly Action changed;
    private readonly TimeProvider clock;
    private readonly DispatcherTimer timer=new();
    private bool disposed;
    internal NativeAirQuality(Func<string,CancellationToken,Task<JsonElement>> fetch,Action changed,TimeProvider clock){this.fetch=fetch;this.changed=changed;this.clock=clock;timer.Interval=TimeSpan.FromMinutes(30);timer.Tick+=(_,_)=>Tick();}
    internal static string Request(City city)=>"https://air-quality-api.open-meteo.com/v1/air-quality?latitude="+city.Latitude.ToString("F5",CultureInfo.InvariantCulture)+"&longitude="+city.Longitude.ToString("F5",CultureInfo.InvariantCulture)+"&hourly=us_aqi&forecast_days=5&timezone=auto";
    internal static Day Classify(string date,int value)=>value<=50?new(date,value,"良好","#46cba3"):value<=100?new(date,value,"一般","#c4b84e"):value<=150?new(date,value,"敏感","#efab57"):value<=200?new(date,value,"不健康","#f08066"):value<=300?new(date,value,"很不健康","#af86d8"):new(date,value,"危险","#b75b79");
    internal static Day[] Parse(JsonElement json){
        var hourly=json.GetProperty("hourly");var times=hourly.GetProperty("time");var values=hourly.GetProperty("us_aqi");if(times.ValueKind!=JsonValueKind.Array||values.ValueKind!=JsonValueKind.Array)throw new InvalidDataException("Air-quality hourly arrays are absent.");
        var days=new SortedDictionary<string,int>(StringComparer.Ordinal);int count=Math.Min(192,Math.Min(times.GetArrayLength(),values.GetArrayLength()));
        for(int i=0;i<count;i++){
            if(times[i].ValueKind!=JsonValueKind.String||values[i].ValueKind!=JsonValueKind.Number||!values[i].TryGetDouble(out var number)||!double.IsFinite(number)||number<0||number>2000)continue;
            string stamp=times[i].GetString()??"";if(!DateTime.TryParseExact(stamp,"yyyy-MM-dd'T'HH:mm",CultureInfo.InvariantCulture,DateTimeStyles.None,out var date))continue;
            string day=date.ToString("yyyy-MM-dd",CultureInfo.InvariantCulture);int value=(int)Math.Round(number);days[day]=Math.Max(days.GetValueOrDefault(day),value);
        }
        if(days.Count==0)throw new InvalidDataException("Air-quality forecast has no valid samples.");
        return days.Take(5).Select(p=>Classify(p.Key,p.Value)).ToArray();
    }
    internal void Demand(IEnumerable<City> cities){
        if(disposed)return;var next=cities.Where(c=>double.IsFinite(c.Latitude)&&double.IsFinite(c.Longitude)&&Math.Abs(c.Latitude)<=90&&Math.Abs(c.Longitude)<=180).DistinctBy(c=>c.Key).Take(64).ToArray();var keys=next.Select(c=>c.Key).ToHashSet(StringComparer.Ordinal);
        if(wanted.SetEquals(keys))return;
        foreach(var key in wanted.Except(keys)){var e=entries[key];++e.Epoch;e.Cancel?.Cancel();e.Loading=false;}
        wanted=keys;
        foreach(var city in next)if(!entries.ContainsKey(city.Key)){if(entries.Count>=64){string? old=entries.Keys.FirstOrDefault(k=>!wanted.Contains(k));if(old is not null)entries.Remove(old);}entries.Add(city.Key,new(city));}
        timer.Stop();if(wanted.Count>0)Tick();changed();
    }
    internal void Tick(){timer.Stop();foreach(string key in wanted.ToArray()){var e=entries[key];if(!e.Loading&&(e.Last==default||clock.GetUtcNow()-e.Last>=TimeSpan.FromMinutes(30))&&(e.Attempt==default||clock.GetUtcNow()-e.Attempt>=TimeSpan.FromMinutes(1)))_=Fetch(e);}Schedule();}
    private void Schedule(){timer.Stop();if(disposed)return;var now=clock.GetUtcNow();var due=wanted.Select(k=>entries[k]).Where(e=>!e.Loading).Select(e=>new[]{e.Last==default?now:e.Last+TimeSpan.FromMinutes(30),e.Attempt==default?now:e.Attempt+TimeSpan.FromMinutes(1)}.Max()).DefaultIfEmpty(DateTimeOffset.MaxValue).Min();if(due==DateTimeOffset.MaxValue)return;timer.Interval=TimeSpan.FromSeconds(Math.Clamp((due-now).TotalSeconds,1,1800));timer.Start();}
    internal void Refresh(string key){if(disposed||!wanted.Contains(key))return;var e=entries[key];if(!e.Loading&&(e.Attempt==default||clock.GetUtcNow()-e.Attempt>=TimeSpan.FromSeconds(30)))_=Fetch(e);}
    private async Task Fetch(Entry e){
        e.Loading=true;e.Attempt=clock.GetUtcNow();long epoch=++e.Epoch;using var cancel=new CancellationTokenSource();e.Cancel=cancel;
        try{var result=Parse(await fetch(Request(e.City),cancel.Token));if(disposed||e.Epoch!=epoch||!wanted.Contains(e.City.Key))return;e.Days=result;e.Last=clock.GetUtcNow();e.Error=false;}
        catch(OperationCanceledException)when(cancel.IsCancellationRequested){}
        catch(Exception error)when(error is HttpRequestException or OperationCanceledException or IOException or JsonException or InvalidOperationException or KeyNotFoundException){if(e.Epoch==epoch)e.Error=true;}
        finally{if(ReferenceEquals(e.Cancel,cancel))e.Cancel=null;if(e.Epoch==epoch){e.Loading=false;if(!disposed&&wanted.Contains(e.City.Key)){changed();Schedule();}}}
    }
    internal object? Read(string key)=>wanted.Contains(key)&&entries.TryGetValue(key,out var e)?new{standard="US EPA AQI",aggregation="daily maximum of hourly forecast",available=e.Days.Length>0,stale=e.Error,days=e.Days.Select(d=>new{date=d.Date,value=d.Value,label=d.Label,color=d.Color})}:null;
    internal string Information(string key)=>"空气质量：Open-Meteo / CAMS · US EPA AQI\n按城市当地日期取当天预报的最大小时值；不是中国 AQI 标准。"+(entries.TryGetValue(key,out var e)&&e.Error?"\n空气质量更新暂不可用，天气数据仍可使用。":"");
    public void Dispose(){if(disposed)return;disposed=true;timer.Stop();foreach(var e in entries.Values){++e.Epoch;e.Cancel?.Cancel();}wanted.Clear();entries.Clear();}
}
