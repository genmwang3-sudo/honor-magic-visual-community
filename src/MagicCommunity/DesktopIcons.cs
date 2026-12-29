using System.Collections.Concurrent;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows.Interop;
using System.Windows.Media.Imaging;

namespace MagicCommunity;

// One background STA extracts icons for all displays.
public sealed class DesktopIcons : IDisposable
{
    private const int IconSlots=512;
    private const long IconMemory=16*1024*1024;
    private readonly ConcurrentDictionary<string,string> cache=new();
    private readonly ConcurrentDictionary<string,string> identities=new();
    private long identityVersion;
    internal long IdentityVersion=>Interlocked.Read(ref identityVersion);
    internal string ApplicationIdentity(ApplicationIconSource source)=>identities.GetValueOrDefault("application:"+source.Stamp,"");
    internal string DesktopIdentity(DesktopItem item)=>identities.GetValueOrDefault(DesktopKey(item,false),"");
    internal static bool ImageThumbnail(string path)=>Path.GetExtension(path).ToLowerInvariant() is
        ".png" or ".jpg" or ".jpeg" or ".jpe" or ".gif" or ".bmp" or ".dib" or ".tif" or ".tiff" or ".webp" or ".heic" or ".heif" or ".avif" or ".jxr";
    internal static bool FileThumbnail(string path)=>ImageThumbnail(path)||Path.GetExtension(path).ToLowerInvariant() is
        ".mp4" or ".m4v" or ".mov" or ".avi" or ".wmv" or ".asf" or ".mpg" or ".mpeg" or ".mpe" or ".m2v" or
        ".mkv" or ".webm" or ".ts" or ".mts" or ".m2ts" or ".3gp" or ".3g2" or ".vob" or ".flv" or ".ogv";
    private static bool LocalFolderMetadata(string path){
        if(!Path.IsPathFullyQualified(path)||path.StartsWith(@"\\",StringComparison.Ordinal))return false;
        try{return new DriveInfo(Path.GetPathRoot(path)!).DriveType==DriveType.Fixed;}
        catch(IOException){return false;}catch(UnauthorizedAccessException){return false;}
    }
    private static string DesktopKey(DesktopItem item,bool bitmap,bool sourceMetadata=false){
        string id=(bitmap?"panel:":"")+DesktopGridActions.ItemId(item);
        if(!item.IsVirtual&&(!item.IsFolder||(Path.GetExtension(item.Target).ToLowerInvariant() is ".lnk" or ".url")&&LocalFolderMetadata(item.Target))&&!item.Target.StartsWith(@"\\",StringComparison.Ordinal)&&(bitmap||FileThumbnail(item.Target)||Path.GetExtension(item.Target).ToLowerInvariant() is ".exe" or ".lnk" or ".url" or ".ico"))try{var file=new FileInfo(item.Target);if(file.Exists)id+=":"+file.Length+":"+file.LastWriteTimeUtc.Ticks;}catch(IOException){}catch(UnauthorizedAccessException){}
        // Recovery reads can observe desktop.ini changes when reopening or
        // invalidating the panel. Snapshot identity queries keep metadata-free
        // directory keys; no file IO is added to native paint/animation frames.
        if(sourceMetadata&&item.IsFolder&&!item.IsVirtual&&LocalFolderMetadata(item.Target)&&
            Path.GetExtension(item.Target).ToLowerInvariant() is not (".lnk" or ".url")){
            try{
                var directory=new DirectoryInfo(item.Target);
                id+=directory.Exists?":directory:"+((int)directory.Attributes)+":"+
                    ((directory.Attributes&FileAttributes.ReparsePoint)!=0?"reparse":ApplicationIconSource.FileStamp(Path.Combine(item.Target,"desktop.ini"))):":directory:missing";
            }catch(IOException){id+=":directory:unavailable";}catch(UnauthorizedAccessException){id+=":directory:unavailable";}
        }
        return id;
    }
    private sealed record IconRead(DesktopItem Item,string Id,bool Bitmap,ApplicationIconSource? Application,bool Retry=false);
    private readonly BlockingCollection<IconRead> queue=new(512);
    private readonly object retryGate=new();
    private readonly Dictionary<string,IconRead> retryIcons=new(StringComparer.Ordinal);
    private Timer? retryTimer;
    private readonly Action notify;
    private readonly Timer notifyTimer;
    private int notificationQueued;
    private void QueueNotification(){if(Interlocked.CompareExchange(ref notificationQueued,1,0)!=0)return;try{notifyTimer.Change(75,Timeout.Infinite);}catch(ObjectDisposedException){Interlocked.Exchange(ref notificationQueued,0);}}
    private long bytes,age,recycleVersion;
    private readonly ConcurrentDictionary<string,long> ages=new();
    private readonly ConcurrentDictionary<string,byte> completed=new();
    private volatile bool disposed;
    private Action? inspection;
    internal bool Inspect(Action action){
        if(disposed||Interlocked.CompareExchange(ref inspection,action,null) is not null)return false;
        try{queue.TryAdd(new(new DesktopItem(),"",false,null));return true;}
        catch(InvalidOperationException){Interlocked.CompareExchange(ref inspection,null,action);return false;}
    }
    private readonly object imageGate=new();
    private readonly Dictionary<string,FileSystemWatcher> imageWatches=new(StringComparer.OrdinalIgnoreCase);
    private readonly ConcurrentDictionary<string,byte> changedImages=new(StringComparer.OrdinalIgnoreCase);
    internal event Action<string>? ImageChanged;
    internal event Action<string>? ApplicationIconFailed;
    private void ImageFileChanged(string path)
    {
        if(disposed||!watchedImages.ContainsKey(path))return;
        string prefix=DesktopGridActions.ItemId(new DesktopItem{Target=path})+":";
        foreach(var key in cache.Keys.Where(key=>key.StartsWith(prefix,StringComparison.Ordinal)||
            key.StartsWith("panel:"+prefix,StringComparison.Ordinal)||key.StartsWith("application:",StringComparison.Ordinal)&&key.Contains(path,StringComparison.OrdinalIgnoreCase)))
            if(cache.TryRemove(key,out var value)){Interlocked.Add(ref bytes,-value.Length*2L);ages.TryRemove(key,out _);completed.TryRemove(key,out _);identities.TryRemove(key,out _);}
        changedImages[path]=0;
        QueueNotification();
    }
    private void WatchImage(string path)
    {
        if(!FileThumbnail(path)&&!Path.GetExtension(path).Equals(".ico",StringComparison.OrdinalIgnoreCase))return;
        if(!Path.IsPathFullyQualified(path)||path.StartsWith(@"\\",StringComparison.Ordinal))return;
        if(watchedImages.Count>=512&&!watchedImages.ContainsKey(path))return;
        watchedImages.TryAdd(path,0);
        string? directory=Path.GetDirectoryName(path);if(directory is null)return;
        lock(imageGate){
            if(disposed||imageWatches.ContainsKey(directory)||imageWatches.Count>=4)return;
            try{
                var watch=new FileSystemWatcher(directory){NotifyFilter=NotifyFilters.FileName|NotifyFilters.LastWrite|NotifyFilters.Size,IncludeSubdirectories=false};
                watch.Changed+=(_,e)=>ImageFileChanged(e.FullPath);watch.Created+=(_,e)=>ImageFileChanged(e.FullPath);watch.Deleted+=(_,e)=>ImageFileChanged(e.FullPath);
                watch.Renamed+=(_,e)=>{ImageFileChanged(e.OldFullPath);ImageFileChanged(e.FullPath);};
                watch.Error+=(_,_)=>{foreach(string image in watchedImages.Keys.Where(p=>StringComparer.OrdinalIgnoreCase.Equals(Path.GetDirectoryName(p),directory)))ImageFileChanged(image);};
                imageWatches.Add(directory,watch);watch.EnableRaisingEvents=true;
            }catch(IOException){}catch(UnauthorizedAccessException){}
        }
    }
    private readonly ConcurrentDictionary<string,byte> watchedImages=new(StringComparer.OrdinalIgnoreCase);
    public DesktopIcons(Action notify)
    {
        this.notify=notify;notifyTimer=new(timerState=>{Interlocked.Exchange(ref notificationQueued,0);if(!disposed){foreach(var path in changedImages.Keys)if(changedImages.TryRemove(path,out _))ImageChanged?.Invoke(path);this.notify();}},null,Timeout.Infinite,Timeout.Infinite);var thread=new Thread(Run){IsBackground=true,Name="Magic shell icons"};thread.SetApartmentState(ApartmentState.STA);thread.Start();
    }
    internal void InvalidateApplication(string identity)
    {
        string prefix="application:"+identity+"|";
        foreach(var id in cache.Keys.Where(id=>id.StartsWith(prefix,StringComparison.Ordinal)))
            if(cache.TryRemove(id,out var prior)){Interlocked.Add(ref bytes,-prior.Length*2L);ages.TryRemove(id,out _);completed.TryRemove(id,out _);identities.TryRemove(id,out _);}
    }
    internal string? GetApplication(ApplicationIconSource source) => LookupApplication(source).Uri;

