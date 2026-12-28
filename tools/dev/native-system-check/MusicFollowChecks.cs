using System.Text.Json;
using System.Text.Json.Nodes;
using MagicCommunity;
using static MagicCommunity.NativeSystemPanel;

internal static class MusicFollowChecks
{
    private static JsonElement Source(string id,string app,bool playing=false,bool current=false,bool seek=true,string track="song",double low=0,double high=120000,double position=15000) =>
        JsonSerializer.SerializeToElement(new {id,appId=app,trackId=id+":"+track,title="Same song · 同曲",artist="Owned artist",status=playing?4:5,current,
            canPlay=true,canPause=true,canPrevious=true,canNext=true,canSeek=seek,seekMinMs=low,seekMaxMs=high,positionMs=position,durationMs=120000});
    private static JsonElement State(params JsonElement[] rows)=>JsonSerializer.SerializeToElement(new{available=true,sessions=rows});
    private static Task<NativeToolbarLyrics.Line[]> Empty(NativeToolbarLyrics.Track _,CancellationToken ct)=>Task.FromResult<NativeToolbarLyrics.Line[]>([]);
    private static JsonObject View()=>JsonNode.Parse("""{"toolbar":{"left":[],"center":[{"id":"music","nativeModule":"magic.music"}],"right":[]},"monitors":[{"toolbar":true}]}""")!.AsObject();
    internal static async Task Run(string output)
    {
        Directory.CreateDirectory(output);var checks=new Dictionary<string,bool>();
        void Check(string name,bool pass){checks.Add(name,pass);if(!pass)throw new InvalidDataException(name);}
        string owned=Path.Combine(output,"owned-preferences");int writes=0;
        using var music=new NativeToolbarMusic(()=>{},owned,(_,_)=>writes++,Empty);
        var projection=new NativeMusicCardProjection();long tick=1000;
        void Project(string label,JsonElement state,string wanted)
        {
            var view=View();music.Project(view,state,false,true);var card=music.CardState();
            var data=projection.Project(card.Provider,card.Lyrics,tick++,0);
            Check(label+"-bar",view["toolbar"]!["center"]![0]!["nativeSessionId"]!.GetValue<string>()==wanted);
            Check(label+"-card",data["id"]?.GetValue<string>()==wanted||(wanted==""&&data["hasSession"]?.GetValue<bool>()==false));
            Check(label+"-fresh-control-selection",Text(music.ResolveCardSource(state),"id")==wanted);
        }
        Project("initial-paused-os-current",State(Source("edge","msedge",current:true),Source("qq","QQMusic")),"edge");
        string[] order=music.Sources.Select(r=>Text(r,"id")).ToArray();
        Project("qq-starts-while-edge-remains-os-current",State(Source("edge","msedge",current:true),Source("qq","QQMusic",true)),"qq");
        Project("edge-starts-qq-pauses",State(Source("edge","msedge",true),Source("qq","QQMusic",current:true)),"edge");
        Project("both-play-os-current-breaks-tie",State(Source("edge","msedge",true),Source("qq","QQMusic",true,true)),"qq");
        Project("all-paused-preserve-display-order",State(Source("edge","msedge"),Source("qq","QQMusic",current:true)),"edge");
        Check("status-events-never-write-preferences",writes==0);
        Check("status-events-do-not-shuffle-panel",order.SequenceEqual(music.Sources.Select(r=>Text(r,"id"))));
        music.Change("edge");int pinnedWrites=writes;
        Project("explicit-paused-pin-overrides-playing",State(Source("edge","msedge"),Source("qq","QQMusic",true,true)),"edge");
        Project("closed-pin-falls-back-to-playing",State(Source("qq","QQMusic",true,true)),"qq");
        Project("pinned-app-reopens-new-opaque-session",State(Source("edge2","msedge"),Source("qq","QQMusic",true,true)),"edge2");
        Check("pin-fallback-does-not-rewrite-preferences",writes==pinnedWrites);
        music.Change("edge2");
        Project("explicit-unpin-resumes-playing-follow",State(Source("edge2","msedge"),Source("qq","QQMusic",true)),"qq");
        var unavailable=JsonSerializer.SerializeToElement(new{available=false,sessions=System.Array.Empty<object>()});
        Project("backend-unavailable",unavailable,"");
        Project("backend-recovery-playing",State(Source("edge3","msedge"),Source("qq2","QQMusic",true)),"qq2");
        Project("same-song-different-session",State(Source("qq3","QQMusic",true)),"qq3");
        var sameTrack=State(Source("qq3","QQMusic",true,seek:false,low:0,high:0));
        Project("capability-loss-keeps-selected-source",sameTrack,"qq3");
        Check("capability-loss-reaches-card",!Flag(NativeSystemPresentation.CurrentMedia(music.CardState().Provider),"canSeek"));
        Project("all-sources-closed",State(),"");

        var transport=new Fake();
        async Task Invoke(string name,string kind,JsonElement state,string id="qq",string track="qq:song",double value=40000,bool fail=false)
        {
            transport.Reset(state);bool rejected=false;
            try{await NativeMediaCardTransport.Execute(kind,id,track,value,music,transport.Request,transport.Publish);}catch(InvalidOperationException){rejected=true;}
            Check(name+"-result",rejected==fail);
        }
        var supported=State(Source("qq","QQMusic",true));
        await Invoke("supported-seek","media-seek",supported);
        Check("supported-seek-calls-real-request-once",transport.Actions.Count==1&&Text(transport.Actions[0],"action")=="seek"&&Number(transport.Actions[0],"positionMs")==40000);
        Check("supported-seek-observed-readback-not-requested-value",transport.Reads==2&&transport.Published.Count==2&&Number(NativeSystemPresentation.CurrentMedia(transport.Published[^1]),"positionMs")==15000);
        foreach(var value in new[]{0d,120000d}){await Invoke("inclusive-bound-"+value,"media-seek",supported,value:value);Check("bound-dispatched-"+value,transport.Actions.Count==1);}
        foreach(var value in new[]{-1d,120001d,double.NaN,double.PositiveInfinity,604800001d}){
            await Invoke("reject-invalid-"+value,"media-seek",supported,value:value,fail:true);Check("invalid-never-sent-"+value,transport.Actions.Count==0);
        }
        foreach(var (name,state) in new[]{("no-flag",State(Source("qq","QQMusic",true,seek:false))),
            ("zero-range",State(Source("qq","QQMusic",true,high:0))),
            ("reversed-range",State(Source("qq","QQMusic",true,low:60000,high:20000)))}){
            await Invoke(name,"media-seek",state,fail:true);Check(name+"-not-sent",transport.Actions.Count==0);
        }
        foreach(var (name,id,track,state) in new[]{
            ("closed-session","qq","qq:song",State(Source("replacement","QQMusic",true))),
            ("same-song-wrong-session","edge","qq:song",supported),
            ("wrong-track","qq","qq:old",supported),
            ("missing-track","qq","",supported),
            ("paused-background-token","edge","edge:song",State(Source("edge","msedge",current:true),Source("qq","QQMusic",true)))}){
            await Invoke(name,"media-seek",state,id,track,fail:true);Check(name+"-not-sent",transport.Actions.Count==0);
        }
        transport.Reset(supported);transport.Accepted=false;bool failed=false;
        try{await NativeMediaCardTransport.Execute("media-seek","qq","qq:song",40000,music,transport.Request,transport.Publish);}catch(InvalidOperationException){failed=true;}
        Check("actual-backend-false-not-success",failed&&transport.Actions.Count==1&&transport.Reads==2);
        Check("rejected-seek-readback-keeps-observed-position",Number(NativeSystemPresentation.CurrentMedia(transport.Published[^1]),"positionMs")==15000);
        transport.Reset(supported);transport.ThrowAction=true;failed=false;
        try{await NativeMediaCardTransport.Execute("media-seek","qq","qq:song",40000,music,transport.Request,transport.Publish);}catch(IOException){failed=true;}
        Check("backend-exception-still-reconciles",failed&&transport.Reads==2&&transport.Published.Count==2);
        transport.Reset(supported);transport.After=State(Source("new","QQMusic",true,track:"other",position:5000));
        await NativeMediaCardTransport.Execute("media-seek","qq","qq:song",40000,music,transport.Request,transport.Publish);
        Check("post-command-source-change-never-publishes-old-position",Text(NativeSystemPresentation.CurrentMedia(transport.Published[^1]),"id")=="new"&&Number(NativeSystemPresentation.CurrentMedia(transport.Published[^1]),"positionMs")==5000);
        foreach(var kind in new[]{"media-toggle","media-next","media-previous"}){
            await Invoke(kind,kind,supported);Check(kind+"-no-seek-readback-or-extra-poll",transport.Actions.Count==1&&transport.Reads==1);
        }
        transport.Reset(supported);transport.ThrowReadback=true;int reconcileErrors=0;
        await NativeMediaCardTransport.Execute("media-seek","qq","qq:song",40000,music,transport.Request,transport.Publish,_=>reconcileErrors++);
        Check("failed-readback-does-not-invent-position-or-loop",reconcileErrors==1&&transport.Reads==2&&transport.Published.Count==1);
        transport.Reset(State(Source("edge","msedge",true,true),Source("qq","QQMusic")));
        await NativeMediaCardTransport.Execute("media-toggle","qq","qq:song",0,music,transport.Request,transport.Publish,requireSelected:false);
        Check("separately-offered-dock-source-preserves-exact-source-control",transport.Actions.Count==1&&Text(transport.Actions[0],"sessionId")=="qq");
        transport.Reset(State(Source("edge","msedge",true,true),Source("qq","QQMusic")));failed=false;
        try{await NativeMediaCardTransport.Execute("media-toggle","qq","qq:stale",0,music,transport.Request,transport.Publish,requireSelected:false);}catch(InvalidOperationException){failed=true;}
        Check("dock-exception-keeps-track-token-guard",failed&&transport.Actions.Count==0);
        var report=new{allPass=true,checks,realPlaybackControlCalls=0,realPreferencesWritten=false,networkRequests=0,newTimers=0,selectionPolicy="explicit pin; playing with OS-current tie; stable display order fallback"};
        File.WriteAllText(Path.Combine(output,"checks.json"),JsonSerializer.Serialize(report,new JsonSerializerOptions{WriteIndented=true}));
    }
    private sealed class Fake
    {
        internal JsonElement State,After;internal bool Accepted=true,ThrowAction,ThrowReadback;internal int Reads;
        internal List<JsonElement> Actions=[];internal List<JsonElement> Published=[];
        internal void Reset(JsonElement state){State=state;After=default;Accepted=true;ThrowAction=false;ThrowReadback=false;Reads=0;Actions.Clear();Published.Clear();}
        internal Task<JsonElement> Request(string operation,object args)
        {
            if(operation=="media-read"){
                Reads++;if(Reads>1&&ThrowReadback)throw new IOException("Owned readback failure");
                return Task.FromResult(Reads>1&&After.ValueKind==JsonValueKind.Object?After:State);
            }
            if(operation!="media-action")throw new InvalidDataException(operation);
            Actions.Add(JsonSerializer.SerializeToElement(args));if(ThrowAction)throw new IOException("Owned provider failure");
            return Task.FromResult(JsonSerializer.SerializeToElement(new{accepted=Accepted}));
        }
        internal void Publish(JsonElement state)=>Published.Add(state);
    }
}
