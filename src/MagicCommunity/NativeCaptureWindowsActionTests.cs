using System.Text.Json;
namespace MagicCommunity;
internal static class NativeCaptureWindowsActionTests
{
    internal static void Run(Action<string,Action> check,Action<bool,string> expect)
    {
        var created=new DateTime(2026,11,30,8,0,0,DateTimeKind.Utc);
        NativeCaptureNotices.Offer Offer(string id)=>new(id,created);
        NativeCaptureNotices.Capture Media(int n)=>new(@"C:\OwnedCaptures\"+n+".png",n.ToString(),"5",false,"");
        JsonElement Provider(IEnumerable<NativeCaptureNotices.Offer> rows,bool allowed=true,string omission="")=>omission=="missing-array"
            ?JsonSerializer.SerializeToElement(new{available=allowed,access=allowed?"allowed":"denied"})
            :JsonSerializer.SerializeToElement(new{available=allowed,access=allowed?"allowed":"denied",notificationsIncomplete=omission=="incomplete",truncated=omission=="truncated",unreadableNotificationIdentities=omission=="identity-diagnostic"?1:0,unreadableNotificationDetails=omission=="detail-diagnostic"?1:0,notifications=rows.Select(o=>new{id=o.Id,appId=o.AppId,createdFileTime=o.CreatedUtc.ToFileTimeUtc().ToString()})});
        JsonElement Accepted(bool value)=>JsonSerializer.SerializeToElement(new{accepted=value});
        check("capture-dismiss-removes-live-windows-source-and-local-history",()=>{
            var notices=new NativeCaptureNotices();var offer=Offer("notification:1:live");notices.Collect([offer],default,_=>Media(1));var live=new List<NativeCaptureNotices.Offer>{offer};var calls=new List<string>();
            Task<JsonElement> Request(string op,object body){calls.Add(op);if(op=="notifications-read")return Task.FromResult(Provider(live));expect(op=="notifications-remove"&&JsonSerializer.SerializeToElement(body).GetProperty("notificationId").GetString()==offer.Id,"Canonical history ID sent to Windows instead of raw offered source");live.Clear();return Task.FromResult(Accepted(true));}
            var latest=NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(offer),Request).GetAwaiter().GetResult();expect(notices.HistoryUsage.Count==0&&live.Count==0&&calls.SequenceEqual(new[]{"notifications-read","notifications-remove","notifications-read"})&&latest!.Value.GetProperty("notifications").GetArrayLength()==0,"Live Windows notice/count was left behind");
        });
        check("capture-dismiss-history-only-or-reused-source-does-not-delete-another-notice",()=>{
            foreach(bool reused in new[]{false,true}){var notices=new NativeCaptureNotices();var old=Offer("notification:1:old");notices.Collect([old],default,_=>Media(1));var current=Offer("notification:1:new");int deletes=0;
                Task<JsonElement> Request(string op,object body){if(op=="notifications-remove")++deletes;return Task.FromResult(Provider(reused?[current]:[]));}
                NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(old),Request).GetAwaiter().GetResult();expect(deletes==0&&notices.HistoryUsage.Count==0,"Historical dismissal deleted a new Windows identity");}
        });
        check("capture-dismiss-failed-windows-delete-retains-history-and-raced-removal-succeeds",()=>{
            foreach(bool vanished in new[]{false,true}){var notices=new NativeCaptureNotices();var offer=Offer("notification:failed");notices.Collect([offer],default,_=>Media(1));bool removed=false,rejected=false;
                Task<JsonElement> Request(string op,object body){if(op=="notifications-read")return Task.FromResult(Provider(removed?[]:[offer]));removed=vanished;return Task.FromResult(Accepted(false));}
                try{NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(offer),Request).GetAwaiter().GetResult();}catch(InvalidOperationException){rejected=true;}
                expect(rejected!=vanished&&notices.HistoryUsage.Count==(vanished?0:1),"Delete failure/race was hidden or successful race retained the row");}
        });
        check("capture-dismiss-deduplicated-source-aliases-and-permission-revocation",()=>{
            var notices=new NativeCaptureNotices();var a=Offer("notification:a");var b=Offer("notification:b");notices.Collect([a,b],default,_=>Media(1));var live=new List<NativeCaptureNotices.Offer>{a,b};int deletes=0;
            Task<JsonElement> Request(string op,object body){if(op=="notifications-read")return Task.FromResult(Provider(live));string id=JsonSerializer.SerializeToElement(body).GetProperty("notificationId").GetString()!;live.RemoveAll(o=>o.Id==id);++deletes;return Task.FromResult(Accepted(true));}
            NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(a),Request).GetAwaiter().GetResult();expect(live.Count==0&&deletes==2&&notices.HistoryUsage.Count==0,"Merged capture left a live equivalent Windows source");
            notices.Collect([Offer("notification:private")],default,_=>Media(2));int writes=0;Task<JsonElement> Denied(string op,object body){if(op!="notifications-read")++writes;return Task.FromResult(Provider([],false));}
            NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(Offer("notification:private")),Denied).GetAwaiter().GetResult();expect(writes==0&&notices.HistoryUsage.Count==0,"Permission revocation prevented private-history removal or wrote Windows");
        });
        foreach(string omission in new[]{"incomplete","truncated","identity-diagnostic","detail-diagnostic","missing-array"}){
            check("capture-dismiss-initial-"+omission+"-cannot-prove-absence",()=>{
                var notices=new NativeCaptureNotices();var offer=Offer("notification:101:"+created.ToFileTimeUtc());notices.Collect([offer],default,_=>Media(1));int reads=0,writes=0;bool rejected=false;
                Task<JsonElement> Request(string op,object body){if(op=="notifications-read"){++reads;return Task.FromResult(Provider([],omission:omission));}++writes;return Task.FromResult(Accepted(true));}
                try{NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(offer),Request).GetAwaiter().GetResult();}catch(InvalidOperationException){rejected=true;}
                expect(rejected&&notices.HistoryUsage.Count==1&&writes==0&&reads==1,"Incomplete initial list was mistaken for source disappearance and local history was removed");
            });
            check("capture-dismiss-failed-remove-"+omission+"-cannot-prove-race",()=>{
                var notices=new NativeCaptureNotices();var offer=Offer("notification:102:"+created.ToFileTimeUtc());notices.Collect([offer],default,_=>Media(1));int reads=0,writes=0;bool rejected=false;
                Task<JsonElement> Request(string op,object body){if(op=="notifications-read"){++reads;return Task.FromResult(reads==1?Provider([offer]):Provider([],omission:omission));}++writes;return Task.FromResult(Accepted(false));}
                try{NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(offer),Request).GetAwaiter().GetResult();}catch(InvalidOperationException){rejected=true;}
                expect(rejected&&notices.HistoryUsage.Count==1&&writes==1&&reads==2,"Partial read-back swallowed a failed delete and removed local history");
            });
        }
        foreach(string mode in new[]{"initial-known-to-unknown","initial-unknown-to-known","catch-known-to-unknown"})
            check("capture-dismiss-"+mode+"-is-not-source-disappearance",()=>{
                var notices=new NativeCaptureNotices();var offer=Offer("notification:103:"+created.ToFileTimeUtc());if(mode=="initial-unknown-to-known")offer=offer with{AppId=""};
                var current=offer with{AppId=mode=="initial-unknown-to-known"?NativeCaptureNotices.Package+"App":""};notices.Collect([offer],default,_=>Media(1));int reads=0,writes=0;bool rejected=false;
                expect(!NativeNotificationWindows.HasSource(Provider([current]),offer.Id,offer.AppId),"The generic source gate was broadened to match an unknown appId");
                Task<JsonElement> Request(string op,object body){if(op=="notifications-read"){++reads;return Task.FromResult(Provider(mode.StartsWith("catch",StringComparison.Ordinal)&&reads==1?[offer]:[current]));}++writes;return Task.FromResult(Accepted(false));}
                try{NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(offer),Request).GetAwaiter().GetResult();}catch(InvalidOperationException){rejected=true;}
                expect(rejected&&notices.HistoryUsage.Count==1&&writes==(mode.StartsWith("catch",StringComparison.Ordinal)?1:0),"Unknown source metadata was treated as absence or used as a deletion wildcard");
            });
        foreach(bool afterFailure in new[]{false,true})foreach(bool replacement in new[]{false,true})
            check("capture-dismiss-complete-"+(afterFailure?"race-":"initial-")+(replacement?"different-known-app":"true-absence"),()=>{
                var notices=new NativeCaptureNotices();var offer=Offer("notification:104:"+created.ToFileTimeUtc());var different=offer with{AppId="Owned.Different.App"};notices.Collect([offer],default,_=>Media(1));int reads=0,writes=0;
                Task<JsonElement> Request(string op,object body){if(op=="notifications-read"){++reads;return Task.FromResult(Provider(afterFailure&&reads==1?[offer]:replacement?[different]:[]));}++writes;return Task.FromResult(Accepted(false));}
                NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(offer),Request).GetAwaiter().GetResult();
                expect(notices.HistoryUsage.Count==0&&writes==(afterFailure?1:0)&&reads==(afterFailure?3:2),"A complete proof of disappearance/replacement failed or skipped the final fresh read");
            });
        check("capture-dismiss-complete-id-reuse-retains-new-creation",()=>{
            var notices=new NativeCaptureNotices();var offer=Offer("notification:105:"+created.ToFileTimeUtc());var later=new NativeCaptureNotices.Offer("notification:105:"+created.AddTicks(1).ToFileTimeUtc(),created.AddTicks(1));notices.Collect([offer],default,_=>Media(1));int writes=0;
            Task<JsonElement> Request(string op,object body){if(op!="notifications-read")++writes;return Task.FromResult(Provider([later]));}
            NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(offer),Request).GetAwaiter().GetResult();expect(notices.HistoryUsage.Count==0&&writes==0,"Numeric ID reuse deleted a later creation identity");
        });
        check("capture-dismiss-revoked-access-remains-private-even-with-incomplete-flag",()=>{
            var notices=new NativeCaptureNotices();var offer=Offer("notification:106:"+created.ToFileTimeUtc());notices.Collect([offer],default,_=>Media(1));int writes=0;
            Task<JsonElement> Request(string op,object body){if(op!="notifications-read")++writes;return Task.FromResult(Provider([],false,"incomplete"));}
            NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(offer),Request).GetAwaiter().GetResult();expect(notices.HistoryUsage.Count==0&&writes==0,"Revoked access blocked explicit private-history removal or wrote Windows");
        });
        check("capture-dismiss-mid-delete-revocation-does-not-swallow-original-error",()=>{
            var notices=new NativeCaptureNotices();var offer=Offer("notification:107:"+created.ToFileTimeUtc());notices.Collect([offer],default,_=>Media(1));int reads=0;bool rejected=false;
            Task<JsonElement> Request(string op,object body)=>Task.FromResult(op=="notifications-read"?Provider(++reads==1?[offer]:[],reads==1):Accepted(false));
            try{NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(offer),Request).GetAwaiter().GetResult();}catch(InvalidOperationException){rejected=true;}
            expect(rejected&&reads==2&&notices.HistoryUsage.Count==1,"Mid-delete revocation was mistaken for a verified disappearance");
        });
        check("capture-dismiss-partial-with-exact-source-keeps-original-delete-eligibility",()=>{
            var notices=new NativeCaptureNotices();var offer=Offer("notification:108:"+created.ToFileTimeUtc());notices.Collect([offer],default,_=>Media(1));bool removed=false;int writes=0;
            Task<JsonElement> Request(string op,object body){if(op=="notifications-read")return Task.FromResult(Provider(removed?[]:[offer],omission:"truncated"));removed=true;++writes;return Task.FromResult(Accepted(true));}
            NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(offer),Request).GetAwaiter().GetResult();expect(removed&&writes==1&&notices.HistoryUsage.Count==0,"Completeness guard was incorrectly promoted to a new deletion gate");
        });
        check("capture-dismiss-inconclusive-readback-preserves-thrown-remove-error",()=>{
            var notices=new NativeCaptureNotices();var offer=Offer("notification:109:"+created.ToFileTimeUtc());notices.Collect([offer],default,_=>Media(1));int reads=0;var original=new InvalidOperationException("Owned removal rejected");Exception? caught=null;
            Task<JsonElement> Request(string op,object body)=>op=="notifications-read"?Task.FromResult(++reads==1?Provider([offer]):Provider([],omission:"incomplete")):Task.FromException<JsonElement>(original);
            try{NativeCaptureWindowsActions.Dismiss(notices,NativeCaptureNotices.Key(offer),Request).GetAwaiter().GetResult();}catch(Exception error){caught=error;}
            expect(ReferenceEquals(caught,original)&&notices.HistoryUsage.Count==1,"Ambiguous race swallowed or replaced the original failure");
        });
        check("capture-clear-uses-fresh-windows-list-and-rejected-clear-does-not-complete",()=>{
            foreach(bool accepted in new[]{false,true}){int reads=0;bool threw=false;Task<JsonElement> Request(string op,object body){if(op=="notifications-clear")return Task.FromResult(Accepted(accepted));++reads;return Task.FromResult(Provider([]));}
                JsonElement? latest=null;try{latest=NativeCaptureWindowsActions.Clear(Request).GetAwaiter().GetResult();}catch(InvalidOperationException){threw=true;}
                expect(threw!=accepted&&reads==(accepted?1:0)&&(latest is null||latest.Value.GetProperty("notifications").GetArrayLength()==0),"Clear reused a stale notification snapshot or accepted failure");}
        });
        check("capture-clear-snapshot-preserves-later-arrivals-and-rejects-earlier-inflight",()=>{
            var notices=new NativeCaptureNotices();var a=Offer("notification:inflight");var b=Offer("notification:later");using var ready=new ManualResetEventSlim();using var release=new ManualResetEventSlim();
            var pending=Task.Run(()=>notices.Collect([a],default,_=>{ready.Set();if(!release.Wait(3000))throw new TimeoutException();return Media(1);}));expect(ready.Wait(3000),"Owned capture did not reach resolver");
            var cutoff=new HashSet<string>(StringComparer.Ordinal){NativeCaptureNotices.Key(a)};notices.ClearSelected(cutoff);notices.Collect([b],default,_=>Media(2));release.Set();pending.GetAwaiter().GetResult();
            expect(notices.HistoryUsage.Count==1&&notices.Find(NativeCaptureNotices.Key(a)) is null&&notices.Find(NativeCaptureNotices.Key(b)) is not null,"Clear resurrected an earlier task or erased a later capture");
            var queue=new NativeCaptureQueue();queue.Add([a,b],_=>false);queue.Remove(cutoff);expect(queue.Take().Single().Id==b.Id,"Selective clear removed a newer queued capture");
        });
    }
}