    internal (string? Uri, bool Pending) LookupApplication(ApplicationIconSource source)
    {
        WatchImage(source.Image);WatchImage(source.Path);
        string key="application:"+source.Stamp;
        var uri=Cached(key,new(){Target=source.Path},true,source);
        if(uri is not null)return (uri,false);
        if(!completed.ContainsKey(key)&&cache.ContainsKey(key))return (null,true);
        // The worker may have finished after Cached returned a miss.
        return cache.TryGetValue(key,out uri)&&uri.Length!=0?(uri,false):(null,false);
    }
    public string? Get(DesktopItem item,bool bitmap=false)=>Lookup(item,bitmap).Uri;
    internal (string? Uri,bool Pending) Lookup(DesktopItem item,bool bitmap=false)
    {
        string id=DesktopKey(item,bitmap,sourceMetadata:true);
        if(!item.IsVirtual&&!item.IsFolder&&(bitmap||FileThumbnail(item.Target)||Path.GetExtension(item.Target).Equals(".ico",StringComparison.OrdinalIgnoreCase)))WatchImage(item.Target);
        if(DesktopFileDrop.IsRecycleBin(item))id+=":v"+Interlocked.Read(ref recycleVersion);
        var uri=Cached(id,item,bitmap,null);
        if(uri is not null)return (uri,false);
        if(!completed.ContainsKey(id)&&cache.ContainsKey(id))return (null,true);
        return cache.TryGetValue(id,out uri)&&uri.Length!=0?(uri,false):(null,false);
    }
    private string? Cached(string id,DesktopItem item,bool bitmap,ApplicationIconSource? application)
    {
        if(cache.TryGetValue(id,out var icon)){ages[id]=Interlocked.Increment(ref age);return icon.Length==0?null:icon;}
        if(cache.Count>=IconSlots)EvictCompleted(0);
        if(cache.Count>=IconSlots||disposed)return null;
        if(cache.TryAdd(id,"")){
            ages[id]=Interlocked.Increment(ref age);
            if(!queue.TryAdd(new(item,id,bitmap,application))){cache.TryRemove(id,out _);ages.TryRemove(id,out _);}
        }
        return null;
    }
    private void EvictCompleted(long incoming)
    {
        foreach(var cold in ages.OrderBy(pair=>pair.Value))
        {
            if((incoming!=0||cache.Count<IconSlots)&&Interlocked.Read(ref bytes)+incoming<=IconMemory)break;
            if(!completed.TryRemove(cold.Key,out _)||!cache.TryRemove(cold.Key,out var prior))continue;
            Interlocked.Add(ref bytes,-prior.Length*2L);
            ages.TryRemove(cold.Key,out _);identities.TryRemove(cold.Key,out _);
        }
    }
    internal void InvalidateRecycleBin()
    {
        Interlocked.Increment(ref recycleVersion);
        string key=DesktopGridActions.ItemId(new DesktopItem{Target=ShellClipboardCommands.RecycleBinTarget});
        foreach(string id in cache.Keys.Where(id=>id.StartsWith(key+":v",StringComparison.Ordinal)||id.StartsWith("panel:"+key+":v",StringComparison.Ordinal)))
            if(cache.TryRemove(id,out var prior)){Interlocked.Add(ref bytes,-prior.Length*2L);ages.TryRemove(id,out _);completed.TryRemove(id,out _);identities.TryRemove(id,out _);}
    }
    private bool ScheduleIconRetry(IconRead request)
    {
        if(request.Retry ||
           (request.Application is { } app
               ? !app.Application || (app.Window==0 && string.IsNullOrEmpty(app.Umid) && !Path.IsPathFullyQualified(app.Path) &&
                   !Path.IsPathFullyQualified(app.Executable))
               : request.Bitmap || request.Item.IsVirtual || !Path.IsPathFullyQualified(request.Item.Target) ||
                 request.Item.Target.StartsWith(@"\\",StringComparison.Ordinal)))return false;
        lock(retryGate)
        {
            if(disposed||!cache.ContainsKey(request.Id))return false;
            retryIcons[request.Id]=request with{Retry=true};
            // Coalesce a file arriving or an app starting into one follow-up.
            retryTimer??=new Timer(_=>QueueIconRetries(),null,350,Timeout.Infinite);
            return true;
        }
    }

