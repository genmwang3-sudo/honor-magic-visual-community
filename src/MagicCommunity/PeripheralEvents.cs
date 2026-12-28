using System.Runtime.InteropServices;
using System.Windows.Interop;

namespace MagicCommunity;

// Dispatcher-owned. Links and parent identifiers never leave this process.
// A ticket is unique even across immediate re-insertion at the same port.
internal sealed class PeripheralCycles(Func<long>? clock=null)
{
    private sealed class DiskCycle(string physical)
    {
        internal Recovery? Guard;
        internal string Physical=physical;
        internal bool Done=physical.Length!=0;
    }
    private readonly Dictionary<string,DiskCycle> disks=new(StringComparer.OrdinalIgnoreCase);
    // Only pre-sleep identities are candidates for a PnP replay. A removal
    // of an interface alone does not imply the USB parent went away.
    private sealed class Recovery
    {
        internal readonly Dictionary<string,string> Links=new(StringComparer.OrdinalIgnoreCase);
        internal readonly Dictionary<string,Task<bool>> Detached=new(StringComparer.OrdinalIgnoreCase);
        internal long Until;
    }
    private Recovery? recovery;
    private long Now=>clock?.Invoke()??Environment.TickCount64;
    internal bool Suspended {get;private set;}
    internal bool Comparing {get;private set;}
    private bool? online;
    private object? charging;

    internal void Reset(bool? ac)
    {
        Suspended=Comparing=false;
        recovery=null;
        online=ac;
        charging=null;
        disks.Clear();
    }
    internal void Suspend(bool seeded)
    {
        if(Suspended)return;
        Suspended=true;
        charging=null;
        recovery=seeded?new Recovery():null;
        if(recovery!=null){
            foreach(var (link,disk) in disks){
                recovery.Links[link]=disk.Physical;
                if(disk.Physical.Length!=0)recovery.Detached[disk.Physical]=Task.FromResult(false);
            }
        }
        disks.Clear();
    }
    internal object? Resume(bool? ac)
    {
        if(!Suspended)return null;
        Suspended=false;
        Comparing=recovery!=null;
        if(ac.HasValue)return Source(ac.Value);
        return null;
    }
    internal void EndComparison()
    {
        Comparing=false;
        // Retain only the old disk replay guard for late interface aliases.
        // Capture it at arrival, before asynchronous link-speed retries.
        if(recovery!=null)recovery.Until=Now+2000;
    }
    private Recovery? CurrentGuard()
    {
        if(!Comparing&&recovery!=null&&Now>=recovery.Until)recovery=null;
        return recovery;
    }
    internal object? Seed(string link,string key)
    {
        if(Comparing&&recovery!=null){
            // Preserve an actual arrival queued behind this snapshot. A new
            // parent found by enumeration alone needs the same live probe.
            if(disks.ContainsKey(link))return null;
            if(!recovery.Links.TryGetValue(link,out var previous)||
                !StringComparer.OrdinalIgnoreCase.Equals(key,previous))
                return Arrive(link);
        }
        disks[link]=new(key){Done=true};
        return null;
    }
    internal void Remove(string link,Func<string,Task<bool>>? detached=null)
    {
        disks.Remove(link,out var disk);
        var guard=CurrentGuard();
        if(guard==null||detached==null||disk==null&&!guard.Links.ContainsKey(link))return;
        var key=disk?.Physical;
        if(guard.Links.TryGetValue(link,out var previous)&&previous.Length!=0){
            guard.Links.Remove(link);
            if(string.IsNullOrEmpty(key))key=previous;
        }
        if(!string.IsNullOrEmpty(key)&&guard.Detached.ContainsKey(key)&&
            !disks.Values.Any(other=>StringComparer.OrdinalIgnoreCase.Equals(other.Physical,key)))
            guard.Detached[key]=detached(key);
    }
    internal IEnumerable<string> Links=>disks.Keys;
    internal object? Arrive(string link)
    {
        if(disks.ContainsKey(link))return null;
        return disks[link]=new(""){Guard=CurrentGuard()};
    }
    internal bool Pending(string link,object ticket)=>
        disks.TryGetValue(link,out var disk)&&ReferenceEquals(ticket,disk)&&!disk.Done;

