using System.Text.Json;
using System.Windows;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private readonly NativeCaptureNotices captureNotices;
    private readonly object captureGate = new();
    private string[] captureIds = [];
    private NativeCaptureNotices.Offer[] captureOffers = [];
    private readonly NativeCaptureQueue capturePending = new();
    private readonly NativeCaptureQueue capturePreviewPending = new();
    private bool captureRunning;
    private Task captureCollect = Task.CompletedTask;
    private string captureBanner = "";

    private void QueueCaptureNotices(JsonElement provider)
    {
        var offers = NativeCaptureNotices.Offers(provider);
        var ids = offers.Select(NativeCaptureNotices.Key).ToArray();
        lock (captureGate)
        {
            if(Volatile.Read(ref closing)!=0||stop.IsCancellationRequested)return;
            if (ids.SequenceEqual(captureIds, StringComparer.Ordinal)) return;
            captureIds = ids;
            captureOffers = offers;
            capturePending.Add(offers,captureNotices.Known);
            if(captureRunning)return;
            captureRunning=true;
            captureCollect=Task.Run(CollectCaptureNotices);
        }
    }

    private async Task CollectCaptureNotices()
    {
        while(true){
            NativeCaptureNotices.Offer[] offers,previews;
            lock(captureGate){offers=capturePending.Take();previews=capturePreviewPending.Take();if(offers.Length+previews.Length==0||stop.IsCancellationRequested){captureRunning=false;return;}}
            try{
                var changed=captureNotices.Collect(offers,stop.Token);
                foreach(string id in changed)if(captureNotices.FindNotice(id) is {Media:{} media} notice){
                    bool current;lock(captureGate)current=captureOffers.Any(o=>NativeCaptureNotices.Key(o)==notice.Id);
                    if(current)await SendCapturePreview(notice.Offer.Id,media).ConfigureAwait(false);
                }
                var recovered=captureNotices.RecoverPreviews(previews.Select(NativeCaptureNotices.Key),stop.Token);
                if(changed.Length+recovered.Length>0)await RefreshCapturePreviews().ConfigureAwait(false);
            }catch(OperationCanceledException){}
             catch(Exception error)when(error is not OutOfMemoryException){log("notification_capture_unavailable",new{type=error.GetType().Name});}
            finally{lock(captureGate){capturePending.Complete(offers);capturePreviewPending.Complete(previews);}}
        }
    }

    private void QueueCapturePreview(string id,string token)
    {
        lock(currentGate)if(token.Length==0||currentToken!=token||currentKind!="@magic/notifications"||
            currentPanel?.Commands.GetValueOrDefault("capture:"+id)?.Local!="notification-capture-copy")return;
        lock(captureGate)
        {
            if(Volatile.Read(ref closing)!=0||stop.IsCancellationRequested||
                captureNotices.FindNotice(id) is not {Media:{}} record)return;
            capturePreviewPending.Add([record.Offer],_=>false);
            if(captureRunning)return;
            captureRunning=true;captureCollect=Task.Run(CollectCaptureNotices);
        }
    }

    private Task RefreshCapturePreviews()=>RefreshNotificationPanel();

    private HashSet<string> CaptureClearSnapshot(){lock(captureGate)return captureNotices.Keys().Concat(capturePending.Keys()).Concat(captureOffers.Select(NativeCaptureNotices.Key)).ToHashSet(StringComparer.Ordinal);}
    private void ClearCaptureNotices(IReadOnlySet<string> keys){lock(captureGate){capturePending.Remove(keys);capturePreviewPending.Remove(keys);captureNotices.ClearSelected(keys);}}

    private Task StopCaptureNotices()
    {
        lock(captureGate){captureNotices.Clear(capturePending.Clear().Concat(capturePreviewPending.Clear()).Concat(captureOffers));captureOffers=[];captureIds=[];return captureCollect;}
    }

    private async Task ClearCaptureNotifications(bool windows,string token)
    {
        var snapshot=CaptureClearSnapshot();
        if(!await BeginNotificationClear(token))return;
        JsonElement? provider=null;
        try{
            provider=windows?await NativeCaptureWindowsActions.Clear((op,args)=>backend.Request(op,args,stop.Token)):null;
            ClearCaptureNotices(snapshot);
        }catch(Exception error)when(error is not (OperationCanceledException or OutOfMemoryException)){
            EndNotificationClear(token);await RefreshNotificationPanel(token);
            if(error is NativeCaptureWindowsActions.ClearRejectedException rejected)
                throw new NativeSystemRequestException(rejected.Message,rejected.ErrorCode,"notifications-clear");
            throw;
        }finally{EndNotificationClear(token);}
        await RefreshNotificationPanel(token,provider);
    }
    private async Task DismissCaptureNotification(string id,string token)
    {
        try{
            var provider=await NativeCaptureWindowsActions.Dismiss(captureNotices,id,(op,args)=>backend.Request(op,args,stop.Token));
            await RefreshNotificationPanel(token,provider);
        }catch(Exception error)when(error is not (OperationCanceledException or OutOfMemoryException)){await RefreshNotificationPanel(token);throw;}
    }

    internal async Task PublishSavedSnip(NativeCaptureNotices.Capture capture)
    {
        try
        {
            NativeCaptureNotices.Notice? notice;
            lock(captureGate)
            {
                if(stop.IsCancellationRequested)return;
                notice=captureNotices.AddSnip(capture,stop.Token);
            }
            if(notice is not {Media:{} media})return;
            try
            {
                if(!NotificationBannersMuted)
                    await send(new{type="notification-capture",id=notice.Id,saved=true,
                        title=notice.Offer.AppName,text=notice.Offer.Detail,appId=notice.Offer.AppId,
                        time=notice.Offer.CreatedUtc.ToLocalTime().ToString("HH:mm",System.Globalization.CultureInfo.InvariantCulture),
                        capture=new{path=media.Path,fileTime=media.FileTime,length=media.Length,video=false,png=media.Png}});
            }
            finally{await RefreshCapturePreviews();}
        }
        catch(OperationCanceledException){}
        catch(Exception error)when(error is not OutOfMemoryException){log("snip_notice_failed",new{type=error.GetType().Name});}
    }

    private Task SendCapturePreview(string id, NativeCaptureNotices.Capture capture) =>
        send(new
        {
            type = "notification-capture", id,
            capture = new { path = capture.Path, fileTime = capture.FileTime, length = capture.Length, video = capture.Video, png = capture.Png }
        });

    internal async Task CopyNotificationCapture(string id, NativeCaptureClipboard.Calls? calls=null)
    {
        if (captureNotices.Find(id) is not { } capture || !capture.IsCurrent())
            throw new InvalidOperationException("记录已清除或文件已变化。若记录仍在，请将原文件恢复到保存位置后重试。");
        var bitmap = await Task.Run(capture.ClipboardImage, stop.Token).ConfigureAwait(false);
        if(capture.SnipDigest is not null&&bitmap is null)throw new InvalidOperationException("原截图已变化或无法读取，请将原文件恢复到保存位置后重试。");
        bool Current()=>capture.IsCurrent()&&captureNotices.Find(id) is {} current&&current.Path==capture.Path&&current.SnipDigest==capture.SnipDigest;
        if (!Current()) throw new InvalidOperationException("记录已清除或文件已变化。若记录仍在，请将原文件恢复到保存位置后重试。");
        try
        {
            await ui.InvokeAsync(() => NativeCaptureClipboard.Publish(ui, capture.ClipboardData(bitmap), Current, stop.Token,calls)).Task.Unwrap();
        }
        catch (Exception error) when (error is not (OperationCanceledException or OutOfMemoryException))
        {
            log("notification_capture_copy_failed", new { type = error.GetType().Name, hresult = error.HResult,
                stage = error.Data["captureClipboardStage"] as string });
            throw;
        }
        await send(new { type = "card-notice", title = capture.Video ? "已复制录屏" : "已复制截图", text = "可在聊天窗口或其他应用中粘贴。" });
    }
}
