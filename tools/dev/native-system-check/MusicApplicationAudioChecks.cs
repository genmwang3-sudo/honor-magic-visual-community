using System.Text.Json;
using System.Text.Json.Nodes;
using MagicCommunity;
using static MagicCommunity.NativeSystemPanel;

internal static class MusicApplicationAudioChecks
{
    internal static async Task Run(string output)
    {
        Directory.CreateDirectory(output);var checks=new Dictionary<string,bool>();
        void Check(string name,bool pass){checks.Add(name,pass);if(!pass)throw new InvalidDataException(name);}
        JsonElement J(object obj)=>JsonSerializer.SerializeToElement(obj);
        string own=Path.Combine(output,"owned");Directory.CreateDirectory(own);
        string exe=Path.Combine(own,"player.exe"),other=Path.Combine(own,"other.exe");
        var app=new NativeApplicationAudio.Identity(NativeApplicationAudio.Key(exe,"Shared.Classic"),exe,"Shared.Classic","自有应用音频");
        var source=new NativeApplicationAudio.Source(app,[new("session-one","output-one",42,"1000",true,.4),new("session-two","output-two",44,"2000",false,0),new("session-three","output-three",42,"1000",true,.2)]);
        var config=J(new{revision=1,dock=new{sections=new{left=System.Array.Empty<object>(),center=new[]{NativeApplicationAudio.DockApplication(app)},right=System.Array.Empty<object>()}}});
        var empty=J(new{});var pins=new NativeApplicationAudioPin(own,File.WriteAllText);pins.Set(app);pins.SetDock(app.Key,new(app,NativeApplicationAudio.DockId(app),true));
        string pinPath=Path.Combine(own,"application-audio-pins.json");byte[] originalPins=File.ReadAllBytes(pinPath);
        var media=J(new{available=true,sessions=new[]{new{id="standard",trackId="standard:track",appId="owned.standard",title="标准音乐来源",artist="自有歌手",status=5,current=true,canPlay=true,canPause=false,canPrevious=true,canNext=true}}});
        NativeToolbarMusic Music(string? directory=null,Action<string,string>? write=null)=>new(()=>{},directory,write,(_,_)=>Task.FromResult(System.Array.Empty<NativeToolbarLyrics.Line>()));
        using var music=Music(own,File.WriteAllText);music.Observe(media,false,false);
        NativeSystemPanel Panel(bool expanded,NativeApplicationAudio.Source[]? sources=null)=>NativeApplicationAudioPanel.Compose(music,expanded,sources??[source],pins,config,empty,true);
        bool Audio(NativeSystemPanel panel)=>panel.Data["rows"]!.AsArray().Any(r=>r?["control"]?.GetValue<string>()=="music-app-source");
        int Standards(NativeSystemPanel panel)=>panel.Data["rows"]!.AsArray().Count(r=>r?["control"]?.GetValue<string>()=="music-source");
        var scenes=new JsonArray();void Scene(string name,NativeSystemPanel panel,bool editing=false)=>scenes.Add(new JsonObject{["name"]=name,["editing"]=editing,["data"]=panel.Data.DeepClone()});
        Check("new-default-off",!music.ShowApplicationAudio);
        var disabled=Panel(true);Check("default-keeps-only-standard",!Audio(disabled)&&Standards(disabled)==1&&!disabled.Commands.ContainsKey("music-application-audio-expand"));
        Check("pencil-editor-offer-is-toggle-off",disabled.Commands["music-show-application-audio"].Local=="application-audio-visible"&&disabled.Data["rows"]!.AsArray().Single(r=>r?["id"]?.GetValue<string>()=="music-show-application-audio")!["value"]!.GetValue<double>()==0);
        Scene("default-disabled-editor",disabled,true);
        var legacy=music.Panel();LegacyApplicationAudioPanel.Append(legacy,[source],pins,config,empty,true);
        Check("old-production-append-violates-default-off",Audio(legacy));
        File.WriteAllText(Path.Combine(output,"old-default-control.json"),legacy.Data.ToJsonString());
        foreach(string data in new[]{"{}","null","{\"ShowApplicationAudio\":null,\"CustomText\":\"旧文本\",\"Always\":true}","{\"Order\":[],\"Pinned\":\"\",\"TextLimit\":32,\"AutoWidth\":true}"}){
            string directory=Path.Combine(output,"legacy-"+checks.Count);Directory.CreateDirectory(directory);File.WriteAllText(Path.Combine(directory,"toolbar-music.json"),data);
            using var old=Music(directory);Check("old-default-off-"+checks.Count,!old.ShowApplicationAudio);
        }
        music.SaveCustom("原自定义文本",true,32,true);music.SaveApplicationAudio(true);
        Check("enable-keeps-existing-text-and-width",music.Panel().Data["musicCustomText"]!.GetValue<string>()=="原自定义文本"&&music.Panel().Data["musicTextLimit"]!.GetValue<int>()==32&&music.Panel().Data["musicAutoWidth"]!.GetValue<bool>());
        var collapsed=Panel(false);Check("enabled-collapsed-keeps-standard-and-pencil",!Audio(collapsed)&&Standards(collapsed)==1&&collapsed.Commands.ContainsKey("music-edit")&&collapsed.Commands.ContainsKey("music-application-audio-expand"));Scene("enabled-collapsed",collapsed);
        var expanded=Panel(true);Check("expanded-keeps-both-kinds",Audio(expanded)&&Standards(expanded)==1);
        var rows=expanded.Data["rows"]!.AsArray();int appAt=rows.Select((r,i)=>(r,i)).Single(x=>x.r?["control"]?.GetValue<string>()=="music-app-source").i;
        int editorAt=rows.Select((r,i)=>(r,i)).Single(x=>x.r?["id"]?.GetValue<string>()=="music-custom-text").i;
        Check("audio-pair-has-independent-pin-and-tab-order",rows[appAt+1]!["control"]!.GetValue<string>()=="music-pin"&&appAt<editorAt);
        Check("three-output-real-state-kept",rows[appAt]!["detail"]!.GetValue<string>().Contains("3 个输出")&&rows[appAt]!["audioActive"]!.GetValue<bool>());
        Scene("enabled-expanded",expanded);Scene("enabled-expanded-editor",Panel(true),true);
        var inactive=new NativeApplicationAudio.Source(app,source.Instances.Select(x=>x with{Active=false,Peak=0}).ToArray());
        Check("paused-audio-is-not-a-fake-playing-track",Panel(true,[inactive]).Data["rows"]!.AsArray().Single(r=>r?["control"]?.GetValue<string>()=="music-app-source")!["audioActive"]!.GetValue<bool>()==false);
        var missing=Panel(true,[]);Check("exited-pinned-source-retains-honest-status",missing.Data["rows"]!.AsArray().Single(r=>r?["control"]?.GetValue<string>()=="music-app-source")!["detail"]!.GetValue<string>().Contains("未检测到"));Scene("source-exited",missing);
        var targets=NativeApplicationAudioPanel.Targets(app,pins,config,empty);Check("dock-label-explains-bottom-app-bar",targets.Data["rows"]!.AsArray().Single(r=>r?["id"]?.GetValue<string>()=="audio-dock")!["label"]!.GetValue<string>().Contains("底部应用栏"));Scene("independent-pins",targets);
        music.SaveCustom("保留宽度和偏好",false);music.Change("standard");
        using(var reopened=Music(own)){Check("reopen-keeps-enabled-preference",reopened.ShowApplicationAudio);Check("text-and-source-pin-save-keeps-preference",reopened.Panel().Data["musicTextLimit"]!.GetValue<int>()==32);}
        music.SaveApplicationAudio(false);Check("disable-hides-only-audio",!Audio(Panel(true))&&Standards(Panel(true))==1);
        Check("show-toggle-never-mutates-card-or-dock-pins",originalPins.SequenceEqual(File.ReadAllBytes(pinPath))&&pins.Card?.Key==app.Key&&pins.Dock.Length==1);
        using(var reopened=Music(own)){Check("reopen-keeps-explicit-off",!reopened.ShowApplicationAudio);}
        using(var failed=Music(own,(_,_)=>throw new IOException("Owned save failure"))){bool threw=false;try{failed.SaveApplicationAudio(true);}catch(IOException){threw=true;}Check("failed-preference-write-does-not-claim-enabled",threw&&!failed.ShowApplicationAudio);}
        var disclosure=new NativeApplicationAudioDisclosure();int subscribes=0,unsubscribes=0;
        var demand=new NativeApplicationAudioDemand(on=>{if(on)subscribes++;else unsubscribes++;return Task.CompletedTask;},_=>{});
        disclosure.Open(1);for(int i=0;i<1000;i++)await demand.Set(disclosure.Wanted(false));
        Check("unused-list-has-no-worker-or-subscription",demand.Workers==0&&subscribes==0&&unsubscribes==0);
        Check("enable-does-not-expand",!disclosure.Wanted(true));Check("expand-current-generation",disclosure.Set(1,true));await demand.Set(disclosure.Wanted(true));
        Check("explicit-expand-subscribes-once",subscribes==1);disclosure.Set(1,false);await demand.Set(disclosure.Wanted(true));
        for(int i=0;i<1000;i++)await demand.Set(disclosure.Wanted(true));Check("collapsed-projections-add-no-work",demand.Workers==2&&subscribes==1&&unsubscribes==1);
        disclosure.Open(2);Check("normal-reopen-initially-collapsed",!disclosure.Wanted(true));disclosure.Set(2,true);
        Check("old-close-and-reply-cannot-change-new-panel",!disclosure.Close(1)&&!disclosure.Set(1,false)&&disclosure.Wanted(true));
        Check("disable-gates-existing-expanded-state",!disclosure.Wanted(false));disclosure.Close(2);Check("closed-panel-no-demand",!disclosure.Wanted(true));
        JsonObject Window(string id,string path,bool focused=false,bool minimized=false,string aumid="Shared.Classic")=>new(){["id"]=id,["hwnd"]=id=="a"?"101":"102",["pid"]=id=="a"?101:102,["processCreated"]="1000",["executable"]=path,["aumid"]=aumid,["focused"]=focused,["minimized"]=minimized};
        JsonElement Snapshot(params JsonObject[] windows)=>J(new{windows});
        var history=new NativeNotificationWindows();JsonObject a=Window("a",exe),b=Window("b",other,true);
        Check("same-aumid-other-executable-never-wins",Text(NativeApplicationAudioWindows.Find(history,app,Snapshot(a,b)),"id")=="a");
        Check("other-installation-is-not-an-owned-window",NativeApplicationAudioWindows.Find(history,app,Snapshot(b)).ValueKind!=JsonValueKind.Object);
        var second=Window("b",exe,true);Check("focused-owned-window-reused",Text(NativeApplicationAudioWindows.Find(history,app,Snapshot(a,second)),"id")=="b");
        history.Observe(Snapshot(second));second["focused"]=false;Check("notification-MRU-order-reused",Text(NativeApplicationAudioWindows.Find(history,app,Snapshot(a,second)),"id")=="b");
        a["minimized"]=true;Check("minimized-owned-window-remains-restorable",Text(NativeApplicationAudioWindows.Find(history,app,Snapshot(a)),"id")=="a");
        var package=app with{Aumid="Verified.Family!Player",PackageFamily="Verified.Family",Key=NativeApplicationAudio.Key(exe,"Verified.Family!Player","Verified.Family")};
        Check("verified-package-version-path-can-change",Text(NativeApplicationAudioWindows.Find(history,package,Snapshot(Window("a",other,aumid:package.Aumid))),"id")=="a");
        Check("packaged-window-property-is-cached-for-matching",Text(NativeApplicationAudioWindows.Find(history,package,Snapshot(Window("a",other,aumid:"")),_=>package.Aumid),"id")=="a");
        Check("other-packaged-app-not-adopted",NativeApplicationAudioWindows.Find(history,package,Snapshot(Window("a",exe,aumid:"Other!App"))).ValueKind!=JsonValueKind.Object);
        int activations=0,resident=0;string activated="";
        await NativeApplicationAudioWindows.Open(history,app,Snapshot(a),w=>{activations++;activated=Text(w,"id");return Task.CompletedTask;},()=>{resident++;return Task.FromResult(true);});
        Check("existing-login-window-activation-only",activated=="a"&&activations==1&&resident==0);
        bool refused=false;try{await NativeApplicationAudioWindows.Open(history,app,Snapshot(a),_=>throw new InvalidOperationException("Owned rejected activation"),()=>{resident++;return Task.FromResult(true);});}catch(InvalidOperationException){refused=true;}
        Check("failed-activation-never-falls-back-to-another-window",refused&&resident==0);
        await NativeApplicationAudioWindows.Open(history,app,Snapshot(),_=>{activations++;return Task.CompletedTask;},()=>{resident++;return Task.FromResult(true);});
        Check("existing-resident-restore-is-explicitly-confirmed",activations==1&&resident==1);
        string missingMessage="";try{await NativeApplicationAudioWindows.Open(history,app,Snapshot(),_=>{activations++;return Task.CompletedTask;},()=>Task.FromResult(false));}catch(InvalidOperationException error){missingMessage=error.Message;}
        Check("no-usable-window-has-accurate-feedback",missingMessage.Contains("未找到")&&!missingMessage.Contains("未执行成功")&&activations==1);
        var invalid=Window("a",exe);invalid["hwnd"]="0";Check("invalid-window-handle-is-not-reused",NativeApplicationAudioWindows.Find(history,app,Snapshot(invalid)).ValueKind!=JsonValueKind.Object);
        var restarted=Window("new-process-window",exe);Check("pid-restart-uses-fresh-window-identity",Text(NativeApplicationAudioWindows.Find(history,app,Snapshot(restarted)),"id")=="new-process-window");
        File.WriteAllText(Path.Combine(output,"music-application-audio-scenes.json"),scenes.ToJsonString());
        File.WriteAllText(Path.Combine(output,"checks.json"),JsonSerializer.Serialize(new{allPass=true,checks=checks.Count,results=checks,oldDefaultControlFails=true,realAudioActions=false,realWindowsActivated=false,realPreferencesWritten=false},new JsonSerializerOptions{WriteIndented=true}));
    }
}
