using System.IO;
using System.Windows.Threading;
using System.Windows.Interop;
using System.Runtime.InteropServices;

namespace MagicCommunity;

// Desktop/Start-menu subscriptions and at most 64 exact executable/path-segment
// watches share one event-triggered debounce. No scanning timer or recursive
// installation watch. Watcher errors request a guarded refresh.
internal sealed class DesktopDirectoryWatch : IDisposable
{
    private readonly List<FileSystemWatcher> watches=[];
    private readonly Dictionary<string,FileSystemWatcher> expanded=new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string,FileSystemWatcher> targets=new(StringComparer.OrdinalIgnoreCase);
    private readonly Dispatcher dispatcher=Dispatcher.CurrentDispatcher;
    private readonly DispatcherTimer debounce;
    private readonly Action notify;
    private readonly Action? applicationsChanged;
    private HwndSource? shellWindow;private uint shellRegistration;
    private int applicationQueued;
    private int queued;
    private volatile bool disposed;
    public DesktopDirectoryWatch(Action notify,Action<string>? unavailable=null,Action? applicationsChanged=null)
    {
        this.notify=notify;
        this.applicationsChanged=applicationsChanged;
        debounce=new(DispatcherPriority.Background,dispatcher){Interval=TimeSpan.FromMilliseconds(200)};
        debounce.Tick+=Tick;
        var roots=ManagedDesktopFiles.DesktopRoots().Select(path=>(Path:path,Recursive:false)).Concat(new[]{Environment.SpecialFolder.Programs,Environment.SpecialFolder.CommonPrograms}.Select(folder=>(Path:Environment.GetFolderPath(folder),Recursive:true)));
        foreach(var root in roots.DistinctBy(row=>row.Path,StringComparer.OrdinalIgnoreCase)){
            string path=root.Path;
            if(!Directory.Exists(path))continue;
            FileSystemWatcher? watch=null;
            try{
                watch=new(path){IncludeSubdirectories=root.Recursive,NotifyFilter=NotifyFilters.FileName|NotifyFilters.DirectoryName|NotifyFilters.Attributes|NotifyFilters.LastWrite};
                watch.Created+=Changed;watch.Deleted+=Changed;watch.Renamed+=Renamed;watch.Changed+=Changed;watch.Error+=Error;watch.EnableRaisingEvents=true;watches.Add(watch);
            }catch(Exception error)when(error is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException){watch?.Dispose();unavailable?.Invoke(error.GetType().Name);}
        }
        try{
            shellWindow=new(new HwndSourceParameters("Magic software change events"){ParentWindow=new IntPtr(-3)});
            shellWindow.AddHook(ShellChanged);var entry=new ChangeEntry();
            shellRegistration=SHChangeNotifyRegister(shellWindow.Handle,0x8002,0x08000000,0x8000+138,1,ref entry);
            if(shellRegistration==0){shellWindow.Dispose();shellWindow=null;unavailable?.Invoke("Shell association notifications unavailable");}
        }catch(Exception error)when(error is System.ComponentModel.Win32Exception or UnauthorizedAccessException){shellWindow?.Dispose();shellWindow=null;unavailable?.Invoke(error.GetType().Name);}
    }
    private static bool ApplicationEvent(object sender,string path)=>sender is FileSystemWatcher {IncludeSubdirectories:true}||Path.GetExtension(path).ToLowerInvariant() is ".lnk" or ".url" or ".exe";
    internal void SetShortcutTargets(IEnumerable<DesktopShortcutInfo> entries){
        if(disposed)return;
        var desired=entries.Where(e=>e.WatchDirectory.Length>0&&e.WatchName.Length>0).DistinctBy(e=>Path.Combine(e.WatchDirectory,e.WatchName),StringComparer.OrdinalIgnoreCase).Take(64).ToDictionary(e=>Path.Combine(e.WatchDirectory,e.WatchName),StringComparer.OrdinalIgnoreCase);
        foreach(string old in targets.Keys.Where(k=>!desired.ContainsKey(k)).ToArray()){targets[old].Dispose();targets.Remove(old);}
        foreach(var pair in desired){
            if(targets.TryGetValue(pair.Key,out var current)&&Directory.Exists(current.Path))continue;
            if(current is not null){current.Dispose();targets.Remove(pair.Key);}
            FileSystemWatcher? watch=null;
            try{watch=new(pair.Value.WatchDirectory,pair.Value.WatchName){NotifyFilter=NotifyFilters.FileName|NotifyFilters.DirectoryName|NotifyFilters.Attributes};watch.Created+=TargetChanged;watch.Deleted+=TargetChanged;watch.Renamed+=TargetRenamed;watch.Error+=Error;watch.EnableRaisingEvents=true;targets.Add(pair.Key,watch);}
            catch(Exception error)when(error is IOException or UnauthorizedAccessException or ArgumentException){watch?.Dispose();}
        }
    }
    internal void SetExpandedDirectories(IEnumerable<string> directories)
    {
        if(disposed)return;
        var desired=directories.Distinct(StringComparer.OrdinalIgnoreCase).Take(64).ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach(var old in expanded.Keys.Where(path=>!desired.Contains(path)||!Directory.Exists(path)).ToArray()){expanded[old].Dispose();expanded.Remove(old);}
        foreach(var path in desired.Where(path=>!expanded.ContainsKey(path)))
        {
            FileSystemWatcher? watch=null;
            try{watch=new(path){IncludeSubdirectories=false,NotifyFilter=NotifyFilters.FileName|NotifyFilters.DirectoryName|NotifyFilters.Attributes};watch.Created+=TargetChanged;watch.Deleted+=TargetChanged;watch.Renamed+=TargetRenamed;watch.Changed+=TargetChanged;watch.Error+=ExpandedError;watch.EnableRaisingEvents=true;expanded.Add(path,watch);}
            catch(Exception error)when(error is IOException or UnauthorizedAccessException or ArgumentException){watch?.Dispose();}
        }
    }
    private void ExpandedError(object sender,ErrorEventArgs args){try{dispatcher.BeginInvoke(new Action(()=>{if(sender is FileSystemWatcher watch&&expanded.TryGetValue(watch.Path,out var current)&&ReferenceEquals(current,watch)){expanded.Remove(watch.Path);watch.Dispose();}Queue();}));}catch(InvalidOperationException)when(dispatcher.HasShutdownStarted){}}
    private void TargetChanged(object sender,FileSystemEventArgs args)=>Queue(true);
    private void TargetRenamed(object sender,RenamedEventArgs args)=>Queue(true);
    private void Changed(object sender,FileSystemEventArgs args){if(args.ChangeType==WatcherChangeTypes.Changed&&!ApplicationEvent(sender,args.FullPath))return;Queue(ApplicationEvent(sender,args.FullPath));}
    private void Renamed(object sender,RenamedEventArgs args)=>Queue(ApplicationEvent(sender,args.FullPath)||ApplicationEvent(sender,args.OldFullPath));
    private void Error(object sender,ErrorEventArgs args)=>Queue(true);
    private IntPtr ShellChanged(IntPtr h,int message,IntPtr w,IntPtr l,ref bool handled){
        if(message!=0x8000+138)return IntPtr.Zero;
        var locked=SHChangeNotification_Lock(w,unchecked((uint)l.ToInt64()),out _,out uint events);
        if(locked!=IntPtr.Zero){try{if((events&0x08000000)!=0)Queue(true);}finally{SHChangeNotification_Unlock(locked);}}
        handled=true;return IntPtr.Zero;
    }
    private void Queue(bool application=false)
    {
        if(application)Interlocked.Exchange(ref applicationQueued,1);
        if(disposed||dispatcher.HasShutdownStarted||Interlocked.Exchange(ref queued,1)!=0)return;
        try{dispatcher.BeginInvoke(DispatcherPriority.Background,new Action(()=>{
            Interlocked.Exchange(ref queued,0);if(disposed)return;debounce.Stop();debounce.Start();
        }));}catch(InvalidOperationException)when(dispatcher.HasShutdownStarted){}
    }
    private void Tick(object? sender,EventArgs args){debounce.Stop();if(!disposed){if(Interlocked.Exchange(ref applicationQueued,0)!=0)applicationsChanged?.Invoke();notify();}}
    public void Dispose()
    {
        if(disposed)return;disposed=true;debounce.Stop();debounce.Tick-=Tick;
        if(shellRegistration!=0)SHChangeNotifyDeregister(shellRegistration);shellRegistration=0;shellWindow?.Dispose();shellWindow=null;
        foreach(var watch in watches){watch.EnableRaisingEvents=false;watch.Created-=Changed;watch.Deleted-=Changed;watch.Renamed-=Renamed;watch.Changed-=Changed;watch.Error-=Error;watch.Dispose();}watches.Clear();
        foreach(var watch in targets.Values)watch.Dispose();targets.Clear();
        foreach(var watch in expanded.Values)watch.Dispose();expanded.Clear();
    }
    [StructLayout(LayoutKind.Sequential)]private struct ChangeEntry{public IntPtr Pidl;public int Recursive;}
    [DllImport("shell32.dll")]private static extern uint SHChangeNotifyRegister(IntPtr hwnd,int sources,int events,uint message,int count,ref ChangeEntry entry);
    [DllImport("shell32.dll")]private static extern bool SHChangeNotifyDeregister(uint cookie);
    [DllImport("shell32.dll")]private static extern IntPtr SHChangeNotification_Lock(IntPtr change,uint process,out IntPtr pidls,out uint events);
    [DllImport("shell32.dll")]private static extern bool SHChangeNotification_Unlock(IntPtr locked);
}
