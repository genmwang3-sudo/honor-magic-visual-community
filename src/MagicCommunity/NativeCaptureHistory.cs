using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

// Session-only capture history. Windows may replace/remove its toast; it must
// not retarget a stored preview or drop an already observed capture with it.
internal sealed partial class NativeCaptureNotices
{
    internal const int HistoryLimit=32, ThumbnailLimit=24_000, ThumbnailBudget=192*1024;
    internal sealed record Notice(string Id, Offer Offer, Capture? Media, long Sequence);
    private readonly object historyGate=new();
    private readonly List<Notice> history=[];
    private readonly Dictionary<string,string> aliases=new(StringComparer.Ordinal);
    private readonly Queue<(string Source,string Target)> aliasOrder=new();
    private readonly HashSet<string> hidden=new(StringComparer.Ordinal);
    private readonly Queue<string> hiddenOrder=new();
    private long historyEpoch,historySequence;
    internal static string Key(Offer offer)=>"capture:"+Convert.ToHexString(SHA256.HashData(
        Encoding.UTF8.GetBytes(offer.Id+"\n"+offer.CreatedUtc.Ticks.ToString(CultureInfo.InvariantCulture))))[..32].ToLowerInvariant();
    internal Notice? FindNotice(string id){lock(historyGate){string key=aliases.GetValueOrDefault(id,id);return history.FirstOrDefault(n=>n.Id==key);}}
    internal bool Known(Offer offer){lock(historyGate){string key=Key(offer);return hidden.Contains(key)||history.Any(n=>n.Id==key)||aliases.TryGetValue(offer.Id,out var alias)&&history.Any(n=>n.Id==alias&&n.Offer.CreatedUtc==offer.CreatedUtc);}}
    internal (int Count,int ThumbnailChars,int Aliases,int Hidden) HistoryUsage {get{lock(historyGate)return(history.Count,history.Sum(n=>n.Media?.Png.Length??0),aliases.Count,hidden.Count);}}
    internal string? OpenPath(string id,string appId){var record=FindNotice(id);if(record is null)return null;if(!StringComparer.OrdinalIgnoreCase.Equals(appId,record.Offer.AppId))throw new InvalidOperationException("截图通知来源已变化。");if(record.Media is not {} media)return null;if(!media.IsCurrent())throw new InvalidOperationException("原截图或录屏文件已移动、更改、删除。");return media.Path;}
    internal string SourceId(string id)=>FindNotice(id)?.Offer.Id??id;
    internal string[] Keys(){lock(historyGate)return history.Select(n=>n.Id).ToArray();}
    internal (string AppId,string[] Ids)? WindowsSources(string id){lock(historyGate){var record=FindNotice(id);return record is null?null:(record.Offer.AppId,aliases.Where(p=>p.Value==record.Id).Select(p=>p.Key).Append(record.Offer.Id).Distinct(StringComparer.Ordinal).ToArray());}}
    internal void ClearSelected(IReadOnlySet<string> keys){lock(historyGate){foreach(string key in keys)Hide(key);history.RemoveAll(n=>keys.Contains(n.Id));foreach(var source in aliases.Where(p=>keys.Contains(p.Value)).Select(p=>p.Key).ToArray())aliases.Remove(source);}}
    private void Hide(string key){if(hidden.Add(key))hiddenOrder.Enqueue(key);while(hiddenOrder.Count>128)hidden.Remove(hiddenOrder.Dequeue());}
    private void Alias(string source,string target){if(aliases.GetValueOrDefault(source)==target)return;aliases[source]=target;aliasOrder.Enqueue((source,target));while(aliasOrder.Count>128){var old=aliasOrder.Dequeue();if(aliases.GetValueOrDefault(old.Source)==old.Target)aliases.Remove(old.Source);}}
    internal bool Remove(string id){lock(historyGate){var key=aliases.GetValueOrDefault(id,id);int count=history.RemoveAll(n=>n.Id==key);if(count==0)return false;Hide(key);foreach(var source in aliases.Where(p=>p.Value==key).Select(p=>p.Key).ToArray())aliases.Remove(source);return true;}}
    internal void Clear(IEnumerable<Offer>? pending=null){lock(historyGate){++historyEpoch;foreach(var n in history)Hide(n.Id);if(pending is not null)foreach(var offer in pending)Hide(Key(offer));history.Clear();aliases.Clear();aliasOrder.Clear();}}
    private static bool SameFile(Capture a,Capture b)=>StringComparer.OrdinalIgnoreCase.Equals(a.Path,b.Path)&&a.FileTime==b.FileTime&&a.Length==b.Length&&a.Video==b.Video;
    private string[] CollectHistory(Offer[] offers,CancellationToken cancellation,Func<Offer,Capture?>? resolve)
    {
        long epoch;lock(historyGate)epoch=historyEpoch;
        var changed=new List<string>();
        foreach(var offer in offers.OrderBy(o=>o.CreatedUtc)){
            cancellation.ThrowIfCancellationRequested();if(Known(offer))continue;
            // Match without excluding earlier paths: a duplicate Windows toast
            // must deduplicate to that file, not steal a different nearby file.
            var media=resolve is null?Resolve(offer,new HashSet<string>(StringComparer.OrdinalIgnoreCase),cancellation):resolve(offer);
            cancellation.ThrowIfCancellationRequested();
            lock(historyGate){
                if(epoch!=historyEpoch)return [];
                string key=Key(offer);if(hidden.Contains(key)||history.Any(n=>n.Id==key))continue;
                if(media is not null&&history.FirstOrDefault(n=>n.Media is {} prior&&prior.SnipDigest==media.SnipDigest&&SameFile(prior,media)) is {} duplicate){Alias(offer.Id,duplicate.Id);Hide(key);continue;}
                if(media is not null&&media.Png.Length>ThumbnailLimit)media=media with{Png=""};
                var bounded=offer with{AppName=offer.AppName[..Math.Min(256,offer.AppName.Length)],AppId=offer.AppId[..Math.Min(512,offer.AppId.Length)],Detail=offer.Detail[..Math.Min(512,offer.Detail.Length)]};
                history.Add(new(key,bounded,media,++historySequence));history.Sort((a,b)=>{int date=b.Offer.CreatedUtc.CompareTo(a.Offer.CreatedUtc);return date!=0?date:b.Sequence.CompareTo(a.Sequence);});Alias(offer.Id,key);changed.Add(key);
                while(history.Count>HistoryLimit){var last=history[^1];history.RemoveAt(history.Count-1);Hide(last.Id);}
                TrimThumbnails();
                var alive=history.Select(n=>n.Id).ToHashSet(StringComparer.Ordinal);foreach(var source in aliases.Where(p=>!alive.Contains(p.Value)).Select(p=>p.Key).ToArray())aliases.Remove(source);
            }
            ReportResolution(Key(offer));
        }
        return changed.ToArray();
    }
    private static long RowTime(JsonNode row)=>long.TryParse(row["createdFileTime"]?.GetValue<string>(),out long value)?value:0;
    private void AttachHistory(NativeSystemPanel panel)
    {
        Notice[] records;HashSet<string> suppressed;Dictionary<string,string> sources;
        lock(historyGate){records=history.ToArray();suppressed=new(hidden,StringComparer.Ordinal);sources=new(aliases,StringComparer.Ordinal);}
        var rows=panel.Data["rows"]!.AsArray();var oldCommands=new Dictionary<string,Command>(panel.Commands,StringComparer.Ordinal);
        var headers=new List<JsonNode>();var footers=new List<JsonNode>();var pairs=new List<(JsonNode Body,JsonNode? Dismiss)>();
        var dismissals=rows.OfType<JsonObject>().Where(r=>r["id"]!.GetValue<string>().StartsWith("dismiss:",StringComparison.Ordinal)).ToDictionary(r=>r["id"]!.GetValue<string>(),r=>(JsonNode)r,StringComparer.Ordinal);
        foreach(var row in rows.OfType<JsonObject>()){
            string id=row["id"]!.GetValue<string>();
            if(id.StartsWith("dismiss:",StringComparison.Ordinal))continue;
            if(id.StartsWith("notification:",StringComparison.Ordinal)){
                string source=id["notification:".Length..];
                if(row["captureHistory"]?.GetValue<bool>()==true)continue;
                string app=row["iconUmid"]?.GetValue<string>()??"";
                if(app.StartsWith(Package,StringComparison.OrdinalIgnoreCase)&&
                    (sources.ContainsKey(source)||long.TryParse(row["createdFileTime"]?.GetValue<string>(),out var stamp)&&stamp>0&&stamp<=DateTime.MaxValue.ToFileTimeUtc()&&suppressed.Contains(Key(new(source,DateTime.FromFileTimeUtc(stamp))))))continue;
                pairs.Add((row,dismissals.GetValueOrDefault("dismiss:"+source)));continue;
            }
            if(id is "windows-notifications" or "notification-settings" or "focus" or "quiet-settings")footers.Add(row);else headers.Add(row);
        }
        foreach(var record in records){
            string key=record.Id;
            var row=new JsonObject{["id"]="notification:"+key,["label"]=record.Offer.AppName,["detail"]=record.Offer.Detail,["control"]="button",["enabled"]=true,["iconUmid"]=record.Offer.AppId,["createdFileTime"]=record.Offer.CreatedUtc.ToFileTimeUtc().ToString(CultureInfo.InvariantCulture),["captureHistory"]=true};
            if(record.Media is {} media)row["capture"]=JsonSerializer.SerializeToNode(media,CaptureJson);
            var close=new JsonObject{["id"]="dismiss:"+key,["label"]="清除此通知",["control"]="button",["enabled"]=true};
            pairs.Add((row,close));
            oldCommands["notification:"+key]=Local("notification-open",new{notificationId=key,appId=record.Offer.AppId});
            oldCommands["dismiss:"+key]=Local("notification-capture-dismiss",new{notificationId=key});
            if(record.Media is not null)oldCommands["capture:"+key]=Local("notification-capture-copy",new{notificationId=key});
        }
        if(records.Length>0){
            bool windows=oldCommands.TryGetValue("clear",out var clear)&&(clear.Operation=="notifications-clear"||clear.Local=="notification-capture-clear"&&clear.Arguments["windows"]?.GetValue<bool>()==true);
            if(!headers.Any(r=>r["id"]?.GetValue<string>()=="clear"))headers.Add(new JsonObject{["id"]="clear",["label"]="清除全部",["control"]="button",["enabled"]=true});
            oldCommands["clear"]=Local("notification-capture-clear",new{windows});
        }
        foreach(var key in panel.Commands.Keys.Where(k=>k.StartsWith("notification:",StringComparison.Ordinal)||k.StartsWith("dismiss:",StringComparison.Ordinal)||k.StartsWith("capture:",StringComparison.Ordinal)).ToArray())panel.Commands.Remove(key);
        rows.Clear();foreach(var row in headers)rows.Add(row);
        int slots=Math.Max(0,(192-headers.Count-footers.Count)/2);
        foreach(var pair in pairs.OrderByDescending(p=>RowTime(p.Body)).Take(slots)){
            rows.Add(pair.Body);if(pair.Dismiss is not null)rows.Add(pair.Dismiss);
            string id=pair.Body["id"]!.GetValue<string>();if(oldCommands.TryGetValue(id,out var command))panel.Commands[id]=command;
            if(pair.Dismiss is not null&&oldCommands.TryGetValue(pair.Dismiss["id"]!.GetValue<string>(),out var close))panel.Commands[pair.Dismiss["id"]!.GetValue<string>()]=close;
            string copy="capture:"+id["notification:".Length..];if(oldCommands.TryGetValue(copy,out var copyCommand))panel.Commands[copy]=copyCommand;
        }
        foreach(var row in footers)rows.Add(row);if(records.Length>0)panel.Commands["clear"]=oldCommands["clear"];
    }
}

