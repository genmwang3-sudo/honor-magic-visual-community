using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace MagicCommunity;
// Resource polling is demanded only by visible status/storage cards. One shared
// background loop, two-second cadence, no provider for a desktop without them.
internal sealed partial class CompositionCardData : IDisposable
{
    private readonly Action<object> emit;
    private CancellationTokenSource? running;
    private readonly object gate=new();
    private volatile bool status,storage,disposed;
    private ulong oldIdle,oldKernel,oldUser;
    private IntPtr query,counter;
    private readonly Func<JsonElement>? readSystemSample;
    private readonly Func<bool> isFullscreen;
    public CompositionCardData(Action<object> emit, Func<JsonElement>? readSystemSample=null)
    {
        this.emit=emit;this.readSystemSample=readSystemSample;isFullscreen=PureNaturalNative.IsFullscreenBusy;
    }
    // Linked isolated tests exercise the same demand loop without hardware,
    // WMI publishers or driver calls. Production always uses the constructor above.
    internal CompositionCardData(Action<object> emit, Func<JsonElement>? readSystemSample,
        Func<TemperatureReading> cpu, Func<double?> gpu, Func<long> clock, Func<bool>? isFullscreen=null) : this(emit, readSystemSample)
    { cpuSensor=new(cpu,clock);gpuSensor=new(gpu,clock);if(isFullscreen is not null)this.isFullscreen=isFullscreen; }
    private static double? Percentage(JsonElement value,string key) =>
        value.ValueKind==JsonValueKind.Object && value.TryGetProperty(key,out var item) &&
        item.ValueKind==JsonValueKind.Number && item.TryGetDouble(out var n) && double.IsFinite(n) && n is >=0 and <=100 ? n : null;
    internal static (double? Cpu,double? Gpu) BarUsage(JsonElement sample)
    {
        double? cpu=Percentage(sample,"cpuPercent");
        if(sample.ValueKind==JsonValueKind.Object && sample.TryGetProperty("metrics",out var metrics) &&
           metrics.ValueKind==JsonValueKind.Object && metrics.TryGetProperty("gpu",out var gpu) && gpu.ValueKind==JsonValueKind.Object &&
           gpu.TryGetProperty("available",out var available) && available.ValueKind==JsonValueKind.True)
            return (cpu,Percentage(gpu,"percent"));
        return (cpu,null);
    }
    public void Demand(IEnumerable<string> types)
    {
        var requested=types.ToHashSet(StringComparer.Ordinal);
        lock(gate){status=requested.Contains("system.status");storage=requested.Contains("system.storage")||requested.Contains("system.memory-clean");
            if(!status&&!storage){running?.Cancel();return;}
            if(running is null&&!disposed)Start();}
    }
    private void Start(){var owner=new CancellationTokenSource();running=owner;_=Run(owner);}
    private async Task Run(CancellationTokenSource owner)
    {
        var token=owner.Token;
        try{
            using var timer=new PeriodicTimer(TimeSpan.FromSeconds(2));
            do{
                if(isFullscreen()){CloseGpu();continue;}
                try{var value=await Task.Run(Sample,token);if(!token.IsCancellationRequested)emit(value);}
                catch(OperationCanceledException){throw;}
                catch(Exception error)when(error is not OutOfMemoryException){if(!token.IsCancellationRequested)emit(new{available=false});}
            }while(await timer.WaitForNextTickAsync(token));
        }catch(OperationCanceledException){}
        finally{CloseGpu();ClearTemperatures();lock(gate){running=null;owner.Dispose();if(!disposed&&(status||storage))Start();}}
    }
    private object Sample()
    {
        double? cpu=null,gpu=null;object? memory=null,disks=null;
        double? cpuTemperature=null,gpuTemperature=null;
        TemperatureReading cpuReading=new(null,"","");
        if(status){
            var shared=BarUsage(readSystemSample?.Invoke()??default);
            if(GetSystemTimes(out ulong idle,out ulong kernel,out ulong user)){
                ulong total=kernel+user,prior=oldKernel+oldUser;
                if(prior>0&&total>prior&&idle>=oldIdle)cpu=100d*(total-prior-Math.Min(total-prior,idle-oldIdle))/(total-prior);
                oldIdle=idle;oldKernel=kernel;oldUser=user;
            }
            cpu=shared.Cpu??cpu;
            if(shared.Gpu is double usage){gpu=usage;CloseGpu();}
            else try {gpu=Gpu();} catch(Exception error) when(error is not OutOfMemoryException) {CloseGpu();}
            bool? signedIn = null;
            bool HonorVisible() => signedIn ??= HonorPcManager.ServicesVisible;
            cpuReading = cpuSensor.VisibleReading(HonorVisible);
            cpuTemperature = cpuReading.Value;
            gpuTemperature = gpuSensor.VisibleReading(HonorVisible).Value;
        }
        else { CloseGpu(); ClearTemperatures(); }
        if(storage){
            var m=new Memory{Length=(uint)Marshal.SizeOf<Memory>()};if(GlobalMemoryStatusEx(ref m))memory=new{total=m.TotalPhysical,free=m.AvailablePhysical};
            try{disks=DriveInfo.GetDrives().Where(d=>d.DriveType==DriveType.Fixed&&d.IsReady).Select(d=>new{mount=d.Name,total=d.TotalSize,free=d.AvailableFreeSpace}).ToArray();}catch(IOException){}
        }
        return new{at=DateTimeOffset.Now,cpu,gpu,cpuTemperature,gpuTemperature,
            cpuTemperatureSource=cpuReading.Source,cpuTemperatureStatus=cpuReading.Status,memory,disks};
    }
    private double? Gpu()
    {
        if(query==IntPtr.Zero){
            if(PdhOpenQuery(null,0,out query)!=0){query=IntPtr.Zero;return null;}
            if(PdhAddEnglishCounter(query,@"\GPU Engine(*)\Utilization Percentage",0,out counter)!=0){CloseGpu();return null;}
            PdhCollectQueryData(query);return null;
        }
        if(PdhCollectQueryData(query)!=0)return null;
        var sums=new Dictionary<string,double>(StringComparer.Ordinal);
        ReadCounterValues(counter,(name,value) =>
        {
            int luid=name.IndexOf("luid_",StringComparison.Ordinal);
            string key=luid>=0?name[luid..]:name;
            sums[key]=sums.GetValueOrDefault(key)+Math.Max(0,value);
        });
        return sums.Count>0?Math.Clamp(sums.Values.Max(),0,100):null;
    }
    private static void ReadCounterValues(IntPtr source,Action<string,double> accept)
    {
        uint bytes=0,count=0;const uint format=0x200|0x8000;
        uint result=PdhGetFormattedCounterArray(source,format,ref bytes,out count,IntPtr.Zero);
        if(result!=0x800007d2||bytes is 0 or >1048576||count>65536)return;
        int capacity=(int)bytes;
        IntPtr buffer=Marshal.AllocHGlobal(capacity);
        try{
            if(PdhGetFormattedCounterArray(source,format,ref bytes,out count,buffer)!=0)return;
            int step=Marshal.SizeOf<CounterValue>();
            if(count>capacity/step)return;
            for(int i=0;i<count;i++){
                var row=Marshal.PtrToStructure<CounterValue>(buffer+i*step);
                if(row.Status is 0 or 1 && double.IsFinite(row.Value))
                    accept(Marshal.PtrToStringUni(row.Name)??"",row.Value);
            }
        }finally{Marshal.FreeHGlobal(buffer);}
    }
    private void CloseGpu(){if(query!=IntPtr.Zero)PdhCloseQuery(query);query=counter=IntPtr.Zero;}
    public void Dispose(){lock(gate){if(disposed)return;disposed=true;running?.Cancel();}}
    [StructLayout(LayoutKind.Sequential)]private struct Memory{public uint Length,Load;public ulong TotalPhysical,AvailablePhysical,TotalPageFile,AvailablePageFile,TotalVirtual,AvailableVirtual,AvailableExtendedVirtual;}
    [StructLayout(LayoutKind.Sequential)]private struct CounterValue{public IntPtr Name;public uint Status;public double Value;}
    [DllImport("kernel32.dll")]private static extern bool GetSystemTimes(out ulong idle,out ulong kernel,out ulong user);
    [DllImport("kernel32.dll")]private static extern bool GlobalMemoryStatusEx(ref Memory value);
    [DllImport("pdh.dll",EntryPoint="PdhOpenQueryW",CharSet=CharSet.Unicode)]private static extern uint PdhOpenQuery(string? source,IntPtr data,out IntPtr query);
    [DllImport("pdh.dll",EntryPoint="PdhAddEnglishCounterW",CharSet=CharSet.Unicode)]private static extern uint PdhAddEnglishCounter(IntPtr query,string path,IntPtr data,out IntPtr counter);
    [DllImport("pdh.dll")]private static extern uint PdhCollectQueryData(IntPtr query);
    [DllImport("pdh.dll",EntryPoint="PdhGetFormattedCounterArrayW")]private static extern uint PdhGetFormattedCounterArray(IntPtr counter,uint format,ref uint bytes,out uint count,IntPtr values);
    [DllImport("pdh.dll")]private static extern uint PdhCloseQuery(IntPtr query);
}