    internal bool Finish(string link,object ticket,string key)
    {
        if(!Pending(link,ticket))return false;
        var disk=disks[link];
        disk.Done=true;
        disk.Guard=null;
        if(key.Length==0)return false;
        bool seen=disks.Values.Any(other=>StringComparer.OrdinalIgnoreCase.Equals(other.Physical,key));
        disk.Physical=key;
        return !seen;
    }
    internal object? Source(bool ac)
    {
        if(online==ac)return null;
        bool notify=online==false&&ac;
        online=ac;
        charging=notify?new object():null;
        return charging;
    }
    internal bool Pending(object ticket)=>ReferenceEquals(charging,ticket);
    private bool Finish(object ticket)
    {
        if(!Pending(ticket))return false;
        charging=null;
        return true;
    }
    // Complete the bounded read before emitting a single edge. There is no "waiting"
    // notification to update and no replay on unrelated projection changes.
    internal async Task Disk(string link,object ticket,bool silent,Task? seed,
        Func<string,Task<NativePeripheralProbe.DiskProbeResult>> read,Func<object,Task> send,Func<int,Task> wait)
    {
        try{
            if(seed!=null)await seed;
            for(int attempt=0;attempt<4;attempt++){
                if(!Pending(link,ticket))return;
                var result=await read(link);
                if(!Pending(link,ticket))return;
                var reading=result.Reading;
                if(reading.State==UsbProbeState.NotUsb){Finish(link,ticket,"");return;}
                if(reading.State==UsbProbeState.Retry&&attempt<3){
                    await wait(attempt switch{0=>250,1=>600,_=>1100});
                    continue;
                }
                var guard=disks[link].Guard;
                if(guard!=null){
                    if(guard.Detached.TryGetValue(result.PhysicalKey,out var detached))
                        silent|=!await detached;
                    else if(guard.Links.TryGetValue(link,out var old)&&old.Length==0)
                        silent=true; // old interface without a resolvable parent
                }
                if(Finish(link,ticket,result.PhysicalKey)&&!silent){
                    var detail=reading.State==UsbProbeState.Reading?"USB 链路速率 "+reading.Value+" "+reading.Unit:
                        reading.Text.Length>0?reading.Text:NativePeripheralRules.UnavailableText;
                    await send(new{type="peripheral-notice",title="外置盘已接入",text=detail,
                        peripheral="disk",reading=reading.Value,unit=reading.Unit});
                }
                return;
            }
        }catch(Exception e)when(e is not OutOfMemoryException){} // Never log a device path.
    }

    internal async Task Power(object ticket,Func<Task<BatterySample>> read,Func<bool?> connected,
        Func<object,Task> send,Func<int,Task> wait)
    {
        try{
            for(int attempt=0;attempt<3;attempt++){
                if(!Pending(ticket))return;
                var sample=await read();
                if(!Pending(ticket))return;
                if(attempt<2&&(!sample.AcOnline||(!sample.RateValid&&sample.Percent!=100))){
                    await wait(attempt==0?350:850);
                    continue;
                }
                if(!Finish(ticket))return;
                var live=connected();
                if(live==false)online=false;
                if(live==true){
                    var detail=NativePeripheralRules.Power(sample,out var watts);
                    await send(new{type="peripheral-notice",title=watts.Length>0?"正在充电":"已接通电源",text=detail,
                        peripheral="power",reading=watts,unit=watts.Length>0?"W":""});
                }
                return;
            }
        }catch(Exception e)when(e is not OutOfMemoryException){}
    }

}

internal sealed class PeripheralEvents : IDisposable
{
    private static readonly Guid PowerSource=new("5D3E9A59-E9D5-4B00-A6BD-FF34FF516548");
    private readonly PeripheralCycles cycles=new();
    private readonly HwndSource source;
    private readonly Func<object,Task> send;
    private nint disks,power;
    private int generation;
    private bool disposed;
    private Task? baseline;
    private bool seeded;
    private bool scanning,rescan;
    private int diskRevision;
    internal bool DiskRegistered=>disks!=0;
    internal bool PowerRegistered=>power!=0;
    private readonly HashSet<string> removedDuringSeed=new(StringComparer.OrdinalIgnoreCase);
    private PeripheralEvents(HwndSource window,Func<object,Task> publish){source=window;send=publish;}

