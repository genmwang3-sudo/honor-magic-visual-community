using System.Text.Json;
using static MagicCommunity.NativeSystemPanel;
namespace MagicCommunity;

internal static class NativeCaptureHistoryTests
{
    internal static void Run(string fixtureRoot,Action<string,Action> check,Action<bool,string> expect)
    {
        var time=new DateTime(2026,11,30,8,0,0,DateTimeKind.Utc);
        NativeCaptureNotices.Capture Media(int n,string png="")=>new($@"C:\owned-captures\Screen {n}.png",n.ToString(),"100",false,png);
        NativeCaptureNotices.Offer Offer(string id,int seconds)=>new(id,time.AddSeconds(seconds)){Detail="已复制并保存",AppName="截图工具"};
        JsonElement Provider(params NativeCaptureNotices.Offer[] offers)=>JsonSerializer.SerializeToElement(new{available=true,access="allowed",canClearAll=true,notifications=offers.Select(o=>new{id=o.Id,createdFileTime=o.CreatedUtc.ToFileTimeUtc().ToString(),appId=o.AppId,appName=o.AppName,text=new[]{o.Detail}})});
        NativeSystemPanel Panel(JsonElement provider)=>NativeSystemPanel.Build("@magic/notifications",new(default,default,new Dictionary<string,JsonElement>{["notifications"]=provider}));
        check("capture-history-keeps-each-observed-image-and-recording-after-windows-replacement",()=>{
            var captures=new NativeCaptureNotices();var a=Offer("same-id",0);var b=Offer("same-id",1);var c=Offer("video",2);
            captures.Collect([a],default,_=>Media(1));captures.Collect([b],default,_=>Media(2));captures.Collect([c],default,_=>Media(3) with{Path=@"C:\owned-captures\Clip.mp4",Video=true});captures.Collect([],default);
            expect(captures.HistoryUsage.Count==3&&captures.Find(NativeCaptureNotices.Key(a))?.Path==Media(1).Path&&captures.Find(NativeCaptureNotices.Key(b))?.Path==Media(2).Path&&captures.Find("same-id")?.Path==Media(2).Path,"A reused ID replaced an older media reference");
            var panel=Panel(Provider(c));captures.Attach(panel);captures.Attach(panel);
            var rows=panel.Data["rows"]!.AsArray();expect(rows.Count(r=>r?["captureHistory"]?.GetValue<bool>()==true)==3&&rows.Select(r=>r!["id"]!.GetValue<string>()).Distinct().Count()==rows.Count,"A source replacement or repeat projection duplicated/dropped history");
            foreach(var offer in new[]{a,b,c}){string id=NativeCaptureNotices.Key(offer);expect(panel.Commands["notification:"+id].Arguments["notificationId"]!.GetValue<string>()==id&&panel.Commands["capture:"+id].Arguments["notificationId"]!.GetValue<string>()==id,"Open/copy command targets the latest capture instead of its own record");}
        });
        check("capture-unresolved-keeps-original-windows-activation-identity",()=>{
            var captures=new NativeCaptureNotices();var offer=Offer("original-source",0);captures.Collect([offer],default,_=>null);string key=NativeCaptureNotices.Key(offer);
            expect(captures.OpenPath(key,offer.AppId) is null&&captures.SourceId(key)==offer.Id,"Unresolved capture lost its normal Windows source identity");
            bool rejected=false;try{captures.OpenPath(key,"another-app");}catch(InvalidOperationException){rejected=true;}expect(rejected,"Capture history accepted another application identity");
        });
        check("capture-history-deduplicates-a-file-and-does-not-redecode-existing-offers",()=>{
            var captures=new NativeCaptureNotices();int decoded=0;var a=Offer("one",0);var b=Offer("duplicate",1);
            NativeCaptureNotices.Capture Resolve(NativeCaptureNotices.Offer _){++decoded;return Media(1);}
            captures.Collect([a],default,Resolve);captures.Collect([a],default,Resolve);captures.Collect([b],default,Resolve);
            expect(decoded==2&&captures.HistoryUsage.Count==1&&captures.Find("duplicate")?.Path==Media(1).Path,"Duplicate Windows offers created extra captures or repeated decode");
            for(int i=0;i<600;++i)captures.Collect([Offer("alias-"+i,i+2)],default,_=>Media(1));
            expect(captures.HistoryUsage.Count==1&&captures.HistoryUsage.Aliases<=128&&captures.HistoryUsage.Hidden<=128,"Repeated equivalent source IDs grew unbounded alias/tombstone tables");
        });
        check("capture-history-bounds-records-thumbnails-and-wire-size",()=>{
            var captures=new NativeCaptureNotices();for(int i=0;i<80;++i){int n=i;captures.Collect([Offer("capture-"+i,i)],default,_=>Media(n,new string('A',16_000)));}
            expect(captures.HistoryUsage.Count==NativeCaptureNotices.HistoryLimit&&captures.HistoryUsage.ThumbnailChars<=NativeCaptureNotices.ThumbnailBudget,"Capture history grew without a resource bound");
            var panel=Panel(Provider());captures.Attach(panel);expect(panel.Data["rows"]!.AsArray().Count<=192&&System.Text.Encoding.UTF8.GetByteCount(panel.Data.ToJsonString())<512*1024,"Capture panel exceeded its renderer/transport limit");
        });
        check("capture-history-dismiss-and-clear-do-not-resurrect-live-or-inflight-captures",()=>{
            var captures=new NativeCaptureNotices();var a=Offer("one",0);var b=Offer("two",1);
            captures.Collect([a],default,_=>Media(1));string key=NativeCaptureNotices.Key(a);expect(captures.Remove(key),"Capture dismissal did not remove its own record");
            captures.Collect([a],default,_=>throw new Exception("Dismissed media was decoded again"));var panel=Panel(Provider(a));captures.Attach(panel);expect(!panel.Data["rows"]!.AsArray().Any(r=>r?["id"]?.GetValue<string>()=="notification:one"),"Dismissed Windows source returned as an ordinary row");
            captures.Collect([b],default,o=>{captures.Clear([b]);return Media(2);});expect(captures.HistoryUsage.Count==0,"A result completed after clear and repopulated history");
            captures.Collect([b],default,_=>throw new Exception("Cleared inflight media was decoded again"));
        });
        check("capture-pending-queue-retains-intermediate-offers-and-is-bounded",()=>{
            var queue=new NativeCaptureQueue();var a=Offer("one",0);var b=Offer("two",1);queue.Add([a],_=>false);var first=queue.Take();queue.Add([a,b],_=>false);expect(queue.Count==2&&first.SequenceEqual([a]),"A second snapshot discarded the first in-flight capture");queue.Complete(first);expect(queue.Take().SequenceEqual([b]),"Intermediate capture queue lost its unique work");queue.Complete([b]);
            queue.Add(Enumerable.Range(0,150).Select(i=>Offer("burst-"+i,i)),_=>false);expect(queue.Count==NativeCaptureQueue.Limit,"Capture queue grew without bound");var retained=queue.Clear();expect(retained.Length==NativeCaptureQueue.Limit&&queue.Count==0&&queue.Take().Length==0,"Queue clear left outstanding work");
        });
        check("capture-history-keeps-a-notice-without-inventing-media-on-a-match-failure",()=>{
            var captures=new NativeCaptureNotices();var a=Offer("no-file",0);captures.Collect([a],default,_=>null);var panel=Panel(Provider());captures.Attach(panel);
            string key=NativeCaptureNotices.Key(a);expect(captures.HistoryUsage.Count==1&&captures.Find(key) is null&&panel.Commands.ContainsKey("notification:"+key)&&!panel.Commands.ContainsKey("capture:"+key),"Unresolved capture was silently discarded or a file was fabricated");
        });
        check("capture-history-body-opens-its-own-unchanged-file-and-rejects-retargeting",()=>{
            string root=System.IO.Path.Combine(fixtureRoot,"capture-history-files");System.IO.Directory.CreateDirectory(root);
            // Owned test resources, no viewer launch or system clipboard write.
            string path=System.IO.Path.Combine(root,"capture.png");System.IO.File.WriteAllBytes(path,[1,2,3]);var file=new System.IO.FileInfo(path);
            var captures=new NativeCaptureNotices();var offer=Offer("open",0);var media=new NativeCaptureNotices.Capture(path,file.LastWriteTimeUtc.ToFileTimeUtc().ToString(),file.Length.ToString(),false,"");
            captures.Collect([offer],default,_=>media);expect(captures.OpenPath(NativeCaptureNotices.Key(offer),offer.AppId)==path,"History body did not resolve the original stored file");
            System.IO.File.AppendAllText(path,"changed");bool rejected=false;try{captures.OpenPath(NativeCaptureNotices.Key(offer),offer.AppId);}catch(InvalidOperationException){rejected=true;}expect(rejected,"A changed historical file opened without revalidation");
        });
    }
}