    private void QueueIconRetries()
    {
        lock(retryGate)
        {
            retryTimer?.Dispose();
            retryTimer=null;
            if(disposed){retryIcons.Clear();return;}
            foreach(var request in retryIcons.Values)
            {
                if(!cache.TryGetValue(request.Id,out var icon)||icon.Length!=0)continue;
                if(!queue.TryAdd(request)){
                    completed[request.Id]=0;
                    QueueNotification();
                }
            }
            retryIcons.Clear();
        }
    }

    // Only the extraction STA writes this content index. A collision can
    // cost a reuse, never an incorrect image. No entry keeps an evicted URI alive.
    internal sealed class SharedIcons
    {
        private readonly WeakReference<string>?[] slots=new WeakReference<string>?[IconSlots];
        internal string Share(string uri)
        {
            if(uri.Length<128)return uri;
            int length=uri.Length;
            int slot=HashCode.Combine(length,uri[length/3],uri[length/2],uri[length-31]) & (IconSlots-1);
            var entry=slots[slot];
            if(entry is null)slots[slot]=new WeakReference<string>(uri);
            else
            {
                if(entry.TryGetTarget(out var other)&&other==uri)return other;
                entry.SetTarget(uri);
            }
            return uri;
        }
    }

    private void Run()
    {
        var shared=new SharedIcons();
        int initialized=CoInitializeEx(IntPtr.Zero,2);
        try
        {
            if(initialized<0)return;
            foreach(var entry in queue.GetConsumingEnumerable())
            {
                if(disposed)break;
                try{Interlocked.Exchange(ref inspection,null)?.Invoke();}catch(Exception error)when(error is not OutOfMemoryException){ApplicationIconFailed?.Invoke("shortcut-inspection: "+error.GetType().Name);}
                if(entry.Id.Length==0)continue;
                bool retryScheduled=false;
                try
                {
                    string resolved = "";
                    bool customShortcut = false;
                    try
                    {
                        if (entry.Application is { Application: true } app)
                            resolved = ApplicationIconIdentity.Resolve(app.Path, app.Umid, out customShortcut);
                        else if (!entry.Item.IsVirtual && !entry.Item.IsFolder)
                            resolved = ApplicationIconIdentity.Resolve(entry.Item.Target);
                    }
                    catch (Exception e) when (e is not OutOfMemoryException) { }
                    if(cache.ContainsKey(entry.Id)){identities[entry.Id]=resolved;if(resolved.Length>0){if(entry.Application is null)Interlocked.Increment(ref identityVersion);if(!disposed)QueueNotification();}}
                    var icon=entry.Application is { } application?application.Read(message=>ApplicationIconFailed?.Invoke(message),customShortcut):Read(entry.Item,entry.Bitmap);
                    if(icon is null)retryScheduled=ScheduleIconRetry(entry);
                    else
                    {
                        long allocation=icon.Length*2L;
                        if(Interlocked.Read(ref bytes)+allocation>IconMemory)EvictCompleted(allocation);
                        if(Interlocked.Read(ref bytes)+allocation<=IconMemory&&cache.TryUpdate(entry.Id,shared.Share(icon),""))
                        {Interlocked.Add(ref bytes,allocation);if(!disposed)QueueNotification();}
                    }
                }
                catch(Exception ex) when(ex is not OutOfMemoryException){retryScheduled=ScheduleIconRetry(entry);}
                finally
                {
                    if(!retryScheduled&&cache.ContainsKey(entry.Id))completed[entry.Id]=0;
                    if(!disposed&&(!retryScheduled||entry.Application is not null))QueueNotification();
                }
            }
        }
        finally{if(initialized>=0)CoUninitialize();}
    }
    internal static string? Read(DesktopItem item,bool imageFile,bool resizeImage=false)
    {
        IntPtr pidl=IntPtr.Zero;
        try
        {
            var info=new FileInfoNative();uint flags=0x100; // SHGFI_ICON, large icon
            if(DesktopFileDrop.IsRecycleBin(item))
            {
                if(RecycleBinWatch.QueryFull() is bool full){
                    var stock=new StockInfo{Size=(uint)Marshal.SizeOf<StockInfo>()};
                    if(SHGetStockIconInfo(full?32u:31u,0x100,ref stock)>=0)info.Icon=stock.Icon;
                }
                if(info.Icon==IntPtr.Zero){Marshal.ThrowExceptionForHR(SHParseDisplayName(item.Target,IntPtr.Zero,out pidl,0,out _));SHGetFileInfoPidl(pidl,0,ref info,(uint)Marshal.SizeOf<FileInfoNative>(),flags|8);}
            }
            else if(item.IsVirtual)
            {
                Marshal.ThrowExceptionForHR(SHParseDisplayName(item.Target,IntPtr.Zero,out pidl,0,out _));
                SHGetFileInfoPidl(pidl,0,ref info,(uint)Marshal.SizeOf<FileInfoNative>(),flags|8);
            }
            else
            {
                if(!Path.IsPathFullyQualified(item.Target)||item.Target.StartsWith("\\\\",StringComparison.Ordinal))return null;
                if(new DriveInfo(Path.GetPathRoot(item.Target)!).DriveType!=DriveType.Fixed)return null;
                string extension=Path.GetExtension(item.Target).ToLowerInvariant();
                bool registeredType=!item.IsFolder&&!imageFile&&extension.Length is >1 and <=16&&
                    extension.Skip(1).All(char.IsLetterOrDigit)&&extension is not (".exe" or ".dll" or ".lnk" or ".url" or ".ico");
                FileAttributes attributes;
                try{attributes=File.GetAttributes(item.Target);}
                catch(Exception e)when(registeredType&&(e is IOException or UnauthorizedAccessException)){
                    return ReadTypeIcon(extension);
                }
                if((attributes&FileAttributes.ReparsePoint)!=0)return null;
                if(imageFile&&extension is ".png" or ".ico" or ".jpg" or ".jpeg" or ".bmp")
                {
                    using var stream=new FileStream(item.Target,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete);
                    if(stream.Length>2*1024*1024)return null;
                    var decoder=BitmapDecoder.Create(stream,BitmapCreateOptions.DelayCreation,BitmapCacheOption.None);
                    if(decoder.Frames.Count==0)return null;var frame=decoder.Frames[0];
                    // Generic panel icons retain their 256px input bound; shell images opt into bounded resizing.
                    int limit=resizeImage?2048:256;
                    if(frame.PixelWidth<1||frame.PixelWidth>limit||frame.PixelHeight<1||frame.PixelHeight>limit)return null;
                    if(resizeImage)return NativeMenuBitmap.EncodeIcon(frame);
                    System.Windows.Media.Imaging.BitmapSource image=frame;
                    var png=new PngBitmapEncoder();png.Frames.Add(BitmapFrame.Create(image));using var output=new MemoryStream();png.Save(output);
                    return output.Length<=65536?NativeMenuBitmap.PngUri(output):null;
                }
                if(!imageFile&&!item.IsFolder&&FileThumbnail(item.Target))
                {
                    try
                    {
                        const string explorer=@"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced";
                        if(Microsoft.Win32.Registry.GetValue(explorer,"IconsOnly",0) is not 1&&
                            ApplicationIconSource.ShellImage(item.Target,thumbnail:true) is { } thumbnail)return thumbnail;
                    }
                    catch(Exception error)when(error is not OutOfMemoryException){}
                }
                // Use the registered file icon when Shell has no thumbnail.
                try { if (ApplicationIconSource.ShellImage(item.Target) is { } icon) return icon; }
                catch (Exception error) when (error is not OutOfMemoryException) { }
                SHGetFileInfoPath(item.Target,0,ref info,(uint)Marshal.SizeOf<FileInfoNative>(),flags);
                if(info.Icon==IntPtr.Zero&&registeredType)return ReadTypeIcon(extension);
            }
            return EncodeFileIcon(info.Icon);
        }
        finally{if(pidl!=IntPtr.Zero)Marshal.FreeCoTaskMem(pidl);}
    }

