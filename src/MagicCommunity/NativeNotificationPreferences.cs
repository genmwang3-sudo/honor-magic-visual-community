using System.IO;
using System.Text.Json;
namespace MagicCommunity;
internal static class NativeNotificationPreferences
{
    private static string PathFor(string directory)=>Path.Combine(directory,"notifications-preferences.json");
    internal static bool Read(string directory)=>Load(directory).Quiet;
    internal static NativeNotificationQuiet Load(string directory)
    {
        string path=PathFor(directory);if(!File.Exists(path))return new();
        if((File.GetAttributes(path)&FileAttributes.ReparsePoint)!=0)throw new InvalidDataException("Notification preferences cannot be a link.");
        using var file=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete);
        var bytes=new byte[513];int count=0,read;while(count<bytes.Length&&(read=file.Read(bytes,count,bytes.Length-count))>0)count+=read;
        if(count>512)throw new InvalidDataException("Notification preferences exceed bound.");
        using var document=JsonDocument.Parse(bytes.AsMemory(0,count),new JsonDocumentOptions{MaxDepth=4});var root=document.RootElement;
        if(root.ValueKind!=JsonValueKind.Object||root.EnumerateObject().Select(p=>p.Name).Distinct().Count()!=root.EnumerateObject().Count())throw new InvalidDataException("Duplicate/invalid notification fields.");
        int schema=root.GetProperty("schema").GetInt32();if(schema is not (1 or 2))throw new InvalidDataException("Notification preference schema differs.");
        bool quiet=root.GetProperty("quiet").GetBoolean();if(schema==1)return new(Quiet:quiet);
        bool Flag(string k)=>root.TryGetProperty(k,out var v)&&v.GetBoolean();
        int Number(string k,int fallback)=>root.TryGetProperty(k,out var v)?v.GetInt32():fallback;
        var result=new NativeNotificationQuiet(quiet,Flag("game"),Flag("schedule"),Number("start",1320),Number("end",480),Number("days",127));
        if(result.Start is <0 or >1439||result.End is <0 or >1439||result.Start==result.End||result.Days is <1 or >127)throw new InvalidDataException("Notification schedule outside bounds.");return result;
    }
    internal static void Save(string directory,bool quiet)=>Save(directory,Load(directory) with{Quiet=quiet});
    internal static void Save(string directory,NativeNotificationQuiet p)=>StateStore.AtomicWrite(PathFor(directory),JsonSerializer.Serialize(new{schema=2,quiet=p.Quiet,game=p.Game,schedule=p.Schedule,start=p.Start,end=p.End,days=p.Days}),null);
}
