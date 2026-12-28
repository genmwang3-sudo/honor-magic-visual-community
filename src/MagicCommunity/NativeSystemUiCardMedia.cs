using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;
namespace MagicCommunity;
internal sealed partial class NativeSystemUiSession{
    internal Action<object>? MediaCardChanged;
    private volatile bool mediaCardWanted;private int mediaCardQueue;private readonly MediaCardStamp lastMediaCard=new();
    private readonly object mediaProjectionGate=new();
    private readonly NativeMusicCardProjection mediaCardProjection=new();
    private MediaCover? cardArtwork;
    private sealed record MediaCover(string Session,string Track,string Album,string Artist,string Base64)
    {
        internal bool Matches(string session,string track,string album,string artist) =>
            Session==session&&(Track==track||Album.Length>0&&Artist.Length>0&&Album==album&&Artist==artist);
    }
    private string desiredArtwork="",attemptedArtwork="";
    private bool artworkBusy;
    private CancellationTokenSource? artworkCancel;
    internal void MediaCardDemand(bool wanted){
        if(mediaCardWanted==wanted)return;mediaCardWanted=wanted;
        if(!wanted)lock(mediaProjectionGate){desiredArtwork=attemptedArtwork="";artworkCancel?.Cancel();cardArtwork=null;}
        QueueApplicationAudioDemand(); QueueMediaDemand();
    }
    private void QueueMediaDemand(){
        if(stop.IsCancellationRequested||Interlocked.CompareExchange(ref mediaCardQueue,1,0)!=0)return;
        _=Task.Run(async()=>{bool applied=mediaCardWanted;try{
            do{applied=mediaCardWanted;var view=await presentation.SetMediaCardDemand(applied,stop.Token);await Publish(view,stop.Token);}while(applied!=mediaCardWanted&&!stop.IsCancellationRequested);
        }catch(Exception e)when(e is not OutOfMemoryException){if(!stop.IsCancellationRequested)log("media_card_demand_failed",new{type=e.GetType().Name});}
        finally{Volatile.Write(ref mediaCardQueue,0);if(applied!=mediaCardWanted&&!stop.IsCancellationRequested)QueueMediaDemand();}
        });
    }
    private void EmitMediaCard(JsonElement? supplied=null){lock(mediaProjectionGate){
        if(!mediaCardWanted){mediaCardProjection.Reset();if(lastMediaCard.Clear()){MediaCardChanged?.Invoke(new{available=true,hasSession=false});}return;}
        var provider=supplied??presentation.State.Providers.GetValueOrDefault("media");
        // A direct retry may read a newer track. Never attach lyrics from the prior session.
        if(supplied.HasValue&&applicationAudioPins.Card is null){bool panel;lock(currentGate)panel=currentPanel?.Data["nativeMusicView"]?.GetValue<bool>()==true;music.Observe(provider,true,panel);}
        var selected=music.CardState();
        var data=mediaCardProjection.Project(selected.Provider,selected.Lyrics,Environment.TickCount64,DateTimeOffset.UtcNow.ToUnixTimeMilliseconds());
        data=ApplicationAudioCard(data,provider);
        ProjectCardArtwork(data,out string png);
        if(!lastMediaCard.Changed(data,png))return;
        if(png.Length!=0)data["artworkPng"]=png;
        MediaCardChanged?.Invoke(data);
    }}
    private void ProjectCardArtwork(JsonObject data,out string png)
    {
        bool has=data["hasSession"]?.GetValue<bool>()==true;
        string Field(string name)=>data[name]?.GetValue<string>()??"";
        string session=Field("id"),track=Field("trackId"),album=CoverAlbum(Field("album")),artist=CoverArtist(Field("albumArtist"),Field("artist"));
        string key=has&&data["hasArtwork"]?.GetValue<bool>()==true?session+"\n"+track:"";
        if(desiredArtwork!=key){desiredArtwork=key;attemptedArtwork="";artworkCancel?.Cancel();}
        var cover=has&&cardArtwork is { } stored&&stored.Matches(session,track,album,artist)?stored:null;
        png=cover?.Base64??"";
        data["artworkPng"]=""; // keep wire field order, omit bytes while comparing metadata
        data["artworkIdentity"]=cover is null?"":cover.Session+"\n"+cover.Track;
        if(!mediaCardWanted||key.Length==0||artworkBusy||attemptedArtwork==key||cover?.Track==track)return;

        attemptedArtwork=key;
        artworkBusy=true;
        var cancel=CancellationTokenSource.CreateLinkedTokenSource(stop.Token);
        artworkCancel=cancel;
        _=Task.Run(async()=>{
            try{
                string image=await ReadTrackArtwork(session,track,cancel.Token);
                lock(mediaProjectionGate)if(image.Length>0&&mediaCardWanted&&!cancel.IsCancellationRequested&&desiredArtwork==key)
                    cardArtwork=new MediaCover(session,track,album,artist,image);
            }catch(Exception error)when(error is not OutOfMemoryException){/* Optional artwork falls back to the card material. */}
            finally{
                lock(mediaProjectionGate){if(ReferenceEquals(artworkCancel,cancel))artworkCancel=null;artworkBusy=false;}
                cancel.Dispose();if(!stop.IsCancellationRequested)EmitMediaCard();
            }
        });
    }

