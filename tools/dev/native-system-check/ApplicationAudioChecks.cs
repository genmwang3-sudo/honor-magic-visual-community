using System.Text.Json;
using System.Text.Json.Nodes;
using MagicCommunity;
using static MagicCommunity.NativeApplicationAudio;

internal static class ApplicationAudioChecks
{
    internal static async Task Run(string output)
    {
        Directory.CreateDirectory(output);
        var checks = new Dictionary<string,bool>();
        void Check(string name, bool pass) { checks.Add(name, pass); }
        JsonElement J(object value) => JsonSerializer.SerializeToElement(value);
        JsonElement Json(string value) => JsonDocument.Parse(value).RootElement.Clone();
        var empty = Json("{}");
        string exe = Path.Combine(output, "owned", "one", "player.exe"), exe2 = Path.Combine(output, "owned", "two", "player.exe");
        Identity App(string path, string aumid="Same.Classic.App",string family="", string name="自有音乐应用")=>new(Key(path,aumid,family),path,aumid,name,family);
        var app = App(exe); var other = App(exe2);
        JsonObject Config(params JsonObject[] rows) => new() { ["revision"]=7,["dock"]=new JsonObject{["sections"]=new JsonObject{["left"]=new JsonArray(),["center"]=new JsonArray(rows.Select(x=>(JsonNode)x.DeepClone()).ToArray()),["right"]=new JsonArray()}}};
        JsonObject Session(string id="s",string device="d1",string path="",uint pid=31,string born="123",bool active=true)=>new(){["id"]=id,["deviceId"]=device,["executable"]=path.Length>0?path:exe,["aumid"]="Same.Classic.App",["pid"]=pid,["processCreated"]=born,["active"]=active,["displayName"]="this is a song caption",["peak"]=.4};
        JsonElement Audio(params JsonObject[] sessions)=>J(new{available=true,sessions});
        void Throws(string name,Action action){try{action();Check(name,false);}catch(Exception error)when(error is InvalidDataException or InvalidOperationException or IOException){Check(name,true);}}
        async Task Fails(string name,Func<Task> action){try{await action();Check(name,false);}catch(Exception error)when(error is InvalidDataException or InvalidOperationException or IOException){Check(name,true);}}
        Check("stable-classic-path-ignores-changing-process-aumid",Key(exe,"A")==Key(exe,"B"));
        Check("same-classic-aumid-does-not-merge-paths",app.Key!=other.Key);
        var package=App(exe,"Verified.Family!Player","Verified.Family");
        Check("verified-package-survives-version-path",package.Key==App(exe2,package.Aumid,package.PackageFamily).Key);
        Check("unverified-package-prefix-rejected",Key(exe,"Wrong!App","Verified.Family")=="");
        foreach(string? key in new string?[]{null,"",new string('a',32)}) Check("invalid-key-"+(key??"null"),!Valid(app with{Key=key!}));
        Check("null-identity",!Valid(null));
        foreach(string field in new[]{"Executable","Aumid","PackageFamily","Name"}) {
            var json=JsonNode.Parse(JsonSerializer.Serialize(app))!.AsObject();json[field]=null;
            Check("null-identity-field-"+field,!Valid(JsonSerializer.Deserialize<Identity>(json.ToJsonString())));
        }
        foreach(string path in new[]{@"relative.exe",@"\\host\share\a.exe",@"C:\owned\a.txt", "C:\\bad\na.exe"})Check("invalid-path-"+checks.Count,PathKey(path)=="");
        var catalog=new[]{new Name(exe,"Same.Classic.App","波点式友好名称"),new Name(exe2,"Same.Classic.App","另一应用")};
        Check("exact-classic-target-friendly-name",Friendly(exe,app.Aumid,"Track",catalog)=="波点式友好名称");
        Check("same-aumid-different-classic-target-name",Friendly(exe2,app.Aumid,"Track",catalog)=="另一应用");
        Check("technical-version-stem-not-friendly",Friendly(exe,"","song",[],_=>"player").StartsWith("应用音频（"));
        Check("session-caption-not-a-name",Friendly(exe,"","song caption",[])!="song caption");
        Check("package-aumid-without-path-friendly",Friendly(exe,package.Aumid,"",[new("",package.Aumid,"包应用名称")],packaged:true)=="包应用名称");
        Check("classic-aumid-without-path-not-adopted",Friendly(exe,package.Aumid,"",[new("",package.Aumid,"不应采用")])!="不应采用");
        var current=Read(Audio(Session(),Session("s2","d2"),Session("s3","d3"),Session()),catalog);
        Check("three-outputs-one-app-no-duplicate-session",current.Length==1&&current[0].Outputs==3&&current[0].Instances.Length==3&&current[0].Active);
        Check("process-restart-same-source",Read(Audio(Session(pid:99,born:"999")))[0].App.Key==app.Key);
        Check("multiple-sessions-and-classic-paths",Read(Audio(Session(),Session("other",path:exe2))).Length==2);
        Check("inactive-not-playing",!Read(Audio(Session(active:false)))[0].Active);
        Check("closed-source-removed",Read(Audio()).Length==0);
        foreach(string field in new[]{"pid","processCreated","deviceId","executable","id"}) {
            var row=Session();row[field]=null;Check("malformed-session-"+field,Read(Audio(row)).Length==0);
        }
        var wrongPeak=Session();wrongPeak["peak"]="bad";Check("malformed-peak-is-optional",Read(Audio(wrongPeak))[0].Instances[0].Peak is null);
        Check("max-session-bound",Read(Audio(Enumerable.Range(0,400).Select(i=>Session("s"+i)).ToArray()))[0].Instances.Length==MaximumSessions);
        Check("max-application-bound",Read(Audio(Enumerable.Range(0,100).Select(i=>Session("s"+i,path:Path.Combine(output,"p"+i,"a.exe"))).ToArray())).Length==MaximumApplications);
        var card=Card(app,current[0]);
        Check("app-card-no-fabricated-smtc",card["hasMediaSession"]!.GetValue<bool>()==false&&card["trackId"]!.GetValue<string>()==""&&card["hasArtwork"]!.GetValue<bool>()==false&&card["status"]!.GetValue<int>()==0);
        foreach(string capability in new[]{"canSeek","canPlay","canPause","canPrevious","canNext"})Check("honest-"+capability,!card[capability]!.GetValue<bool>());
        Check("card-closed-keeps-explicit-source",Card(app,null)["artist"]!.GetValue<string>().Contains("未检测到"));
        string saved=Path.Combine(output,"preferences");Directory.CreateDirectory(saved);
        void Write(string path,string value)=>File.WriteAllText(path,value);
        var pins=new NativeApplicationAudioPin(saved,Write);pins.Set(app);pins.SetDock(app.Key,new(app,"pre-existing",false));
        var reopen=new NativeApplicationAudioPin(saved,Write);
        Check("card-and-dock-persist-separately",reopen.Card==app&&reopen.Dock.Single().RowId=="pre-existing");
        reopen.Set(null);Check("card-unpin-preserves-dock",reopen.Dock.Length==1);reopen.Set(app);reopen.SetDock(app.Key,null);Check("dock-unpin-preserves-card",reopen.Card==app);
        foreach(string json in new[]{"{}","null","{\"Card\":{}}","{\"Card\":{\"Key\":null}}","{\"Dock\":[null,{}, {\"App\":null,\"RowId\":null}]}","[]","invalid"}){
            File.WriteAllText(Path.Combine(saved,"application-audio-pins.json"),json);var corrupt=new NativeApplicationAudioPin(saved,Write);Check("corrupt-preferences-"+checks.Count,corrupt.Card is null&&corrupt.Dock.Length==0);
        }
        File.WriteAllText(Path.Combine(saved,"application-audio-pins.json"),JsonSerializer.Serialize(new{Card=app with{Name=null!},Dock=new[]{new NativeApplicationAudioPin.DockLink(app,"",false)}}));
        var invalid=new NativeApplicationAudioPin(saved,Write);Check("null-name-invalid-dock-restore-unpinned",invalid.Card is null&&invalid.Dock.Length==0);
        File.WriteAllText(Path.Combine(saved,"application-audio-pins.json"),new string(' ',NativeApplicationAudioPin.MaximumBytes+1));Check("oversize-preference-skipped",new NativeApplicationAudioPin(saved,Write).Card is null);
        var failed=new NativeApplicationAudioPin(Path.Combine(output,"failed"),(_,_)=>throw new IOException("owned failure"));
        Throws("write-failure-does-not-adopt-card",()=>failed.Set(app));Check("write-failure-memory-unmodified",failed.Card is null);
        var existing=DockApplication(app);existing["id"]="original";existing["displayName"]="我的自定义图标";
        var config=Config(existing);string before=config.ToJsonString();
        var plan=NativeApplicationAudioDock.Pin(J(config),empty,app);
        Check("existing-pin-never-rewritten",!plan.Changed&&!plan.Link.Owned&&plan.Configuration.ToJsonString()==before);
        Check("existing-unpin-keeps-order-icon-fields",!NativeApplicationAudioDock.Unpin(J(config),empty,plan.Link).Changed&&config.ToJsonString()==before);
        var created=NativeApplicationAudioDock.Pin(J(Config()),empty,app);
        Check("explicit-pin-creates-one-dock-row",created.Changed&&created.Link.Owned&&created.Configuration["dock"]!["sections"]!["center"]!.AsArray().Count==1);
        Check("new-classic-pin-launches-exact-path",created.Configuration["dock"]!["sections"]!["center"]![0]!["target"]!.GetValue<string>()==exe&&created.Configuration["dock"]!["sections"]!["center"]![0]!["aumid"]!.GetValue<string>()=="");
        Check("owned-unpin-removes-only-owned-row",NativeApplicationAudioDock.Unpin(J(created.Configuration),empty,created.Link).Configuration["dock"]!["sections"]!["center"]!.AsArray().Count==0);
        var changed=(JsonObject)created.Configuration.DeepClone();changed["dock"]!["sections"]!["center"]![0]!["target"]=exe2;
        Check("changed-target-not-removed",!NativeApplicationAudioDock.Unpin(J(changed),empty,created.Link).Changed);
        var dup=Config(existing,(JsonObject)existing.DeepClone());dup["dock"]!["sections"]!["center"]![1]!["id"]="second";
        Throws("multiple-existing-pins-refuse-ambiguous",()=>NativeApplicationAudioDock.Pin(J(dup),empty,app));
        var linkPin=new NativeApplicationAudioPin();linkPin.Set(app);linkPin.SetDock(app.Key,plan.Link);
        var toolbar=new NativeToolbarMusic(()=>{});var panel=toolbar.Panel();NativeApplicationAudioPanel.Append(panel,current,linkPin,J(config),empty,true);
        Check("source-list-real-two-actions",panel.Commands.Values.Any(c=>c.Local=="application-audio-open")&&panel.Commands.Values.Any(c=>c.Local=="application-audio-targets"));
        Check("source-row-explicit-label",panel.Data["rows"]!.AsArray().Any(x=>x?["control"]?.GetValue<string>()=="music-app-source"&&x["detail"]!.GetValue<string>().StartsWith("应用音频")));
        var targets=NativeApplicationAudioPanel.Targets(app,linkPin,J(config),empty);
        Check("two-independent-target-toggles",targets.Commands["audio-card"].Local=="application-audio-card"&&targets.Commands["audio-dock"].Local=="application-audio-dock");
        Check("existing-dock-removal-explained",targets.Data["rows"]!.AsArray().Any(x=>x?["id"]?.GetValue<string>()=="audio-dock"&&x["detail"]!.GetValue<string>().Contains("保留原")));
        async Task<(JsonElement,JsonElement)> ReadConfig(){await Task.CompletedTask;return(J(config),empty);}
        int saves=0;Task Save(JsonObject next){++saves;config=next;return Task.CompletedTask;}
        await NativeApplicationAudioActions.Apply(targets.Commands["audio-card"],J(new{value=0}),app,linkPin,ReadConfig,Save);
        Check("actual-card-command-does-not-write-dock",linkPin.Card is null&&linkPin.Dock.Length==1&&saves==0);
        await NativeApplicationAudioActions.Apply(targets.Commands["audio-dock"],J(new{value=false}),app,linkPin,ReadConfig,Save);
        Check("actual-existing-dock-unpin-preserves-configuration",linkPin.Dock.Length==0&&saves==0&&config.ToJsonString()==before);
        config=Config();await NativeApplicationAudioActions.Apply(targets.Commands["audio-dock"],J(new{value=true}),app,linkPin,ReadConfig,Save);
        Check("actual-explicit-dock-command-creates-once",saves==1&&linkPin.Dock.Single().Owned);
        await NativeApplicationAudioActions.Apply(targets.Commands["audio-dock"],J(new{value=1}),app,linkPin,ReadConfig,Save);
        Check("repeated-pin-is-idempotent",saves==1);
        await NativeApplicationAudioActions.Apply(targets.Commands["audio-dock"],J(new{value=0}),app,linkPin,ReadConfig,Save);
        Check("actual-owned-dock-unpin-removes-row",saves==2&&config["dock"]!["sections"]!["center"]!.AsArray().Count==0);
        config=Config();await Fails("preference-failure-prevents-configuration-write",()=>NativeApplicationAudioActions.Apply(targets.Commands["audio-dock"],J(new{value=true}),app,failed,ReadConfig,Save));Check("no-config-on-preference-failure",saves==2);
        var uncertain=new NativeApplicationAudioPin();await Fails("configuration-failure-reported",()=>NativeApplicationAudioActions.Apply(targets.Commands["audio-dock"],J(new{value=true}),app,uncertain,ReadConfig,_=>throw new IOException("owned config failure")));
        Check("uncertain-config-association-inert",uncertain.Dock.Length==1&&!NativeApplicationAudioDock.Current(J(config),empty,uncertain.Dock[0]));
        var view=new JsonObject{["dock"]=new JsonObject{["left"]=new JsonArray(),["center"]=new JsonArray(new JsonObject{["id"]="original",["label"]="我的应用"}),["right"]=new JsonArray()}};
        NativeApplicationAudioDock.Project(view,J(Config(existing)),empty,new[]{plan.Link},current);
        Check("explicit-dock-pin-projects-activity",view["dock"]!["center"]![0]!["applicationAudioActive"]!.GetValue<bool>());
        view["dock"]!["center"]![0]!["dockMedia"]=new JsonObject{["title"]="真实曲目"};NativeApplicationAudioDock.Project(view,J(Config(existing)),empty,new[]{plan.Link},current);
        Check("smtc-metadata-and-controls-prioritized",!view["dock"]!["center"]![0]!["applicationAudioActive"]!.GetValue<bool>()&&view["dock"]!["center"]![0]!["dockMedia"]!["title"]!.GetValue<string>()=="真实曲目");
        var track=new{id="smtc",trackId="track",title="真实曲目",appId=exe,status=4,canPause=true};
        var win=new{executable=exe,aumid=app.Aumid};
        Check("card-smtc-association-same-executable",NativeSystemPresentation.ApplicationMedia(J(new{sessions=new[]{track}}),J(new{windows=new[]{win}}),exe,app.Aumid).ValueKind==JsonValueKind.Object);
        Check("card-smtc-other-path-not-adopted",NativeSystemPresentation.ApplicationMedia(J(new{sessions=new[]{track}}),J(new{windows=new[]{win}}),exe2,app.Aumid).ValueKind==JsonValueKind.Undefined);
        var opaque=new{id="opaque",trackId="real",title="真实曲目",appId=app.Aumid,status=4};
        Check("unproven-classic-aumid-not-card-owner",NativeSystemPresentation.ApplicationMedia(J(new{sessions=new[]{opaque}}),J(new{windows=Array.Empty<object>()}),exe,app.Aumid).ValueKind==JsonValueKind.Undefined);
        Check("proven-classic-aumid-card-owner",NativeSystemPresentation.ApplicationMedia(J(new{sessions=new[]{opaque}}),J(new{windows=new[]{win}}),exe,app.Aumid).ValueKind==JsonValueKind.Object);
        Check("shared-aumid-at-two-paths-never-adopted",NativeSystemPresentation.ApplicationMedia(J(new{sessions=new[]{opaque}}),J(new{windows=new[]{win,new{executable=exe2,aumid=app.Aumid}}}),exe,app.Aumid).ValueKind==JsonValueKind.Undefined);
        var calls=new List<string>();JsonElement now=Audio();int publications=0;
        Task<JsonElement> Backend(string op,object args,CancellationToken ct){calls.Add(op);return Task.FromResult(op.EndsWith("subscribe")?J(new{subscribed=J(args).GetProperty("enabled").GetBoolean()}):now);}
        var observer=new NativeApplicationAudioObserver(Backend,()=>++publications);
        var edge=new NativeApplicationAudioDemand(wanted=>observer.Demand(wanted,CancellationToken.None),_=>{});
        for(int i=0;i<1000;++i)await edge.Set(false);
        Check("never-used-1000-projections-zero-workers-and-backend",edge.Workers==0&&calls.Count==0);
        await edge.Set(true);Check("open-before-play-starts-subscription",observer.Wanted&&Rows(observer.State).Length==0&&calls.SequenceEqual(new[]{"application-audio-subscribe","application-audio-read"}));
        now=Audio(Session("event-created","new-output"));await observer.Refresh(CancellationToken.None);
        Check("new-session-event-refresh-appears",Read(observer.State).Single().Instances.Single().Id=="event-created");
        now=Audio(Session(device:"moved-output",active:false));await observer.Refresh(CancellationToken.None);Check("output-switch-and-inactive-refresh",!Read(observer.State)[0].Active&&Read(observer.State)[0].Instances[0].DeviceId=="moved-output");
        await edge.Set(false);int ended=calls.Count;long workers=edge.Workers;
        for(int i=0;i<1000;++i)await edge.Set(false);
        await observer.Refresh(CancellationToken.None);
        Check("closed-1000-projections-zero-new-workers-reads-subscriptions",calls.Count==ended&&edge.Workers==workers&&!observer.Wanted);
        var blocked=new TaskCompletionSource<JsonElement>(TaskCreationOptions.RunContinuationsAsynchronously);int stages=0;
        var race=new NativeApplicationAudioObserver((op,args,ct)=>op.EndsWith("read")?blocked.Task:Task.FromResult(J(new{subscribed=J(args).GetProperty("enabled").GetBoolean()})),()=>++stages);
        var opening=race.Demand(true,CancellationToken.None);await Task.Yield();var closing=race.Demand(false,CancellationToken.None);blocked.SetResult(Audio(Session()));await Task.WhenAll(opening,closing);
        Check("late-session-read-cannot-revive-closed-source",!race.Wanted&&Read(race.State).Length==0);
        await race.DisposeAsync();await observer.DisposeAsync();
        var failEdge=new NativeApplicationAudioDemand(_=>throw new IOException("owned demand failure"),_=>{});await failEdge.Set(true);long failedWorkers=failEdge.Workers;for(int i=0;i<1000;++i)await failEdge.Set(true);Check("failed-demand-no-projection-retry-loop",failEdge.Workers==failedWorkers);await failEdge.Set(true,true);Check("explicit-retry-is-one-new-worker",failEdge.Workers==failedWorkers+1);
        File.WriteAllText(Path.Combine(output,"application-card.json"),card.ToJsonString());
        File.WriteAllText(Path.Combine(output,"music-sources.json"),panel.Data.ToJsonString());File.WriteAllText(Path.Combine(output,"targets.json"),targets.Data.ToJsonString());
        File.WriteAllText(Path.Combine(output,"checks.json"),JsonSerializer.Serialize(new{allPass=checks.Values.All(x=>x),checks=checks.Count,failures=checks.Where(x=>!x.Value).Select(x=>x.Key),results=checks,realDesktop=false,realMediaControl=false,scope="Production domain/command/persistence/demand code; synthetic session and own configuration/pin files."},new JsonSerializerOptions{WriteIndented=true}));
        toolbar.Dispose();if(checks.Values.Any(x=>!x))throw new InvalidOperationException("Application audio checks failed.");
    }
}
