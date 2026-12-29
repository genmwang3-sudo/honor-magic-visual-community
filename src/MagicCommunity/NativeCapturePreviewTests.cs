using System.IO;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Text.Json.Nodes;
using System.Text.Json;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace MagicCommunity;
internal static class NativeCapturePreviewTests
{
    internal static void Run(string fixture,Action<string,Action> check,Action<bool,string> expect)
    {
        string directory=Path.Combine(fixture,"capture-previews");Directory.CreateDirectory(directory);
        string noise=Path.Combine(directory,"owned-noise.png"),flat=Path.Combine(directory,"owned-flat.png");
        WriteImage(noise,true);WriteImage(flat,false);
        var time=DateTime.UtcNow;
        var offer=new NativeCaptureNotices.Offer("owned-noise",time);
        string Png(string path)=>NativeCaptureNotices.ScreenshotThumbnail(path)?.Split(',')[1]??"";
        string encoded=Png(noise),solid=Png(flat);
        var file=new FileInfo(noise);
        var media=new NativeCaptureNotices.Capture(noise,file.LastWriteTimeUtc.ToFileTimeUtc().ToString(),file.Length.ToString(),false,encoded);
        var captures=new NativeCaptureNotices();captures.Collect([offer],default,_=>media);
        string stored=captures.Find(NativeCaptureNotices.Key(offer))?.Png??"";
        File.WriteAllText(Path.Combine(directory,"encoding.json"),JsonSerializer.Serialize(new{
            imageEdge=128,noiseEncodedChars=encoded.Length,noiseStoredChars=stored.Length,flatEncodedChars=solid.Length,
            NativeCaptureNotices.ThumbnailLimit,NativeCaptureNotices.ThumbnailBudget,
            sourceCurrent=media.IsCurrent(),scope="Owned deterministic PNGs only; no real clipboard or notifications"}));
        check("capture-preview-high-entropy-image-fits-history-cap-and-is-retained",()=>{
            expect(encoded.Length>0&&encoded.Length<=NativeCaptureNotices.ThumbnailLimit,
                $"Valid 128px image encoded to {encoded.Length} characters; history accepts only {NativeCaptureNotices.ThumbnailLimit}");
            expect(stored==encoded&&stored.Length>0,"A valid capture became a permanent placeholder");
            expect(solid.Length>0&&solid.Length<=NativeCaptureNotices.ThumbnailLimit,"Flat image preview disappeared");
        });
        NativeCaptureNotices.Capture Media(string path,string png="")
        {
            var f=new FileInfo(path);
            return new(path,f.LastWriteTimeUtc.ToFileTimeUtc().ToString(),f.Length.ToString(),false,png);
        }
        NativeCaptureNotices.Offer Offer(string id,int seconds=0)=>new(id,time.AddSeconds(seconds));
        NativeSystemPanel Panel(NativeCaptureNotices history)
        {
            var provider=JsonSerializer.SerializeToElement(new{available=true,access="allowed",canClearAll=true,notifications=Array.Empty<object>()});
            var panel=NativeSystemPanel.Build("@magic/notifications",new(default,default,new Dictionary<string,JsonElement>{{"notifications",provider}}));
            history.Attach(panel);return panel;
        }
        string Key(NativeCaptureNotices.Offer offer)=>NativeCaptureNotices.Key(offer);
        check("capture-preview-portrait-landscape-and-extreme-aspects-remain-bounded",()=>{
            foreach(var size in new[]{(257,89),(89,257),(1,1024),(1024,1)})
            {
                string path=Path.Combine(directory,$"owned-{size.Item1}x{size.Item2}.png");WriteImage(path,true,size.Item1,size.Item2);
                string png=Png(path);expect(png.Length>0&&png.Length<=NativeCaptureNotices.ThumbnailLimit,"Aspect fixture exceeded wire limit");
                using var stream=new MemoryStream(Convert.FromBase64String(png));
                var image=BitmapDecoder.Create(stream,BitmapCreateOptions.PreservePixelFormat,BitmapCacheOption.OnLoad).Frames[0];
                expect(image.PixelWidth<=128&&image.PixelHeight<=128,"Preview decoder exceeded 128px");
                expect(Math.Abs(image.PixelWidth/(double)image.PixelHeight-size.Item1/(double)size.Item2)<=Math.Max(1,size.Item1/(double)size.Item2)*.04||Math.Min(image.PixelWidth,image.PixelHeight)==1,"Preview aspect changed");
            }
        });
        check("capture-preview-recovery-preserves-original-file-source-and-actions",()=>{
            long clock=0;var history=new NativeCaptureNotices(previewClock:()=>clock);var a=Offer("original-source");
            history.Collect([a],default,_=>Media(noise));string key=Key(a),source=history.SourceId(key);
            var before=history.WindowsSources(key);int reads=0;
            var changed=history.RecoverPreviews([key,key,"capture:missing"],default,original=>{
                ++reads;expect(original.Path==noise&&original.IsCurrent(),"Recovery retargeted its original file");
                return Png(original.Path);
            });
            var panel=Panel(history);var restored=history.Find(key)!;
            expect(reads==1&&changed.SequenceEqual([key])&&restored.Png.Length>0,"Known file was not recovered once");
            expect(history.HistoryUsage.Count==1&&history.SourceId(key)==source&&history.WindowsSources(key)!.Value.Ids.SequenceEqual(before!.Value.Ids),"Recovery changed Windows alias/removal identity");
            expect(history.OpenPath(key,a.AppId)==noise&&panel.Commands["notification:"+key].Arguments["notificationId"]!.GetValue<string>()==key&&panel.Commands["capture:"+key].Local=="notification-capture-copy","Open/copy changed capture identity");
            history.RecoverPreviews([key],default,_=>throw new Exception("Cooldown did not suppress duplicate decode"));
            File.WriteAllText(Path.Combine(directory,"recovered-panel.json"),panel.Data.ToJsonString());
        });
        check("capture-preview-budget-eviction-recovers-six-requested-old-images-without-growing-budget",()=>{
            var history=new NativeCaptureNotices();var offers=Enumerable.Range(0,32).Select(i=>Offer("budget-"+i,i)).ToArray();
            for(int i=0;i<32;i++)
            {
                string path=Path.Combine(directory,"budget-"+i+".png");
                if(i<6)File.Copy(noise,path);
                var capture=i<6?Media(path,encoded):new NativeCaptureNotices.Capture(path,"1","100",false,encoded);
                history.Collect([offers[i]],default,_=>capture);
            }
            expect(history.Find(Key(offers[0]))!.Png.Length==0,"Fixture did not exercise budget eviction");
            int reads=0;var changed=history.RecoverPreviews(offers.Select(Key),default,original=>{reads++;return Png(original.Path);});
            expect(reads==NativeCaptureNotices.PreviewBatchLimit&&changed.Length==6,"Recovery batch was not capped at six");
            expect(offers.Take(6).All(o=>history.Find(Key(o))!.Png.Length>0),"Recovery priority immediately re-evicted the requested batch");
            expect(history.HistoryUsage.Count==32&&history.HistoryUsage.ThumbnailChars<=NativeCaptureNotices.ThumbnailBudget,"Recovery exceeded history budget");
            var panel=Panel(history);expect(System.Text.Encoding.UTF8.GetByteCount(panel.Data.ToJsonString())<512*1024,"Recovery exceeded panel frame budget");
            File.WriteAllText(Path.Combine(directory,"budget-panel.json"),panel.Data.ToJsonString());
        });
        check("capture-preview-invalid-missing-and-permission-failures-stay-placeholder-and-bound-retries",()=>{
            long clock=0;var diagnostics=new List<string>();var history=new NativeCaptureNotices((name,value)=>diagnostics.Add(JsonSerializer.Serialize(value)),()=>clock);
            var a=Offer("permission");history.Collect([a],default,_=>Media(noise));int reads=0;
            string Reject(NativeCaptureNotices.Capture _){reads++;throw new UnauthorizedAccessException("Owned injected denial");}
            history.RecoverPreviews([Key(a)],default,Reject);clock+=NativeCaptureNotices.PreviewCooldownMs;
            history.RecoverPreviews([Key(a)],default,Reject);clock+=NativeCaptureNotices.PreviewCooldownMs;
            history.RecoverPreviews([Key(a)],default,_=>throw new Exception("Failure cap did not stop decode"));
            expect(reads==2&&history.Find(Key(a))!.Png.Length==0&&diagnostics.Any(s=>s.Contains("decode-UnauthorizedAccessException")),"Permission failure was not bounded/diagnosed honestly");
            clock+=NativeCaptureNotices.PreviewFailureCooldownMs;
            history.RecoverPreviews([Key(a)],default,_=>{reads++;return encoded;});
            expect(reads==3&&history.Find(Key(a))!.Png.Length>0,"A later explicit view request could not recover after transient failure");
            var missing=Offer("missing",1);history.Collect([missing],default,_=>new(Path.Combine(directory,"does-not-exist.png"),"1","1",false,""));
            history.RecoverPreviews([Key(missing)],default,_=>throw new Exception("Missing file was decoded"));
            expect(history.Find(Key(missing))!.Png.Length==0,"Missing file got an unrelated preview");
            string invalid=Path.Combine(directory,"invalid.png");File.WriteAllText(invalid,"owned non-image");
            var bad=Offer("bad-image",2);history.Collect([bad],default,_=>Media(invalid));
            history.RecoverPreviews([Key(bad)],default);
            expect(history.Find(Key(bad))!.Png.Length==0&&diagnostics.Any(s=>s.Contains("decode-")),"Corrupt PNG did not stay a placeholder");
        });
        check("capture-preview-file-change-during-decode-is-never-published-or-retargeted",()=>{
            string path=Path.Combine(directory,"changed-during-read.png");File.Copy(noise,path);
            var history=new NativeCaptureNotices();var a=Offer("changed");history.Collect([a],default,_=>Media(path));
            history.RecoverPreviews([Key(a)],default,_=>{File.AppendAllText(path,"changed");return encoded;});
            expect(history.Find(Key(a))!.Png.Length==0&&history.Find(Key(a))!.Path==path,"Changed source was published/retargeted");
            bool rejected=false;try{history.OpenPath(Key(a),a.AppId);}catch(InvalidOperationException){rejected=true;}
            expect(rejected,"Changed file remained actionable");
        });
        check("capture-preview-clear-dismiss-and-cancellation-do-not-resurrect-inflight-work",()=>{
            foreach(bool clear in new[]{false,true})
            {
                var history=new NativeCaptureNotices();var a=Offer(clear?"clear":"dismiss");history.Collect([a],default,_=>Media(noise));
                var changed=history.RecoverPreviews([Key(a)],default,_=>{if(clear)history.ClearSelected(new HashSet<string>{Key(a)});else history.Remove(Key(a));return encoded;});
                expect(changed.Length==0&&history.HistoryUsage.Count==0,"In-flight preview resurrected a dismissed/cleared capture");
            }
            using var stop=new CancellationTokenSource();var cancelled=new NativeCaptureNotices();var b=Offer("cancelled");cancelled.Collect([b],default,_=>Media(noise));
            bool thrown=false;try{cancelled.RecoverPreviews([Key(b)],stop.Token,_=>{stop.Cancel();return encoded;});}catch(OperationCanceledException){thrown=true;}
            expect(thrown&&cancelled.Find(Key(b))!.Png.Length==0,"Cancelled decode published a preview");
            cancelled.RecoverPreviews(["capture:unknown"],default,_=>throw new Exception("Unknown identity was decoded"));
        });
        check("capture-preview-new-arrival-during-recovery-keeps-independent-history",()=>{
            var history=new NativeCaptureNotices();var a=Offer("first");var b=Offer("new",1);history.Collect([a],default,_=>Media(noise));
            history.RecoverPreviews([Key(a)],default,_=>{history.Collect([b],default,_=>Media(flat,solid));return encoded;});
            expect(history.HistoryUsage.Count==2&&history.Find(Key(a))!.Path==noise&&history.Find(Key(b))!.Path==flat&&history.Find(Key(a))!.Png.Length>0,"New arrival replaced/misdirected recovery");
            var panel=Panel(history);File.WriteAllText(Path.Combine(directory,"native-panel.json"),panel.Data.ToJsonString());
        });
        check("capture-preview-session-offer-guard-deduplicates-and-clears-real-pending-queue",()=>{
            var history=new NativeCaptureNotices();var a=Offer("offered");history.Collect([a],default,_=>Media(noise));
            var session=(NativeSystemUiSession)RuntimeHelpers.GetUninitializedObject(typeof(NativeSystemUiSession));
            const BindingFlags flags=BindingFlags.Instance|BindingFlags.NonPublic;
            void Set(string name,object? value)=>typeof(NativeSystemUiSession).GetField(name,flags)!.SetValue(session,value);
            using var stop=new CancellationTokenSource();
            Set("captureNotices",history);Set("captureGate",new object());Set("currentGate",new object());
            Set("capturePending",new NativeCaptureQueue());var pending=new NativeCaptureQueue();Set("capturePreviewPending",pending);
            Set("captureRunning",true);Set("captureCollect",Task.CompletedTask);Set("captureOffers",Array.Empty<NativeCaptureNotices.Offer>());Set("captureIds",Array.Empty<string>());
            Set("stop",stop);Set("currentToken","owned-token");Set("currentKind","@magic/notifications");Set("currentPanel",Panel(history));
            var popup=(CompositionPopupSession)RuntimeHelpers.GetUninitializedObject(typeof(CompositionPopupSession));
            var receiptType=typeof(CompositionPopupSession).GetNestedType("Receipt",BindingFlags.NonPublic)!;
            var receipt=Activator.CreateInstance(receiptType,["owned-token","@magic/notifications"])!;
            typeof(CompositionPopupSession).GetField("current",flags)!.SetValue(popup,receipt);
            typeof(CompositionPopupSession).GetField("images",flags)!.SetValue(popup,new Dictionary<string,ApplicationIconSource>());
            popup.InlinePng=id=>(string?)typeof(NativeSystemUiSession).GetMethod("Image",flags)!.Invoke(session,[id]);
            object Request(string id,string token)=>popup.Icons(JsonSerializer.SerializeToElement(new{token,keys=new[]{"capture-preview:"+id}}));
            bool expired=false;try{Request(Key(a),"wrong-token");}catch(InvalidDataException){expired=true;}
            Request("capture:unoffered","owned-token");
            expect(expired&&pending.Count==0,"Stale/unoffered capture triggered disk work");
            for(int i=0;i<100;i++)Request(Key(a),"owned-token");
            expect(pending.Count==1&&pending.Take().Single()==a,"Duplicate requests produced extra in-flight work");
            Set("currentToken",null);Request(Key(a),"owned-token");
            typeof(NativeSystemUiSession).GetMethod("ClearCaptureNotices",flags)!.Invoke(session,[new HashSet<string>{Key(a)}]);
            pending.Complete([a]);expect(pending.Count==0&&pending.Take().Length==0&&history.HistoryUsage.Count==0,"Clear retained preview jobs");
            var released=(Task)typeof(NativeSystemUiSession).GetMethod("StopCaptureNotices",flags)!.Invoke(session,[])!;released.GetAwaiter().GetResult();
            expect(pending.Count==0,"Exit retained preview jobs");
        });
    }
    private static void WriteImage(string path,bool noise,int width=128,int height=128)
    {
        byte[] pixels=new byte[width*height*4];new Random(7193).NextBytes(pixels);
        for(int i=0;i<pixels.Length;i+=4){if(!noise)pixels[i]=pixels[i+1]=pixels[i+2]=170;pixels[i+3]=255;}
        var image=BitmapSource.Create(width,height,96,96,PixelFormats.Bgra32,null,pixels,width*4);
        var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(image));using var stream=File.Create(path);encoder.Save(stream);
    }
}