    private static string CoverAlbum(string value) => value.Trim() switch
    {
        "未知" or "未知专辑" or "Unknown" or "Unknown Album" or "Unknown album" => "",
        var album => album
    };
    private static string CoverArtist(string albumArtist,string artist)=>string.IsNullOrWhiteSpace(albumArtist)?artist.Trim():albumArtist.Trim();

    private async Task<string> ReadTrackArtwork(string sessionId,string trackId,CancellationToken superseded)
    {
        // A superseded request may be dropped while queued. Once sent, read its
        // response on the shared transport before discarding the stale cover.
        var result=await backend.Request("media-artwork",new{sessionId,trackId},stop.Token,cancelBeforeSend:superseded);
        if(!superseded.IsCancellationRequested&&!Flag(result,"available")&&Text(result,"reason")=="cover-stream-unavailable"){
            await Task.Delay(250,superseded);
            result=await backend.Request("media-artwork",new{sessionId,trackId},stop.Token,cancelBeforeSend:superseded);
        }
        string image=Text(result,"base64");
        if(superseded.IsCancellationRequested||!Flag(result,"available")||image.Length is <1 or >349528)return "";
        string returnedTrack=Text(result,"trackId");
        if(returnedTrack.Length>0)return returnedTrack==trackId?image:"";
        var observed=await backend.Request("media-read",new{},stop.Token,cancelBeforeSend:superseded);
        return !superseded.IsCancellationRequested&&Array(observed,"sessions").Any(row=>Text(row,"id")==sessionId&&Text(row,"trackId")==trackId)?image:"";
    }

    private JsonElement OfferedDockTrack(string itemId,string sessionId,string trackId)
    {
        var offered=Offered(itemId)??default;
        var media=Object(offered,"dockMedia");
        if(Text(offered,"nativeSurface")!="dock"||!Flag(offered,"enabled")||
           Text(media,"id")!=sessionId||Text(media,"trackId")!=trackId||sessionId.Length==0||trackId.Length==0)
            throw new InvalidOperationException("媒体或曲目已变化，请重新操作。");
        return media;
    }

    internal async Task<object> DockMediaArtwork(string itemId,string sessionId,string trackId)
    {
        var offered=OfferedDockTrack(itemId,sessionId,trackId);
        lock(mediaProjectionGate)if(cardArtwork is { } cached&&cached.Session==sessionId&&cached.Track==trackId)
            return new{base64=cached.Base64};
        string image=Flag(offered,"hasArtwork")?await ReadTrackArtwork(sessionId,trackId,stop.Token):"";
        _=OfferedDockTrack(itemId,sessionId,trackId);
        if(image.Length==0){
            var track=Array(presentation.State.Providers.GetValueOrDefault("media"),"sessions")
                .FirstOrDefault(row=>Text(row,"id")==sessionId&&Text(row,"trackId")==trackId);
            lock(mediaProjectionGate)if(cardArtwork is { } prior&&prior.Matches(sessionId,trackId,
                CoverAlbum(Text(track,"album")),CoverArtist(Text(track,"albumArtist"),Text(track,"artist"))))image=prior.Base64;
        }
        return new{base64=image};
    }

    internal Task DockMediaAction(string kind,string itemId,string sessionId,string trackId)
    {
        _=OfferedDockTrack(itemId,sessionId,trackId);
        if(kind is not ("media-previous" or "media-toggle" or "media-next"))throw new InvalidDataException();
        // A Dock popup is bound to its offered app, independently of the
        // explicit source pinned in the shared Bar/desktop music projection.
        return SendMediaCardTransport(kind,sessionId,trackId,0,false);
    }

    private Task SendMediaCardTransport(string kind,string sessionId,string trackId,double positionMs,bool requireSelected=true)=>
        NativeMediaCardTransport.Execute(kind,sessionId,trackId,positionMs,music,
            (operation,args)=>backend.Request(operation,args,stop.Token),state=>EmitMediaCard(state),
            error=>log("media_seek_reconcile_failed",new{type=error.GetType().Name}),requireSelected);

    internal async Task MediaCardAction(string kind,string sessionId,string trackId,double positionMs){
        if(await ApplicationAudioCardAction(kind,sessionId))return;
        if(kind is "media-retry" or "media-open"){
            var state=await backend.Request("media-read",new{},stop.Token);EmitMediaCard(state);if(kind=="media-retry")return;
            var pinnedAudio=applicationAudioPins.Card;var current=pinnedAudio is null?music.ResolveCardSource(state):NativeSystemPresentation.ApplicationMedia(state,presentation.State.Snapshot,pinnedAudio.Executable,pinnedAudio.Aumid,pinnedAudio.PackageFamily.Length>0);
            if(Text(current,"id")!=sessionId||Text(current,"trackId")!=trackId)throw new InvalidOperationException("播放来源或曲目已变化，请重新操作。");
            await OpenMediaSource(JsonSerializer.SerializeToElement(new{nativeSessionId=sessionId}));return;
        }
        await SendMediaCardTransport(kind,sessionId,trackId,positionMs,requireSelected:applicationAudioPins.Card is null);
    }
}
