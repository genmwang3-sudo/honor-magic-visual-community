using System.Collections;
using System.Runtime.InteropServices;
using Microsoft.CSharp.RuntimeBinder;

namespace MagicCommunity;

internal sealed partial class CompositionCardData
{
    private const long TemperatureIntervalMs = 10_000;
    private const long TemperatureRetryMs = 60_000;
    private const long TemperatureMaxAgeMs = 30_000;
    private readonly TemperatureSensor cpuSensor = new(() => ReadTemperature(HonorPerformance.Local,
        HonorPerformance.Cpu, () => ReadCpuTemperature()));
    private readonly TemperatureSensor gpuSensor = new(() => ReadTemperature(HonorPerformance.Local,
        HonorPerformance.Gpu, () => new(ReadGpuTemperature(), "", "")));

    internal static TemperatureReading ReadTemperature(HonorPerformance host, uint sensor, Func<TemperatureReading> fallback)
        => host.Temperature(sensor) is double degrees ? new(degrees, HonorPerformance.Source, "ready") : fallback();

    // A slow WMI publisher or unavailable display driver must not block a usage packet.
    // Each sensor has at most one outstanding read, even across hide/show.
    internal sealed class TemperatureSensor
    {
        private readonly Func<TemperatureReading> read;
        private readonly Func<long> clock;
        private Task<(TemperatureReading Reading,long Sampled)>? pending;
        private long next, sampled, epoch, pendingEpoch;
        private TemperatureReading value = new(null, "", "pending");
        internal TemperatureSensor(Func<double?> read, Func<long>? clock = null) :
            this(() => new TemperatureReading(read(), "", "unavailable"), clock) { }
        internal TemperatureSensor(Func<TemperatureReading> read, Func<long>? clock = null)
        { this.read = read; this.clock = clock ?? (() => Environment.TickCount64); }
        internal double? Latest() => LatestReading().Value;
        internal TemperatureReading LatestReading()
        {
            long now=clock();
            if (pending is { IsCompleted: true })
            {
                var result=pending.GetAwaiter().GetResult();
                pending=null;
                if(pendingEpoch==epoch) {
                    value=result.Reading;sampled=result.Sampled;
                    next=now+(value.Value.HasValue?TemperatureIntervalMs:TemperatureRetryMs);
                }
            }
            if (pending is null && now>=next) {
                pendingEpoch=epoch;
                pending=Task.Run(() => {
                    TemperatureReading reading;
                    try { reading=read(); }
                    catch (Exception error) when (error is not OutOfMemoryException) { reading=new(null,"","unreadable"); }
                    return (reading,clock());
                });
            }
            if(value.Value.HasValue&&now-sampled>=TemperatureMaxAgeMs)
                return new(null,value.Source,"stale");
            return value;
        }
        internal TemperatureReading VisibleReading(Func<bool> visible)
        {
            var reading = LatestReading();
            if (reading.Source != HonorPerformance.Source || visible()) return reading;
            Reset(); // A previous login must not keep a vendor reading on screen.
            return value;
        }
        internal void Reset() { ++epoch;value=new(null,"","pending");next=0; }
    }

    private void ClearTemperatures() { cpuSensor.Reset(); gpuSensor.Reset(); }

    internal static TemperatureReading ReadCpuTemperature(Func<double?>? windows = null,
        Func<double?>? libre = null, Func<TemperatureReading>? aida = null)
    {
        if ((windows ?? ReadWindowsCpuThermalZone)() is double zone)
            return new(zone,"Windows CPU thermal zone","ready");
        // The cheap local export avoids a WMI round trip when already enabled.
        var shared=(aida ?? new Aida64CpuTemperature().Read)();
        if(shared.Value.HasValue)return shared;
        if ((libre ?? ReadPublishedCpuSensor)() is double package)
            return new(package,"LibreHardwareMonitor","ready");
        return shared.Status=="not-shared" ? new(null,"","unavailable") : shared;
    }

    private static double? ReadWindowsCpuThermalZone()
    {
        if (PdhOpenQuery(null, 0, out IntPtr temperatures) != 0) return null;
        double? highest = null;
        try
        {
            if (PdhAddEnglishCounter(temperatures, @"\Thermal Zone Information(*)\Temperature", 0, out IntPtr source) != 0 ||
                PdhCollectQueryData(temperatures) != 0) return null;

            // The performance counter reports kelvin. Most firmware exposes
            // generic ACPI zones, so only CPU-labelled zones qualify here.
            ReadCounterValues(source, (name, kelvin) =>
            {
                if (IsCpuZone(name)) TakeTemperature(ref highest, kelvin - 273.15);
            });
        }
        finally { PdhCloseQuery(temperatures); }
        return highest;
    }

    internal static bool IsCpuZone(string name)
    {
        var zone = name[(name.LastIndexOf('.') + 1)..].Trim().ToUpperInvariant();
        return zone is "CPU" or "CPUZ" or "CPUT" or "TCPU" or "PROCESSOR" ||
            zone.Length == 4 && zone.StartsWith("CPU", StringComparison.Ordinal) && char.IsAsciiDigit(zone[3]);
    }

