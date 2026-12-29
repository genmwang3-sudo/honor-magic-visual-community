using System.Text;
using System.Text.Json;

namespace MagicCommunity;

internal interface IPairedTextClipboard : IDisposable
{
    uint Sequence { get; }
    string? ReadNew(uint sequence);
    bool ApplyIfUnchanged(string text,uint sequence);
}

// Called on the host dispatcher. A clipboard handle exists only for one explicitly allowed live peer.
internal sealed class PairedDesktopClipboard(Func<Action,IPairedTextClipboard> open,
    Func<string,object,CancellationToken,Task<JsonElement>> call) : IDisposable
{
    private IPairedTextClipboard? clipboard;
    private CancellationTokenSource? lifetime;
    private string? device,epoch,taking,lastTake;
    private bool sending;
    private uint observed;
    private long sequence,generation;
    private static readonly UTF8Encoding Utf8=new(false,true);
    internal static bool Plain(string? value)
    {
        if(value is not {Length:>0 and <=4096}||value.Any(c=>c=='\u007f'||c<' '&&c is not ('\t' or '\r' or '\n')))return false;
        try{return Utf8.GetByteCount(value)<=4096;}catch(EncoderFallbackException){return false;}
    }
    private static string? Field(JsonElement value,string key)=>value.ValueKind==JsonValueKind.Object&&value.TryGetProperty(key,out var v)&&v.ValueKind==JsonValueKind.String?v.GetString():null;
    internal void Update(bool online,JsonElement view)
    {
        string? id=Field(view,"deviceId"),next=Field(view,"epoch");
        if(!online||!Guid.TryParseExact(id,"D",out _)||!Guid.TryParseExact(next,"D",out _)){Dispose();return;}
        if(device!=id||epoch!=next)
        {
            Dispose();device=id;epoch=next;lifetime=new();
            try{clipboard=open(OnChange);observed=clipboard.Sequence;}
            catch(Exception e)when(e is not OutOfMemoryException){Dispose();return;}
        }
        var item=Field(view,"pending");
        if(Guid.TryParseExact(item,"D",out _)&&item!=lastTake)_=Receive(item!);
    }
    private async void OnChange()
    {
        var port=clipboard;var life=lifetime;
        if(sending||port==null||life==null)return;
        long lease=generation; sending=true;
        try{
            uint current=port.Sequence;if(current==0||current==observed)return;observed=current;
            string? text=port.ReadNew(current);
            if(!Plain(text)||port.Sequence!=current)return;
            await call("/clipboard/publish",new{deviceId=device,epoch,id=Guid.NewGuid().ToString("D"),seq=++sequence,text},life.Token);
        }catch(Exception e)when(e is not OutOfMemoryException){/* Keep local contents on failure. */}
        finally{
            if(lease==generation){
                sending=false;
                if(port.Sequence!=0&&port.Sequence!=observed)OnChange();
            }
        }
    }
    private async Task Receive(string id)
    {
        var port=clipboard!;var life=lifetime!;string? expectedEpoch=epoch;long expectedGeneration=generation;
        taking=lastTake=id;
        try{
            uint before=port.Sequence;
            var data=await call("/clipboard/take",new{deviceId=device,epoch=expectedEpoch,id},life.Token);
            string? text=Field(data,"text");
            if(expectedGeneration!=generation||taking!=id||Field(data,"epoch")!=expectedEpoch||Field(data,"id")!=id||!Plain(text))return;
            if(port.ApplyIfUnchanged(text!,before))observed=port.Sequence;
        }catch(Exception e)when(e is not OutOfMemoryException){/* Keep the current local clipboard. */}
        finally{if(expectedGeneration==generation&&taking==id)taking=null;}
    }
    public void Dispose()
    {
        if(lifetime==null&&clipboard==null)return;
        ++generation;lifetime?.Cancel();lifetime?.Dispose();lifetime=null;
        clipboard?.Dispose();clipboard=null;epoch=device=taking=lastTake=null;sending=false;observed=0;sequence=0;
    }
}