    internal static PeripheralEvents? Attach(HwndSource? window,Func<object,Task> publish)
    {
        if(window is null||window.IsDisposed)return null;
        var watcher=new PeripheralEvents(window,publish);
        try{
            window.AddHook(watcher.Message);
            window.Disposed+=watcher.Closed;
            var filter=new Filter{Size=Marshal.SizeOf<Filter>(),Type=5,Class=NativePeripheralProbe.DiskInterface};
            watcher.disks=RegisterDeviceNotificationW(window.Handle,ref filter,0);
            var id=PowerSource;
            watcher.power=RegisterPowerSettingNotification(window.Handle,ref id,0);
            watcher.cycles.Reset(NativePeripheralProbe.Online());
            watcher.StartSeed();
            return watcher;
        }catch(Exception e)when(e is not OutOfMemoryException){watcher.Dispose();return null;}
    }

    private void Power(object? ticket)
    {
        if(ticket!=null)
            _=source.Dispatcher.InvokeAsync(()=>cycles.Power(ticket,()=>Task.Run(NativePeripheralProbe.ReadBattery),NativePeripheralProbe.Online,send,Task.Delay));
    }

    private void Disk(string link,object token)
    {
        var seed=baseline;
        bool silent=!seeded&&!cycles.Comparing;
        _=source.Dispatcher.InvokeAsync(()=>cycles.Disk(link,token,silent,seed,
            path=>Task.Run(()=>NativePeripheralProbe.ProbeDisk(path)),send,Task.Delay));
    }

    private void StartSeed()
    {
        // A raw HWND callback need not carry a WPF synchronization context.
        // Start each async operation on our dispatcher, serialize ticket checks there.
        var epoch=generation;
        baseline=source.Dispatcher.InvokeAsync(()=>Seed(epoch)).Task.Unwrap();
    }

    private async Task Seed(int current)
    {
        if(disposed||generation!=current)return;
        try{
            for(int attempt=0;attempt<3;++attempt){
                var snapshot=await Task.Run(NativePeripheralProbe.Baseline);
                if(disposed||generation!=current)return;
                if(snapshot!=null){
                    foreach(var (link,key) in snapshot)
                        if(!removedDuringSeed.Contains(link)&&cycles.Seed(link,key) is {} token)Disk(link,token);
                    seeded=true;
                    break;
                }
                await Task.Delay(200);
                if(disposed||generation!=current)return;
            }
        }catch(Exception e)when(e is not OutOfMemoryException){}
        finally{if(current==generation){cycles.EndComparison();baseline=null;removedDuringSeed.Clear();}}
    }

    // Hub and volume broadcasts do not carry a disk interface. Coalesce bursts
    // into one off-thread inventory, never query a volume or poll while idle.
    private void InventoryChanged()
    {
        rescan=true;
        if(scanning)return;
        scanning=true;
        _=source.Dispatcher.InvokeAsync(RefreshDisks);
    }

    private async Task RefreshDisks()
    {
        try{
            while(rescan&&!disposed&&!cycles.Suspended){
                if(baseline is {} pending)await pending;
                await Task.Delay(150);
                if(disposed||cycles.Suspended)return;
                if(baseline!=null)continue;
                rescan=false;
                if(!seeded){StartSeed();return;}
                int epoch=generation,revision=diskRevision;
                var snapshot=await Task.Run(NativePeripheralProbe.Baseline);
                if(disposed||cycles.Suspended)return;
                if(epoch!=generation)continue;
                // An interface callback overtook the query. Never resurrect
                // a removed ticket or discard an arrival using a stale snapshot.
                if(revision!=diskRevision){rescan=true;continue;}
                if(snapshot==null)continue;
                foreach(var link in cycles.Links.Where(link=>!snapshot.ContainsKey(link)).ToArray())
                    cycles.Remove(link,key=>Task.Run(()=>NativePeripheralProbe.Detached(key)));
                foreach(var (link,key) in snapshot)
                    if(key.Length!=0&&cycles.Arrive(link) is {} ticket)Disk(link,ticket);
            }
        }catch(Exception e)when(e is not OutOfMemoryException){}
        finally{scanning=false;}
    }

