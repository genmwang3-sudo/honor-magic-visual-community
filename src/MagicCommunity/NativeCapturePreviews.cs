using System.Diagnostics;
using System.IO;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;
internal sealed partial class NativeCaptureNotices
{
    internal const int PreviewBatchLimit=6, PreviewFailureLimit=2, PreviewCooldownMs=3000, PreviewFailureCooldownMs=30_000;
    private readonly Action<string,object>? diagnostic;
    private readonly Func<long> previewClock;
    private sealed record PreviewAttempt(long Sequence,long Started,int Failures);
    private readonly Dictionary<string,PreviewAttempt> previewAttempts=new(StringComparer.Ordinal);
    internal NativeCaptureNotices(Action<string,object>? diagnostic=null,Func<long>? previewClock=null)
    {this.diagnostic=diagnostic;this.previewClock=previewClock??(()=>Environment.TickCount64);}

    // Fit the actual history/wire limit before publishing. PNG entropy varies
    // widely at the same pixel dimensions; never discard a valid large preview.
    private static string? EncodePreview(BitmapSource source)
    {
        int edge=Math.Max(source.PixelWidth,source.PixelHeight);
        foreach(int limit in new[]{128,96,64,48,32})
        {
            double scale=Math.Min(1,limit/(double)edge);
            BitmapSource image=scale<1?new TransformedBitmap(source,new ScaleTransform(scale,scale)):source;
            var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(image));
            using var stream=new MemoryStream();encoder.Save(stream);
            if((stream.Length+2)/3*4<=ThumbnailLimit)
                return "data:image/png;base64,"+Convert.ToBase64String(stream.ToArray());
            if(edge<=limit&&limit==32)break;
        }
        return null;
    }
    private static string? VideoThumbnail(string path)
    {
        string? uri=ApplicationIconSource.ShellImage(path,thumbnail:true);
        int comma=uri?.IndexOf(',')??-1;if(comma<0||uri!.Length-comma-1>90_000)return null;
        using var stream=new MemoryStream(Convert.FromBase64String(uri[(comma+1)..]));
        var image=new BitmapImage();image.BeginInit();image.CacheOption=BitmapCacheOption.OnLoad;
        image.DecodePixelWidth=128;image.StreamSource=stream;image.EndInit();
        return EncodePreview(image);
    }
    private Capture ReadPreview(Capture media,string key,CancellationToken cancellation,Func<Capture,string>? read=null)
    {
        var timer=Stopwatch.StartNew();string status="file-unavailable",png="";
        cancellation.ThrowIfCancellationRequested();
        if(media.IsCurrent())
        {
            try
            {
                if(read is not null)png=read(media);
                else
                {
                    // Keep a read lock through thumbnail decoding for local saved captures.
                    using var verified=media.SnipDigest is null?null:media.OpenVerified();
                    string? uri=media.Video?VideoThumbnail(media.Path):ScreenshotThumbnail(media.Path);
                    int comma=uri?.IndexOf(',')??-1;if(comma>=0)png=uri![(comma+1)..];
                }
                status=png.Length>0?"ready":"decode-empty";
                if(png.Length>ThumbnailLimit){png="";status="over-limit";}
            }
            catch(Exception error)when(error is not (OperationCanceledException or OutOfMemoryException))
            {status="decode-"+error.GetType().Name;}
            cancellation.ThrowIfCancellationRequested();
            if(!media.IsCurrent()){png="";status="file-changed";}
        }
        diagnostic?.Invoke("notification_capture_preview",new{id=key,status,media.Video,previewChars=png.Length,
            elapsedMs=Math.Round(timer.Elapsed.TotalMilliseconds,1)});
        return media with{Png=png};
    }
    private void ReportResolution(string key)
    {
        var record=FindNotice(key);if(record is null)return;
        diagnostic?.Invoke("notification_capture_resolved",new{id=key,mediaResolved=record.Media is not null,
            video=record.Media?.Video??false,previewChars=record.Media?.Png.Length??0,
            historyCount=HistoryUsage.Count,thumbnailChars=HistoryUsage.ThumbnailChars});
    }
    private void TrimThumbnails(IReadOnlySet<string>? preferred=null)
    {
        int chars=0;
        foreach(int i in Enumerable.Range(0,history.Count).OrderBy(i=>preferred?.Contains(history[i].Id)==true?0:1))
            if(history[i].Media is {} stored)
            {
                if(stored.Png.Length>ThumbnailLimit||chars+stored.Png.Length>ThumbnailBudget)
                    history[i]=history[i] with{Media=stored with{Png=""}};
                else chars+=stored.Png.Length;
            }
    }
    internal string[] RecoverPreviews(IEnumerable<string> keys,CancellationToken cancellation,Func<Capture,string>? read=null)
    {
        var targets=new List<Notice>();long epoch,now=previewClock();
        lock(historyGate)
        {
            epoch=historyEpoch;
            foreach(string stale in previewAttempts.Keys.Where(k=>!history.Any(n=>n.Id==k)).ToArray())previewAttempts.Remove(stale);
            foreach(string key in keys.Distinct(StringComparer.Ordinal).Take(PreviewBatchLimit))
            {
                var record=history.FirstOrDefault(n=>n.Id==key);if(record?.Media is null)continue;
                previewAttempts.TryGetValue(key,out var prior);
                if(prior?.Sequence==record.Sequence)
                {
                    int cooldown=prior.Failures>=PreviewFailureLimit?PreviewFailureCooldownMs:PreviewCooldownMs;
                    if(now-prior.Started<cooldown)continue;
                    if(prior.Failures>=PreviewFailureLimit)prior=prior with{Failures=0};
                }
                previewAttempts[key]=new(record.Sequence,now,prior?.Sequence==record.Sequence?prior.Failures:0);
                targets.Add(record);
            }
        }
        var preferred=targets.Select(n=>n.Id).ToHashSet(StringComparer.Ordinal);
        var changed=new List<string>();
        foreach(var record in targets)
        {
            cancellation.ThrowIfCancellationRequested();
            var updated=ReadPreview(record.Media!,record.Id,cancellation,read);
            // Keep filesystem metadata work outside the panel's state gate.
            if(!updated.IsCurrent())updated=updated with{Png=""};
            cancellation.ThrowIfCancellationRequested();
            lock(historyGate)
            {
                int index=history.FindIndex(n=>n.Id==record.Id&&n.Sequence==record.Sequence);
                if(epoch!=historyEpoch||index<0||history[index].Media is not {} current||!SameFile(current,record.Media!))continue;
                // Publish only the same identified record. No replacement or
                // latest-file resolution is performed by recovery.
                if(previewAttempts.TryGetValue(record.Id,out var prior))
                    previewAttempts[record.Id]=prior with{Failures=updated.Png.Length==0?prior.Failures+1:0};
                history[index]=history[index] with{Media=updated};TrimThumbnails(preferred);
                changed.Add(record.Id);
            }
            ReportResolution(record.Id);
        }
        return changed.ToArray();
    }
}
