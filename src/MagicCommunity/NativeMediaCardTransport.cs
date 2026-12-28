using System.IO;
using System.Text.Json;
using static MagicCommunity.NativeSystemPanel;
namespace MagicCommunity;

// User-gesture-only transport. A drag preview never becomes an invented media
// position: only actual backend snapshots are republished after the command.
internal static class NativeMediaCardTransport
{
    internal static async Task Execute(string kind,string sessionId,string trackId,double positionMs,
        NativeToolbarMusic music,Func<string,object,Task<JsonElement>> request,Action<JsonElement> publish,
        Action<Exception>? reconcileFailed=null,bool requireSelected=true)
    {
        string action=kind switch{"media-previous"=>"previous","media-next"=>"next","media-toggle"=>"toggle","media-seek"=>"seek",_=>throw new InvalidDataException()};
        var state=await request("media-read",new{});publish(state);
        var current=requireSelected?music.ResolveCardSource(state):Array(state,"sessions")
            .SingleOrDefault(row=>Text(row,"id")==sessionId&&Text(row,"trackId")==trackId);
        if(sessionId.Length==0||trackId.Length==0||Text(current,"id")!=sessionId||Text(current,"trackId")!=trackId)
            throw new InvalidOperationException("播放来源或曲目已变化，请重新操作。");
        bool supported=action switch{
            "previous"=>Flag(current,"canPrevious"),"next"=>Flag(current,"canNext"),"seek"=>Flag(current,"canSeek"),
            _=>Flag(current,Number(current,"status")==4?"canPause":"canPlay")};
        if(!supported)throw new InvalidOperationException(action=="seek"?"当前媒体来源不支持调整播放进度。":"当前媒体来源不支持此操作。");
        if(action=="seek"){
            double low=Math.Max(0,Number(current,"seekMinMs")),high=Number(current,"seekMaxMs");
            if(!double.IsFinite(positionMs)||!double.IsFinite(low)||!double.IsFinite(high)||high<=low||positionMs<low||positionMs>high||positionMs>604800000)
                throw new InvalidOperationException("播放进度已超出当前媒体可调整范围。");
        }
        try{
            var result=await request("media-action",new{action,sessionId,trackId,positionMs});
            if(!Flag(result,"accepted"))throw new InvalidOperationException("媒体来源未接受操作，请稍后重试。");
        }
        finally{
            if(action=="seek")try{publish(await request("media-read",new{}));}
            catch(Exception error)when(error is not OutOfMemoryException){reconcileFailed?.Invoke(error);}
        }
    }
}