    private static string? ReadTypeIcon(string extension)
    {
        var info=new FileInfoNative();
        const uint normalFile=0x80,iconWithFileAttributes=0x100|0x10;
        SHGetFileInfoPath("file"+extension,normalFile,ref info,(uint)Marshal.SizeOf<FileInfoNative>(),iconWithFileAttributes);
        return EncodeFileIcon(info.Icon);
    }
    private static string? EncodeFileIcon(IntPtr icon)
    {
        if(icon==IntPtr.Zero)return null;
        try
        {
            if(NativeMenuIcon.TryEncodeSmall(icon) is { } small)return small;
            var bitmap=Imaging.CreateBitmapSourceFromHIcon(icon,System.Windows.Int32Rect.Empty,BitmapSizeOptions.FromEmptyOptions());
            return NativeMenuBitmap.EncodeIcon(bitmap);
        }
        finally{DestroyIcon(icon);}
    }

    internal static bool TestTransientRead(string directory)
    {
        Directory.CreateDirectory(directory);
        // Extensionless files exercise the retry of the same cache key.
        var item=new DesktopItem{Target=Path.Combine(directory,"arrives-later")};
        using var service=new DesktopIcons(()=>{});
        string key=DesktopKey(item,false);
        if(service.Get(item) is not null)return false;
        if(!SpinWait.SpinUntil(()=>{
            lock(service.retryGate)return service.retryIcons.ContainsKey(key);
        },TimeSpan.FromSeconds(3)))return false;
        File.WriteAllText(item.Target,"Owned icon test file.");
        if(!SpinWait.SpinUntil(()=>service.Get(item) is not null,TimeSpan.FromSeconds(4)))return false;
        var missing=new DesktopItem{Target=Path.Combine(directory,"never-arrives")};
        service.Get(missing);
        string missingKey=DesktopKey(missing,false);
        if(!SpinWait.SpinUntil(()=>service.completed.ContainsKey(missingKey),TimeSpan.FromSeconds(4)))return false;
        lock(service.retryGate)return service.Get(missing) is null&&!service.retryIcons.ContainsKey(missingKey);
    }
    internal static bool TestMemoryEviction()
    {
        using var service=new DesktopIcons(()=>{});
        service.cache["old"]=new string('a',256);
        service.cache["recent"]=new string('b',256);
        service.ages["old"]=1;service.ages["recent"]=2;
        service.completed["old"]=0;service.completed["recent"]=0;
        service.bytes=IconMemory-64;
        service.EvictCompleted(256);
        return !service.cache.ContainsKey("old")&&service.cache.ContainsKey("recent")&&service.bytes+256<=IconMemory;
    }