// One bounded pending set retains observed versions while a thumbnail is being
// decoded. A new snapshot must not cancel the previous screenshot's work.
internal sealed class NativeCaptureQueue
{
    internal const int Limit=64;
    private readonly Queue<string> queue=new();private readonly Dictionary<string,NativeCaptureNotices.Offer> pending=new(StringComparer.Ordinal);
    internal void Add(IEnumerable<NativeCaptureNotices.Offer> offers,Func<NativeCaptureNotices.Offer,bool> known){foreach(var offer in offers.OrderBy(o=>o.CreatedUtc)){string key=NativeCaptureNotices.Key(offer);if(known(offer)||pending.ContainsKey(key))continue;if(pending.Count>=Limit){if(queue.Count==0)continue;pending.Remove(queue.Dequeue());}pending.Add(key,offer);queue.Enqueue(key);}}
    internal NativeCaptureNotices.Offer[] Take(){var result=new List<NativeCaptureNotices.Offer>();while(queue.Count>0&&result.Count<6){string key=queue.Dequeue();if(pending.TryGetValue(key,out var offer))result.Add(offer);}return result.ToArray();}
    internal void Complete(IEnumerable<NativeCaptureNotices.Offer> offers){foreach(var offer in offers)pending.Remove(NativeCaptureNotices.Key(offer));}
    internal NativeCaptureNotices.Offer[] Clear(){var result=pending.Values.ToArray();queue.Clear();pending.Clear();return result;}
    internal void Remove(IReadOnlySet<string> keys){foreach(string key in keys)pending.Remove(key);var kept=queue.Where(k=>!keys.Contains(k)).ToArray();queue.Clear();foreach(string key in kept)queue.Enqueue(key);}
    internal string[] Keys()=>pending.Keys.ToArray();
    internal int Count=>pending.Count;
}
