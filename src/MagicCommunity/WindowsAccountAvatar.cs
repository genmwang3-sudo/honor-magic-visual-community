using System.IO;
using System.Security.Principal;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Microsoft.Win32;
namespace MagicCommunity;

// One bounded local image. Work is coalesced on demand/settings/file events,
// never on a timer and never on the UI thread. No image or identity is logged.
internal sealed class WindowsAccountAvatar : IDisposable
{
    internal const int InputLimit=2*1024*1024,OutputLimit=65536;
    private readonly object gate=new();private readonly CancellationTokenSource stop=new();
    private readonly Func<CancellationToken,Task<byte[]?>> primary;private readonly Func<IEnumerable<string>> candidates;
    private readonly Func<string,BitmapSource?,Task> publish;private bool enabled,scheduled,disposed;private long revision;
    private Task work=Task.CompletedTask;private string current="",watched="";private FileSystemWatcher? watcher;
    internal WindowsAccountAvatar(Func<CancellationToken,Task<byte[]?>> primary,Func<string,BitmapSource?,Task> publish,Func<IEnumerable<string>>? candidates=null){
        this.primary=primary;this.publish=publish;this.candidates=candidates??Candidates;
    }
    internal Task WhenIdle{get{lock(gate)return work;}}
    internal void SetEnabled(bool value){lock(gate){if(disposed||enabled==value)return;enabled=value;Queue();}}
    internal void Refresh(){lock(gate){if(!disposed&&enabled)Queue();}}
    private void Queue(){++revision;if(scheduled)return;scheduled=true;work=Task.Run(Run);}
    private async Task Run(){
        try{while(true){
            long version;bool read;lock(gate){if(disposed)return;version=revision;read=enabled;}
            var photo=(Png:"",Portrait:(BitmapSource?)null);string source="";
            if(read){
                byte[]? image=null;try{image=await primary(stop.Token);}catch(Exception e)when(e is not OutOfMemoryException&&!stop.IsCancellationRequested){}
                if(image is not null)photo=Normalize(image);
                if(photo.Png.Length==0)try{foreach(string path in candidates().Take(24)){
                    try{if(!LocalPath(path))continue;using var stream=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete);if(stream.Length is <1 or >InputLimit)continue;var bytes=new byte[checked((int)stream.Length)];await stream.ReadExactlyAsync(bytes,stop.Token);photo=Normalize(bytes);if(photo.Png.Length>0){source=path;break;}}
                    catch(Exception e)when(e is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException){}
                }}catch(Exception e)when(e is not OutOfMemoryException&&e is not OperationCanceledException){photo=("",null);}
            }
            bool changed;lock(gate){if(disposed)return;if(version!=revision)continue;changed=current!=photo.Png;current=photo.Png;Watch(source);}
            if(changed)await publish(photo.Png,photo.Portrait);
            lock(gate){if(disposed)return;if(version==revision){scheduled=false;return;}}
        }}catch(OperationCanceledException)when(stop.IsCancellationRequested){}
        catch(Exception e)when(e is not OutOfMemoryException){lock(gate){scheduled=false;}}
    }
    private void Watch(string path){
        string directory=path.Length==0?"":Path.GetDirectoryName(path)??"";if(directory==watched)return;
        watcher?.Dispose();watcher=null;watched="";
        if(directory.Length==0)return;
        try{watcher=new(directory){IncludeSubdirectories=false,NotifyFilter=NotifyFilters.FileName|NotifyFilters.LastWrite|NotifyFilters.Size,InternalBufferSize=4096};
            watcher.Changed+=(_,_)=>Refresh();watcher.Created+=(_,_)=>Refresh();watcher.Deleted+=(_,_)=>Refresh();watcher.Renamed+=(_,_)=>Refresh();watcher.Error+=(_,_)=>Refresh();watcher.EnableRaisingEvents=true;watched=directory;
        }catch(Exception e)when(e is IOException or UnauthorizedAccessException or ArgumentException){watcher?.Dispose();watcher=null;}
    }
    internal static bool LocalPath(string path){
        try{if(!Path.IsPathFullyQualified(path)||path.StartsWith(@"\",StringComparison.Ordinal)||!new[]{".png",".jpg",".jpeg",".bmp"}.Contains(Path.GetExtension(path),StringComparer.OrdinalIgnoreCase))return false;
            for(string? current=Path.GetFullPath(path);current is not null;current=Path.GetDirectoryName(current))if((File.GetAttributes(current)&FileAttributes.ReparsePoint)!=0)return false;
            return true;
        }catch(Exception e)when(e is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException){return false;}
    }
    private static IEnumerable<string> Candidates(){
        var result=new List<string>();
        try{using var user=WindowsIdentity.GetCurrent();string? sid=user.User?.Value;
            if(sid is not null){using var view=RegistryKey.OpenBaseKey(RegistryHive.LocalMachine,RegistryView.Registry64);using var key=view.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\AccountPicture\Users\"+sid);
                if(key is not null)foreach(string name in new[]{"Image192","Image128","Image96","Image64","Image48","Image448"})if(key.GetValue(name,null,RegistryValueOptions.DoNotExpandEnvironmentNames) is string path)result.Add(path);}
        }catch(Exception e)when(e is UnauthorizedAccessException or System.Security.SecurityException or IOException){}
        try{string folder=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData),"Microsoft/Windows/AccountPictures");
            if(Directory.Exists(folder))result.AddRange(new DirectoryInfo(folder).EnumerateFiles().Take(32).OrderByDescending(f=>f.LastWriteTimeUtc).Take(16).Select(f=>f.FullName));
        }catch(Exception e)when(e is UnauthorizedAccessException or IOException){}
        return result.Distinct(StringComparer.OrdinalIgnoreCase);
    }
    internal static (string Png,BitmapSource? Portrait) Normalize(byte[] bytes){
        if(bytes.Length is <8 or >InputLimit)return ("",null);
        try{using var stream=new MemoryStream(bytes,false);var decoder=BitmapDecoder.Create(stream,BitmapCreateOptions.PreservePixelFormat,BitmapCacheOption.OnDemand);
            if(decoder.Frames.Count==0)return ("",null);var frame=decoder.Frames[0];int w=frame.PixelWidth,h=frame.PixelHeight;
            if(w<1||h<1||w>4096||h>4096||(long)w*h>16*1024*1024)return ("",null);
            // Decode only the bounded thumbnail before making a centred square.
            var image=new BitmapImage();image.BeginInit();image.CacheOption=BitmapCacheOption.OnLoad;image.DecodePixelWidth=Math.Min(w,128);image.StreamSource=stream;stream.Position=0;image.EndInit();image.Freeze();
            int side=Math.Min(image.PixelWidth,image.PixelHeight);var crop=new CroppedBitmap(image,new Int32Rect((image.PixelWidth-side)/2,(image.PixelHeight-side)/2,side,side));crop.Freeze();
            (byte[] Png, BitmapSource Portrait) Encode(int size)
            {
                var scaled = new TransformedBitmap(crop, new ScaleTransform(size / (double)side, size / (double)side));
                scaled.Freeze();
                var encoder = new PngBitmapEncoder();
                encoder.Frames.Add(BitmapFrame.Create(scaled));
                using var output = new MemoryStream();
                encoder.Save(output);
                return (output.ToArray(), scaled);
            }
            var result = Encode(128);
            if (result.Png.Length > OutputLimit) result = Encode(96);
            return result.Png.Length <= OutputLimit ? (Convert.ToBase64String(result.Png), result.Portrait) : ("", null);
        }catch(Exception e)when(e is NotSupportedException or FileFormatException or ArgumentException or InvalidOperationException or IOException){return ("",null);}
    }
    public void Dispose(){lock(gate){if(disposed)return;disposed=true;++revision;watcher?.Dispose();watcher=null;current="";}stop.Cancel();_ = WhenIdle.ContinueWith(_=>stop.Dispose(),CancellationToken.None,TaskContinuationOptions.ExecuteSynchronously,TaskScheduler.Default);}
}
