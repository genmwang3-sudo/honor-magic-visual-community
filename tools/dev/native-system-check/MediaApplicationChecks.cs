using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Nodes;
using MagicCommunity;

internal static class MediaApplicationChecks
{
    internal static void Run(string output)
    {
        Directory.CreateDirectory(output);
        var checks=new Dictionary<string,bool>();
        void Check(string name,bool pass){checks[name]=pass;}
        string owned=Path.Combine(output,"owned");Directory.CreateDirectory(owned);
        string product=Path.Combine(AppContext.BaseDirectory,"NativeSystemCheck.exe");
        if(!File.Exists(product))throw new FileNotFoundException("Publish the owned fixture apphost",product);
        string Player(string folder,string file){string dir=Path.Combine(owned,folder);Directory.CreateDirectory(dir);string path=Path.Combine(dir,file);File.Copy(product,path,false);return path;}
        string path=Player("one","new_player.exe"),other=Player("two","new_player.exe"),browser=Player("browser","msedge.exe");
        string friendly=FileVersionInfo.GetVersionInfo(product).ProductName??"";
        if(string.IsNullOrWhiteSpace(friendly))throw new InvalidDataException("Owned version-resource control is missing");
        JsonObject Window(string id,string exe,string app="")=>new(){["id"]=id,["hwnd"]=id=="a"?"101":"102",["pid"]=id=="a"?101:102,["processCreated"]="1001",["executable"]=exe,["aumid"]=app,["title"]="Owned window"};
        JsonObject Session(string id="s",string source="new_player.exe",string type="unknown")=>new(){["id"]=id,["trackId"]=id+":t",["appId"]=source,["playbackType"]=type,["title"]="Synthetic track",["artist"]="Owned fixture",["status"]=4,["current"]=true,["canPause"]=true};
        JsonObject Config()=>JsonNode.Parse("""{"protocol":"Magic.System.Configuration/1","schemaVersion":1,"toolbar":{"sections":{"left":[{"id":"music","kind":"module","module":"magic.music"}],"center":[],"right":[]}},"dock":{"sections":{"left":[],"center":[],"right":[]}}}""")!.AsObject();
        JsonObject Provider(params JsonObject[] rows)=>new(){["available"]=true,["sessions"]=new JsonArray(rows.Select(r=>(JsonNode)r.DeepClone()).ToArray())};
        JsonObject View(JsonObject media,JsonObject[] windows,bool truncated=false,JsonObject? config=null){var snap=new JsonObject{["protocol"]="Magic.System.Native/1",["windows"]=new JsonArray(windows.Select(w=>(JsonNode)w.DeepClone()).ToArray()),["windowsTruncated"]=truncated};return NativeSystemPresentation.Project(JsonSerializer.SerializeToElement(snap),JsonSerializer.SerializeToElement(config??Config()),new Dictionary<string,JsonElement>{{"media",JsonSerializer.SerializeToElement(media)}},true);}
        JsonNode[] Dock(JsonObject view)=>new[]{"left","center","right"}.SelectMany(s=>view["dock"]![s]!.AsArray()).Where(r=>r?["type"]?.GetValue<string>()=="AppOrFile").Cast<JsonNode>().ToArray();
        bool HasMedia(JsonObject view,string exe)=>Dock(view).Any(r=>r["iconExecutable"]?.GetValue<string>()==exe&&r["dockMedia"] is not null);
        string Name(JsonObject view,string id="s")=>view["mediaApplicationNames"]?[id]?["name"]?.GetValue<string>()??"";
        foreach(string type in new[]{"unknown","","music","UNKNOWN"}){var view=View(Provider(Session(type:type)),[Window("a",path)]);Check("unlisted-valid-"+(type.Length==0?"missing":type),HasMedia(view,path));}
        foreach(string type in new[]{"video","image","VIDEO","unsupported"})Check("excluded-type-"+type,!HasMedia(View(Provider(Session(type:type)),[Window("a",path)]),path));
        foreach(string field in new[]{"id","trackId","title"}){var s=Session();s[field]=" ";Check("blank-"+field+"-is-not-a-track",!HasMedia(View(Provider(s),[Window("a",path)]),path));}
        Check("qualified-path-exact",HasMedia(View(Provider(Session(source:path)),[Window("a",path)]),path));
        Check("qualified-path-does-not-match-another-installation",!HasMedia(View(Provider(Session(source:other)),[Window("a",path)]),path));
        var collision=View(Provider(Session()),[Window("a",path),Window("b",other)]);
        Check("same-basename-does-not-bind-two-installations",Dock(collision).All(r=>r["dockMedia"] is null));
        Check("same-basename-does-not-pick-a-display-name",Name(collision)=="媒体应用");
        var qualified=View(Provider(Session(source:other)),[Window("a",path),Window("b",other)]);
        Check("full-path-disambiguates-installations",!HasMedia(qualified,path)&&HasMedia(qualified,other));
        Check("truncated-inventory-rejects-bare-alias",!HasMedia(View(Provider(Session()),[Window("a",path)],true),path));
        Check("truncation-retains-exact-path",HasMedia(View(Provider(Session(source:path)),[Window("a",path)],true),path));
        var hosted=new[]{Window("a",path,"Host!One"),Window("b",path,"Host!Two")};
        Check("shared-host-does-not-bind-bare-alias",Dock(View(Provider(Session()),hosted)).All(r=>r["dockMedia"] is null));
        Check("shared-host-does-not-bind-path-only",Dock(View(Provider(Session(source:path)),hosted)).All(r=>r["dockMedia"] is null));
        var app=View(Provider(Session(source:"Host!Two")),hosted);
        Check("exact-app-id-disambiguates-shared-host",Dock(app).Count(r=>r["dockMedia"] is not null)==1&&Dock(app).Single(r=>r["dockMedia"] is not null)["umid"]!.GetValue<string>()=="Host!Two");
        Check("same-app-id-at-two-paths-is-ambiguous",Dock(View(Provider(Session(source:"Host!One")),[Window("a",path,"Host!One"),Window("b",other,"Host!One")])).All(r=>r["dockMedia"] is null));
        foreach(string type in new[]{"music","unknown","video"})Check("browser-remains-excluded-"+type,!HasMedia(View(Provider(Session(source:"msedge.exe",type:type)),[Window("a",browser)]),browser));
        var empty=View(Provider(),[Window("a",path)]);Check("no-smtc-does-not-invent-a-track",Dock(empty).All(r=>r["dockMedia"] is null));
        var named=View(Provider(Session()),[Window("a",path)]);
        Check("new-player-uses-existing-version-name",Name(named)==friendly);
        Check("exact-source-name-is-not-the-executable-stem",Name(named)!="new_player");
        string broken=Path.Combine(owned,"not-a-pe.exe");File.WriteAllText(broken,"Owned invalid version-resource fixture");
        Check("unresolved-player-uses-honest-generic-label",Name(View(Provider(Session(source:"not-a-pe.exe")),[Window("a",broken)]))=="媒体应用");
        string technical=Player("technical",Path.GetFileName(product));
        var ownVersion=FileVersionInfo.GetVersionInfo(technical);
        if(!string.Equals(ownVersion.ProductName,Path.GetFileNameWithoutExtension(technical),StringComparison.OrdinalIgnoreCase)||
           !string.Equals(ownVersion.FileDescription,Path.GetFileNameWithoutExtension(technical),StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("The same-stem PE metadata control is missing");
        Check("technical-version-name-does-not-leak-executable-stem",Name(View(Provider(Session(source:Path.GetFileName(technical))),[Window("a",technical)]))=="媒体应用");
        var twice=Provider(Session(),Session());Check("duplicate-session-id-cannot-assign-a-name",View(twice,[Window("a",path)])["mediaApplicationNames"]?["s"] is null);
        var second=Session("s2");second["current"]=false;var multiple=Provider(Session(),second);
        Check("two-playing-sessions-without-current-are-ambiguous",!HasMedia(View(Provider(second,second.DeepClone().AsObject().Also(r=>r["id"]="s3")),[Window("a",path)]),path));
        var selected=View(multiple,[Window("a",path)]);Check("current-breaks-tie-within-same-application",Dock(selected).Single()["dockMedia"]?["id"]?.GetValue<string>()=="s");
        using var music=new NativeToolbarMusic(()=>{},fetch:(_,_)=>Task.FromResult<NativeToolbarLyrics.Line[]>([]));
        music.Project(named,JsonSerializer.SerializeToElement(Provider(Session())),false);
        var card=music.CardState();var selectedCard=card.Provider.GetProperty("sessions")[0];
        Check("card-receives-the-same-resolved-name",NativeSystemPanel.Text(selectedCard,"applicationName")==friendly);
        var panel=music.Panel();var row=panel.Data["rows"]!.AsArray().Single(r=>r?["id"]?.GetValue<string>()=="music-source:s")!;
        Check("toolbar-source-panel-uses-friendly-name",row["detail"]?.GetValue<string>()=="Owned fixture · "+friendly);
        Check("application-label-does-not-change-track-or-controls",NativeSystemPanel.Text(selectedCard,"id")=="s"&&NativeSystemPanel.Text(selectedCard,"trackId")=="s:t"&&NativeSystemPanel.Flag(selectedCard,"canPause"));
        var forged=named.DeepClone().AsObject();forged["mediaApplicationNames"]=new JsonObject{["s"]=new JsonObject{["appId"]="different.exe",["name"]=friendly}};
        music.Project(forged,JsonSerializer.SerializeToElement(Provider(Session())),false);
        Check("stale-name-from-another-source-is-rejected",NativeSystemPanel.Text(music.CardState().Provider.GetProperty("sessions")[0],"applicationName")=="媒体应用");
        var paused=Session();paused["status"]=5;music.Project(named,JsonSerializer.SerializeToElement(Provider(paused)),false);
        Check("display-name-does-not-turn-paused-into-playing",!music.CardState().Provider.GetProperty("sessions")[0].GetProperty("status").GetInt32().Equals(4));
        bool pass=checks.Values.All(x=>x);File.WriteAllText(Path.Combine(output,"checks.json"),JsonSerializer.Serialize(new{allPass=pass,checks=checks.Count,failures=checks.Where(x=>!x.Value).Select(x=>x.Key).ToArray(),results=checks,privateTracksRead=false,livePlaybackActions=false,scope="Synthetic sessions, owned PE metadata and production projection only"},new JsonSerializerOptions{WriteIndented=true}));
        if(!pass)throw new InvalidDataException("Media application checks failed");
    }
    private static JsonObject Also(this JsonObject value,Action<JsonObject> change){change(value);return value;}
}