    public void Dispose(){
        disposed=true;
        lock(retryGate){retryTimer?.Dispose();retryTimer=null;retryIcons.Clear();queue.CompleteAdding();}
        lock(imageGate){foreach(var watch in imageWatches.Values)watch.Dispose();imageWatches.Clear();}
        notifyTimer.Dispose();
    }
    [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)]private struct FileInfoNative{public IntPtr Icon;public int Index;public uint Attributes;[MarshalAs(UnmanagedType.ByValTStr,SizeConst=260)]public string Name;[MarshalAs(UnmanagedType.ByValTStr,SizeConst=80)]public string Type;}
    [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)]private struct StockInfo{public uint Size;public IntPtr Icon;public int SystemIndex,Index;[MarshalAs(UnmanagedType.ByValTStr,SizeConst=260)]public string Path;}
    [DllImport("shell32.dll",CharSet=CharSet.Unicode)]private static extern int SHGetStockIconInfo(uint id,uint flags,ref StockInfo info);
    [DllImport("ole32.dll")]private static extern int CoInitializeEx(IntPtr reserved,uint flags);
    [DllImport("ole32.dll")]private static extern void CoUninitialize();
    [DllImport("shell32.dll",CharSet=CharSet.Unicode)]private static extern int SHParseDisplayName(string name,IntPtr bind,out IntPtr pidl,uint mask,out uint attributes);
    [DllImport("shell32.dll",EntryPoint="SHGetFileInfoW",CharSet=CharSet.Unicode)]private static extern IntPtr SHGetFileInfoPath(string path,uint attributes,ref FileInfoNative info,uint size,uint flags);
    [DllImport("shell32.dll",EntryPoint="SHGetFileInfoW")]private static extern IntPtr SHGetFileInfoPidl(IntPtr pidl,uint attributes,ref FileInfoNative info,uint size,uint flags);
    [DllImport("user32.dll")]private static extern bool DestroyIcon(IntPtr icon);
}

public sealed class DesktopChanges
{
    private readonly object gate=new();
    private long version;
    private TaskCompletionSource signal=NewSignal();
    private static TaskCompletionSource NewSignal()=>new(TaskCreationOptions.RunContinuationsAsynchronously);
    public long Version{get{lock(gate)return version;}}
    public void Notify(){TaskCompletionSource prior;lock(gate){version++;prior=signal;signal=NewSignal();}prior.TrySetResult();}
    public async Task Wait(long after,CancellationToken cancellation){Task pending;lock(gate){if(version!=after)return;pending=signal.Task;}await pending.WaitAsync(TimeSpan.FromSeconds(10),cancellation).ConfigureAwait(false);}
}