    private static double? ReadPublishedCpuSensor()
    {
        // Use an existing LibreHardwareMonitor WMI publisher if it is present.
        // The card never starts that program or installs a hardware driver.
        object? locator = null, service = null, sensors = null;
        try
        {
            var type = Type.GetTypeFromProgID("WbemScripting.SWbemLocator");
            if (type is null || (locator = Activator.CreateInstance(type)) is null) return null;
            service = ((dynamic)locator).ConnectServer(".", @"root\LibreHardwareMonitor");
            sensors = ((dynamic)service!).ExecQuery(
                "SELECT Identifier, Name, Value FROM Sensor WHERE SensorType = 'Temperature'", "WQL", 0x30);
            double? highest = null;
            foreach (object sensor in (IEnumerable)sensors!)
            {
                try
                {
                    dynamic row = sensor;
                    string id = row.Identifier as string ?? "";
                    string name = row.Name as string ?? "";
                    if (IsCpuPackageSensor(id, name) && row.Value is float reading)
                        TakeTemperature(ref highest, reading);
                }
                finally { ReleaseCom(sensor); }
            }
            return highest;
        }
        catch (Exception error) when (error is COMException or InvalidCastException or RuntimeBinderException or UnauthorizedAccessException)
        {
            return null;
        }
        finally
        {
            ReleaseCom(sensors);
            ReleaseCom(service);
            ReleaseCom(locator);
        }
    }

    internal static bool IsCpuPackageSensor(string id, string name)
    {
        if (id.StartsWith("/intelcpu/", StringComparison.OrdinalIgnoreCase))
            return name.Equals("CPU Package", StringComparison.OrdinalIgnoreCase);
        return id.StartsWith("/amdcpu/", StringComparison.OrdinalIgnoreCase) &&
            (name.Equals("Core (Tctl/Tdie)", StringComparison.OrdinalIgnoreCase) ||
             name.Equals("Core (Tdie)", StringComparison.OrdinalIgnoreCase) ||
             name.Equals("CPU Package", StringComparison.OrdinalIgnoreCase));
    }

    private static void ReleaseCom(object? value)
    {
        if (value is not null && Marshal.IsComObject(value)) Marshal.ReleaseComObject(value);
    }

    internal static double? ReadGpuTemperature()
    {
        const int capacity = 64;
        const uint adapterPerformanceData = 62; // KMTQAITYPE_ADAPTERPERFDATA
        int stride = Marshal.SizeOf<GraphicsAdapter>();
        var list = new GraphicsAdapters { Count = capacity, Rows = Marshal.AllocHGlobal(capacity * stride) };
        try
        {
            if (D3DKMTEnumAdapters2(ref list) != 0) return null;
            int count = (int)Math.Min(list.Count, capacity);
            double? highest = null;
            try
            {
                int size = Marshal.SizeOf<GraphicsPerformance>();
                IntPtr data = Marshal.AllocHGlobal(size);
                try
                {
                    for (int i = 0; i < count; i++)
                    {
                        var adapter = Marshal.PtrToStructure<GraphicsAdapter>(list.Rows + i * stride);
                        if (adapter.Handle == 0) continue;
                        Marshal.StructureToPtr(default(GraphicsPerformance), data, false);
                        var query = new GraphicsQuery { Handle = adapter.Handle, Type = adapterPerformanceData, Data = data, Bytes = (uint)size };
                        if (D3DKMTQueryAdapterInfo(ref query) == 0)
                            TakeTemperature(ref highest, Marshal.PtrToStructure<GraphicsPerformance>(data).Temperature / 10d);
                    }
                }
                finally { Marshal.FreeHGlobal(data); }
            }
            finally
            {
                for (int i = 0; i < count; i++)
                {
                    uint handle = Marshal.PtrToStructure<GraphicsAdapter>(list.Rows + i * stride).Handle;
                    if (handle != 0) D3DKMTCloseAdapter(ref handle);
                }
            }
            return highest;
        }
        catch (EntryPointNotFoundException) { return null; }
        finally { Marshal.FreeHGlobal(list.Rows); }
    }

    private static void TakeTemperature(ref double? highest, double reading)
    {
        if (double.IsFinite(reading) && reading is > 0 and <= 150 && (highest is null || reading > highest.Value))
            highest = reading;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct GraphicsAdapters { public uint Count; public IntPtr Rows; }
    [StructLayout(LayoutKind.Sequential)]
    private struct GraphicsAdapter { public uint Handle, LuidLow; public int LuidHigh; public uint Sources, PreciseRegions; }
    [StructLayout(LayoutKind.Sequential)]
    private struct GraphicsQuery { public uint Handle, Type; public IntPtr Data; public uint Bytes; }
    [StructLayout(LayoutKind.Sequential)]
    private struct GraphicsPerformance
    {
        public uint PhysicalAdapterIndex;
        public ulong MemoryFrequency, MaxMemoryFrequency, MaxOverclockFrequency, MemoryBandwidth, PcieBandwidth;
        public uint FanRpm, Power, Temperature;
        public byte PowerStateOverride;
    }
    [DllImport("gdi32.dll")] private static extern int D3DKMTEnumAdapters2(ref GraphicsAdapters adapters);
    [DllImport("gdi32.dll")] private static extern int D3DKMTQueryAdapterInfo(ref GraphicsQuery query);
    [DllImport("gdi32.dll")] private static extern int D3DKMTCloseAdapter(ref uint handle);
}
