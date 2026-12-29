using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;
using System.Runtime.InteropServices;

namespace MagicCommunity;

// Shared by all visible battery cards. No handles, subscriptions or timer while idle.
internal sealed class CardBattery : IDisposable
{
    internal sealed record View(bool available=false, int? percent=null, bool ac=false,
        string state="unknown", string trend="flat", int? rateMilliwatts=null, int? etaMinutes=null,
        string mode="unknown", double? healthPercent=null, int? cycles=null, long at=0);

    internal readonly record struct Sample(byte Ac, byte Flags, byte Percent, uint Seconds,
        string Mode, long? Capacity=null, long? Full=null, int? Rate=null, double? Health=null, int? Cycles=null);

    internal sealed class Trend
    {
        private readonly Queue<(long Tick, int Percent)> history = new();
        private long? lastCapacity;
        private long lastTick;

        internal View Update(Sample? reading, long tick, long now)
        {
            if (reading is not {} s || (s.Flags != 255 && (s.Flags & 128) != 0))
            {
                history.Clear();
                lastCapacity = null;
                return new(state:reading is null ? "unknown" : "no-battery", at:now);
            }
            bool charging = s.Flags != 255 && (s.Flags & 8) != 0;
            bool connected = s.Ac == 1 || charging;
            int? percent = s.Percent <= 100 ? s.Percent : null;
            string state = connected ? percent == 100 ? "full" : "charging" :
                s.Ac == 0 ? "discharging" : "unknown";
            string trend = state == "discharging" ? "down" : "flat";
            int? rate = s.Rate is int.MinValue ? null : s.Rate;
            if (!connected || tick - lastTick > 180_000)
            {
                history.Clear();
                lastCapacity = null;
            }
            if (connected)
            {
                while (history.TryPeek(out var first) && tick-first.Tick > 180_000) history.Dequeue();
                if (rate is > 0 or < 0)
                    trend = rate < 0 || s.Capacity < lastCapacity ? "down" : "up";
                else if (history.TryPeek(out var start) && tick-start.Tick >= 20_000)
                    trend = percent > start.Percent ? "up" : percent < start.Percent ? "down" : "flat";
                // Keep one point per second at most, even on an event storm.
                if (percent is int value && (history.Count == 0 || tick-lastRecorded >= 1_000))
                {
                    history.Enqueue((tick,value));
                    lastRecorded = tick;
                }
                lastCapacity = s.Capacity;
            }
            lastTick = tick;

            double? minutes = null;
            if (rate < 0 && s.Capacity > 0)
                minutes = s.Capacity * 60d / -rate;
            else if (rate > 0 && trend == "up" && state == "charging" && s.Full > s.Capacity)
                minutes = (s.Full - s.Capacity) * 60d / rate;
            else if (state == "discharging" && s.Seconds is > 0 and < uint.MaxValue)
                minutes = s.Seconds / 60d; // Remaining runtime is never a time-to-full.
            int? eta = minutes is > 0 and <= int.MaxValue ? (int)Math.Ceiling(minutes.Value) : null;
            return new(true,percent,connected,state,trend,rate,eta,s.Mode,s.Health,s.Cycles,now);
        }
        private long lastRecorded;
    }

    private readonly object gate = new();
    private readonly Func<Sample?> sample;
    private readonly bool system;
    private View view = new();
    private Trend? trend;
    private System.Threading.Timer? timer;
    private bool disposed, subscribed, busy, pending;
    internal event Action? Changed;
    internal object Projection => Volatile.Read(ref view);

    internal CardBattery() { sample = new WindowsReader().Read; system = true; }
    internal CardBattery(Func<Sample?> fixture) => sample = fixture;

    internal void Demand(bool visible)
    {
        lock (gate)
        {
            if (disposed || visible == (trend != null)) return;
            if (!visible) { Stop(); return; }
            trend = new();
            if (system)
            {
                try { SystemEvents.PowerModeChanged += OnPower; subscribed = true; }
                catch (InvalidOperationException) { }
                catch (ExternalException) { }
            }
            timer = new(_ => Refresh(), null, 60_000, 60_000);
            Refresh();
        }
    }

    private void OnPower(object sender, PowerModeChangedEventArgs e)
    {
        if (e.Mode != PowerModes.Suspend) Refresh();
    }

    internal void Refresh()
    {
        lock (gate)
        {
            if (trend == null) return;
            if (busy) { pending = true; return; }
            busy = true;
            var token = trend;
            _ = Task.Run(() => Publish(token));
        }
    }

    private void Publish(Trend token)
    {
        Sample? result;
        try { result = sample(); }
        catch (Exception) { result = null; } // Driver failures must not break desktop refresh.
        Action? notify = null;
        lock (gate)
        {
            if (trend == token)
            {
                var next = token.Update(result, Environment.TickCount64, DateTimeOffset.UtcNow.ToUnixTimeMilliseconds());
                if ((next with { at=view.at }) != view || view.at == 0) notify = Changed;
                Volatile.Write(ref view,next);
            }
            busy = false;
            if (pending) { pending = false; Refresh(); }
        }
        notify?.Invoke();
    }

    private void Stop()
    {
        trend = null;
        pending = false;
        timer?.Dispose();
        timer = null;
        if (subscribed) { SystemEvents.PowerModeChanged -= OnPower; subscribed = false; }
        Volatile.Write(ref view,new());
    }

    public void Dispose()
    {
        lock (gate) { disposed = true; Stop(); Changed = null; }
    }