    private nint Message(nint hwnd,int msg,nint w,nint l,ref bool handled)
    {
        if(disposed)return 0;
        try{
            if(msg==0x218){
                if(w==4&&!cycles.Suspended){
                    ++generation;
                    rescan=false;
                    cycles.Suspend(seeded);
                    removedDuringSeed.Clear();
                    baseline=null;
                    seeded=false;
                }else if((w is 6 or 7 or 18)&&cycles.Suspended){
                    Power(cycles.Resume(NativePeripheralProbe.Online()));
                    StartSeed();
                }
                else if(!cycles.Suspended&&w==10&&NativePeripheralProbe.Online() is bool ac)
                    Power(cycles.Source(ac)); // PBT_APMPOWERSTATUSCHANGE
                else if(!cycles.Suspended&&power!=0&&w==0x8013&&l!=0&&Marshal.PtrToStructure<Guid>(l)==PowerSource&&Marshal.ReadInt32(l,16)==4){
                    int value=Marshal.ReadInt32(l,20);
                    // Ignore a stale battery echo when AC is still connected.
                    // An AC event retains the existing bounded settling reads.
                    if(value==0||(value==1&&NativePeripheralProbe.Online()==false))
                        Power(cycles.Source(value==0));
                }
            }
            if(msg!=0x219||cycles.Suspended)return 0;
            if(w==7){InventoryChanged();return 0;} // DBT_DEVNODES_CHANGED
            if(w is not (0x8000 or 0x8004)||l==0)return 0;
            int size=Marshal.ReadInt32(l);
            if(size is <12 or >65536)return 0;
            if(Marshal.ReadInt32(l,4)==2){InventoryChanged();return 0;} // DBT_DEVTYP_VOLUME
            if(disks==0||size<30||Marshal.ReadInt32(l,4)!=5||Marshal.PtrToStructure<Guid>(l+12)!=NativePeripheralProbe.DiskInterface)return 0;
            string link=Marshal.PtrToStringUni(l+28,(size-28)/2)??"";
            int end=link.IndexOf('\0');
            if(end<=0)return 0;
            link=link[..end];
            ++diskRevision;
            if(w==0x8004){
                cycles.Remove(link,key=>Task.Run(()=>NativePeripheralProbe.Detached(key)));
                if(baseline is {IsCompleted:false})removedDuringSeed.Add(link);
            }else if(!seeded&&baseline==null){
                // A failed enumeration is not proof of an empty system.
                StartSeed();
            }else if(cycles.Arrive(link) is {} token){
                Disk(link,token);
            }
        }catch(Exception e)when(e is not OutOfMemoryException){}
        return 0;
    }

    private void Closed(object? sender,EventArgs args)=>Dispose();
    public void Dispose()
    {
        if(disposed)return;
        disposed=true;
        ++generation;
        cycles.Reset(null);
        source.Disposed-=Closed;
        if(!source.IsDisposed)source.RemoveHook(Message);
        if(disks!=0)UnregisterDeviceNotification(disks);
        if(power!=0)UnregisterPowerSettingNotification(power);
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct Filter { public int Size,Type,Reserved; public Guid Class; public ushort Name; }
    [DllImport("user32.dll",ExactSpelling=true)]private static extern nint RegisterDeviceNotificationW(nint hwnd,ref Filter filter,uint flags);
    [DllImport("user32.dll")]private static extern bool UnregisterDeviceNotification(nint token);
    [DllImport("user32.dll")]private static extern nint RegisterPowerSettingNotification(nint hwnd,ref Guid id,uint flags);
    [DllImport("user32.dll")]private static extern bool UnregisterPowerSettingNotification(nint token);
}
