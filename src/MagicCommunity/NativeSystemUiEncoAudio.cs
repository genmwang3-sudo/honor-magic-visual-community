using System.IO;
using System.Text.Json;
using static MagicCommunity.NativeSystemPanel;
namespace MagicCommunity;
internal sealed partial class NativeSystemUiSession
{
    internal Action<object>? EncoAudioChanged;
    private volatile bool encoCardWanted;
    private int encoDemandQueue;
    private string encoAudioStamp="";
    internal void EncoCardDemand(bool wanted)
    {
        if(encoCardWanted==wanted)return;encoCardWanted=wanted;QueueEncoDemand();
    }
    private void QueueEncoDemand()
    {
        if(stop.IsCancellationRequested||Interlocked.CompareExchange(ref encoDemandQueue,1,0)!=0)return;
        _=Task.Run(async()=>{
            bool applied=encoCardWanted;
            try{do{applied=encoCardWanted;var view=await presentation.SetEncoCardDemand(applied,stop.Token);await Publish(view,stop.Token);}while(applied!=encoCardWanted&&!stop.IsCancellationRequested);}
            catch(Exception error)when(error is not OutOfMemoryException){if(!stop.IsCancellationRequested)log("enco_audio_demand_failed",new{type=error.GetType().Name});}
            finally{Volatile.Write(ref encoDemandQueue,0);if(applied!=encoCardWanted&&!stop.IsCancellationRequested)QueueEncoDemand();}
        });
    }
    private void EmitEncoAudio()
    {
        if(!encoCardWanted){encoAudioStamp="";return;}
        var data=ObjectFromProvider("audio");string stamp=data.ValueKind==JsonValueKind.Object?data.GetRawText():"{}";
        if(stamp==encoAudioStamp)return;encoAudioStamp=stamp;
        EncoAudioChanged?.Invoke(data.ValueKind==JsonValueKind.Object?(object)data:new{available=false});
    }
    internal static string EncoAudioTarget(JsonElement headset,JsonElement audio)
    {
        if(!Flag(headset,"deviceConnected")||!Flag(audio,"available"))return "";
        static string Normalize(string value)=>new(value.Where(char.IsLetterOrDigit).Select(char.ToLowerInvariant).ToArray());
        string name=Normalize(Text(headset,"deviceName")),id=Text(audio,"defaultDeviceId");
        if(name.Length<4||id.Length==0)return "";
        var matches=Array(audio,"devices").Where(row=>Normalize(Text(row,"name")).Contains(name,StringComparison.Ordinal)).ToArray();
        return matches.Length==1&&Text(matches[0],"id")==id&&Normalize(Text(audio,"defaultDeviceName")).Contains(name,StringComparison.Ordinal)?id:"";
    }
    internal async Task EncoAudioAction(string kind,JsonElement headset,string expected,double value)
    {
        if(!encoCardWanted||expected.Length==0||!double.IsFinite(value)||value is <0 or >1)throw new InvalidDataException("耳机音频状态已变化。");
        var audio=await backend.Request("audio-read",new{},stop.Token);
        if(EncoAudioTarget(headset,audio)!=expected)throw new InvalidOperationException("当前输出不是这副耳机，请先在系统中切换输出设备。");
        object command=kind switch{
            "encodeck-volume"=>new{action="set-volume",deviceId=expected,value},
            "encodeck-mute"=>(object)new{action="set-mute",deviceId=expected,value=!Flag(audio,"muted")},
            _=>throw new InvalidDataException()
        };
        var result=await backend.Request("audio-action",command,stop.Token);
        if(!Flag(result,"accepted"))throw new InvalidOperationException("音频设备未接受操作。");
    }
}