    // Same battery class contract as NativePeripheralProbe, but includes discharge and capacity.
    internal readonly record struct Cell(uint Flags, uint Design, uint Full, uint Cycles, uint Capacity, int Rate);
    internal static Sample Aggregate(Sample source, List<Cell> cells)
    {
        if (cells.Count == 0 || cells.Any(c => (c.Flags & 0x40000000) != 0))
            return source; // Relative units cannot be mixed or labelled mWh/mW.
        long totalRate = cells.Sum(c => (long)c.Rate);
        long? full = cells.All(c => c.Full is > 0 and < uint.MaxValue) ? cells.Sum(c => (long)c.Full) : null;
        long? design = cells.All(c => c.Design is > 0 and < uint.MaxValue) ? cells.Sum(c => (long)c.Design) : null;
        return source with
        {
            Rate = cells.All(c => c.Rate != int.MinValue) && totalRate is > int.MinValue and <= int.MaxValue ? (int)totalRate : null,
            Capacity = cells.All(c => c.Capacity != uint.MaxValue) ? cells.Sum(c => (long)c.Capacity) : null,
            Full = full,
            Health = full.HasValue && design.HasValue ? Math.Min(100,100d * full.Value / design.Value) : null,
            Cycles = cells.Count == 1 && cells[0].Cycles is > 0 and <= int.MaxValue ? (int)cells[0].Cycles : null
        };
    }

    private sealed class WindowsReader
    {
        private readonly Dictionary<string,(uint Tag,long Tick,Cell Details)> cache = new();
        internal Sample? Read()
        {
            if (!GetSystemPowerStatus(out var status)) return null;
            var basic = new Sample(status.Ac,status.Flags,status.Percent,status.Seconds,Mode(status.Ac));
            if (status.Flags != 255 && (status.Flags & 128) != 0) return basic;
            Guid battery = new("72631e54-78a4-11d0-bcf7-00aa00b7b32a");
            if (CM_Get_Device_Interface_List_SizeW(out uint length,ref battery,null,0) != 0 || length is 0 or > 65536) return basic;
            char[] paths = new char[length];
            if (CM_Get_Device_Interface_ListW(ref battery,null,paths,length,0) != 0) return basic;
            List<Cell> cells = [];
            byte[] input = new byte[20], output = new byte[36];
            long tick = Environment.TickCount64;
            foreach (string path in new string(paths).Split('\0',StringSplitOptions.RemoveEmptyEntries))
            {
                using var file = CreateFileW(path,0x80000000,3,0,3,0,0);
                if (file.IsInvalid) return basic;
                bool Query(uint code,int size,int expected) =>
                    DeviceIoControl(file,code,input,size,output,expected,out int got,0) && got == expected;
                Array.Clear(input);
                if (!Query(0x294040,4,4)) return basic;
                uint tag = BitConverter.ToUInt32(output);
                if (tag == 0) return basic;
                BitConverter.TryWriteBytes(input,tag);
                if (!cache.TryGetValue(path,out var info) || info.Tag != tag || tick-info.Tick >= 300_000)
                {
                    if (!Query(0x294044,12,36)) return basic;
                    info = (tag,tick,new Cell(BitConverter.ToUInt32(output),BitConverter.ToUInt32(output,12),
                        BitConverter.ToUInt32(output,16),BitConverter.ToUInt32(output,32),0,0));
                    if (cache.Count >= 16) cache.Clear();
                    cache[path] = info;
                }
                if ((info.Details.Flags & 0xa0000000) != 0x80000000) continue; // system, not UPS
                if (!Query(0x29404c,20,16)) return basic;
                cells.Add(info.Details with { Capacity=BitConverter.ToUInt32(output,4), Rate=BitConverter.ToInt32(output,12) });
            }
            return Aggregate(basic,cells);
        }

        private static string Mode(byte ac)
        {
            if (ac > 1) return "unknown";
            try
            {
                Guid mode;
                if ((ac == 1 ? PowerGetUserConfiguredACPowerMode(out mode) : PowerGetUserConfiguredDCPowerMode(out mode)) == 0)
                {
                    if (mode == Guid.Empty) return "balanced";
                    if (mode == new Guid("961cc777-2547-4f9d-8174-7d86181b8a7a")) return "efficiency";
                    if (mode == new Guid("ded574b5-45a0-4f42-8737-46345c09c238")) return "performance";
                }
            }
            catch (EntryPointNotFoundException) { }
            return "unknown";
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct Power { public byte Ac, Flags, Percent, Saver; public uint Seconds, FullSeconds; }
        [DllImport("kernel32.dll")] private static extern bool GetSystemPowerStatus(out Power status);
        [DllImport("powrprof.dll")] private static extern uint PowerGetUserConfiguredACPowerMode(out Guid mode);
        [DllImport("powrprof.dll")] private static extern uint PowerGetUserConfiguredDCPowerMode(out Guid mode);
        [DllImport("cfgmgr32.dll",ExactSpelling=true,CharSet=CharSet.Unicode)]
        private static extern uint CM_Get_Device_Interface_List_SizeW(out uint length,ref Guid id,string? name,uint flags);
        [DllImport("cfgmgr32.dll",ExactSpelling=true,CharSet=CharSet.Unicode)]
        private static extern uint CM_Get_Device_Interface_ListW(ref Guid id,string? name,[Out] char[] buffer,uint length,uint flags);
        [DllImport("kernel32.dll",ExactSpelling=true,CharSet=CharSet.Unicode)]
        private static extern SafeFileHandle CreateFileW(string path,uint access,uint share,nint security,uint creation,uint flags,nint template);
        [DllImport("kernel32.dll")]
        private static extern bool DeviceIoControl(SafeFileHandle file,uint code,byte[] input,int size,[Out] byte[] output,int length,out int returned,nint overlapped);
    }
}
