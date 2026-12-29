using System.IO;
using System.IO.Compression;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Node=MagicCommunity.NativeHandoffStorage.Node;

namespace MagicCommunity;

// One event-driven decoder per handoff service. No UI-thread file inspection,
// no polling, and no ownership of the files referenced by attachments.
internal sealed class NativeHandoffAttachmentCache : IDisposable
{
    internal const int MaximumEntries=8,MaximumBytes=4*1024*1024,DecodeSide=512,MaximumWaiters=2;
    internal sealed record Preview(string Name,long Bytes,bool Present,BitmapSource? Image,string Detail,string NativeImage="");
    private sealed record Cached(long Length,long Modified,Preview Value,long Age,int Bytes,bool EditorImageDeferred);
    private readonly Dictionary<string,Cached> cache=new(StringComparer.OrdinalIgnoreCase);
    private readonly SemaphoreSlim worker=new(1,1);
    private readonly object gate=new();private long generation,age;private int bytes,waiters,active;private bool disposed;
    private TaskCompletionSource<bool>? capacity;
    private void CapacityChanged(){var previous=capacity;capacity=null;previous?.TrySetResult(true);}
    internal string? LastFailure{get;private set;}
    internal (int Entries,int Bytes,int Active,int Waiters) Metrics{get{lock(gate)return(cache.Count,bytes,active,waiters);}}
    internal async Task<Preview?> Read(Node node,CancellationToken cancel,bool nativeOnly=false){
        long epoch;lock(gate){if(disposed||waiters>=MaximumWaiters)return null;epoch=generation;++waiters;}
        try{await worker.WaitAsync(cancel).ConfigureAwait(false);}finally{lock(gate){--waiters;CapacityChanged();}}
        lock(gate)++active;
        var work=Task.Run(()=>{
            try{return Load(node,epoch,nativeOnly);}finally{lock(gate){--active;worker.Release();CapacityChanged();}}
        });
        return await work.WaitAsync(cancel).ConfigureAwait(false);
    }
    // Busy readers wait for an existing worker/capacity notification, never a
    // timer/poll. Callers own the hover deadline and cancellation. Three tries
    // bound contention without increasing the decoder or waiter limits.
    internal async Task<Preview?> ReadWhenReady(Node node,CancellationToken cancel,bool nativeOnly=false){
        for(int attempt=0;attempt<3;attempt++){
            Task available;long epoch;lock(gate){if(disposed)return null;available=(capacity??=new(TaskCreationOptions.RunContinuationsAsynchronously)).Task;epoch=generation;}
            var result=await Read(node,cancel,nativeOnly).ConfigureAwait(false);if(result is not null)return result;
            lock(gate)if(disposed||generation!=epoch)return null;
            if(attempt<2)await available.WaitAsync(cancel).ConfigureAwait(false);
        }return null;
    }
    private Preview? Load(Node node,long epoch,bool nativeOnly){
        string name=Name(node);Preview result;long length=node.Bytes,modified=0;
        try{
            if(!NativeHandoffStorage.LocalFile(node.Path))return new(name,length,false,null,"无法预览此路径");
            var file=new FileInfo(node.Path);if(!file.Exists)return new(name,length,false,null,"文件已不在原位置");
            name=file.Name;length=file.Length;modified=file.LastWriteTimeUtc.Ticks;
            lock(gate){
                if(disposed||generation!=epoch)return null;
                if(cache.TryGetValue(node.Path,out var hit)&&hit.Length==length&&hit.Modified==modified&&
                    (nativeOnly||!hit.EditorImageDeferred)){
                    cache[node.Path]=hit with{Age=++age};return hit.Value;
                }
            }
            BitmapSource? image=null;string detail="";
            if(node.Kind=="image"&&length<=NativeHandoffStorage.ImageLimit){
                using var stream=new FileStream(node.Path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete);
                var header=BitmapDecoder.Create(stream,BitmapCreateOptions.DelayCreation,BitmapCacheOption.None).Frames[0];
                int width=header.PixelWidth,height=header.PixelHeight;detail=$"{width} × {height}";
                if(width>0&&height>0&&(long)width*height<=16*1024*1024){
                    double fit=Math.Min(1,DecodeSide/(double)Math.Max(width,height));stream.Position=0;
                    var value=new BitmapImage();value.BeginInit();value.CacheOption=BitmapCacheOption.OnLoad;
                    value.DecodePixelWidth=Math.Max(1,(int)(width*fit));value.DecodePixelHeight=Math.Max(1,(int)(height*fit));value.StreamSource=stream;value.EndInit();value.Freeze();image=value;
                }else detail+=" · 图片过大，已省略预览";
            }else if(node.Kind=="image")detail="图片超过 20 MiB，已省略预览";
            else if(file.Extension.Equals(".zip",StringComparison.OrdinalIgnoreCase)&&length is >=22 and <=20*1024*1024){
                using var stream=file.OpenRead();int size=(int)Math.Min(length,65557);byte[] tail=new byte[size];stream.Position=length-size;stream.ReadExactly(tail);
                for(int at=tail.Length-22;at>=0;--at)if(BitConverter.ToUInt32(tail,at)==0x06054b50u){int count=BitConverter.ToUInt16(tail,at+10);uint central=BitConverter.ToUInt32(tail,at+12);detail=$"{count} 个条目";if(count<=1024&&central<=1024*1024){stream.Position=0;using var zip=new ZipArchive(stream,ZipArchiveMode.Read);foreach(var entry in zip.Entries.Take(3))detail+="\n"+entry.FullName[..Math.Min(100,entry.FullName.Length)];}break;}
            }
            result=new(name,length,true,image,detail,image is null?"":NativeImage(image));LastFailure=null;
        }catch(Exception error)when(error is IOException or InvalidDataException or UnauthorizedAccessException or NotSupportedException or ArgumentException or FormatException or InvalidOperationException or System.Runtime.InteropServices.COMException){LastFailure=error.ToString();result=new(name,length,File.Exists(node.Path),null,"无法读取预览");}
        // The native popup consumes the encoded thumbnail only. Keep its exact
        // pixels, but do not pin the larger WPF surface until the editor needs it.
        bool deferred=nativeOnly&&result.Image is not null;
        if(deferred)result=result with{Image=null};
        int cost=(result.Image is {} bitmap?checked(bitmap.PixelWidth*bitmap.PixelHeight*4):0)+result.NativeImage.Length*2;
        lock(gate){
            if(disposed||generation!=epoch)return null;
            if(cache.Remove(node.Path,out var old))bytes-=old.Bytes;
            while(cache.Count>0&&(cache.Count>=MaximumEntries||bytes+cost>MaximumBytes)){var oldest=cache.MinBy(v=>v.Value.Age);cache.Remove(oldest.Key);bytes-=oldest.Value.Bytes;}
            if(cost<=MaximumBytes){cache[node.Path]=new(length,modified,result,++age,cost,deferred);bytes+=cost;}
        }
        return result;
    }
    private static string NativeImage(BitmapSource image){
        double fit=Math.Min(1,128d/Math.Max(image.PixelWidth,image.PixelHeight));var small=new TransformedBitmap(image,new ScaleTransform(fit,fit));small.Freeze();
        using var output=new MemoryStream();var png=new PngBitmapEncoder();png.Frames.Add(BitmapFrame.Create(small));png.Save(output);
        if(output.Length>16000){output.SetLength(0);var jpeg=new JpegBitmapEncoder{QualityLevel=70};jpeg.Frames.Add(BitmapFrame.Create(small));jpeg.Save(output);}
        return output.Length<=16000?Convert.ToBase64String(output.ToArray()):"";
    }
    internal static string Name(Node node){string name=node.Name.Length>0?node.Name:Path.GetFileName(node.Path);string suffix=Path.GetExtension(node.Path);if(suffix.Length==0&&node.Extension.Length>0)suffix="."+node.Extension.ToLowerInvariant();if(suffix.Length>0&&!name.EndsWith(suffix,StringComparison.OrdinalIgnoreCase))name+=suffix;return name;}
    internal static string Size(long bytes){double value=Math.Max(0,bytes);string[] units=["B","KB","MB","GB","TB"];int unit=0;while(value>=1024&&unit<units.Length-1){value/=1024;++unit;}return unit==0?$"{value:0} {units[unit]}":$"{value:0.##} {units[unit]}";}
    internal void Clear(){lock(gate){++generation;cache.Clear();bytes=0;LastFailure=null;CapacityChanged();}}
    public void Dispose(){lock(gate){disposed=true;++generation;cache.Clear();bytes=0;LastFailure=null;CapacityChanged();}}
}
