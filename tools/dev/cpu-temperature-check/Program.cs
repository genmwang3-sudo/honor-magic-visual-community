using System.Collections.Concurrent;
using System.Diagnostics;
using System.Globalization;
using System.IO.MemoryMappedFiles;
using System.Text;
using System.Text.Json;
using MagicCommunity;

int checks = 0;
string phase = "init";
var results = new Dictionary<string, object?>();
void Check(bool condition, string message) { checks++; if (!condition) throw new Exception(phase + ": " + message); }
async Task Wait(Func<bool> condition, string message, int milliseconds = 6000) {
    var timeout = Stopwatch.StartNew();
    while (!condition()) { if (timeout.ElapsedMilliseconds > milliseconds) throw new Exception(message); await Task.Delay(10); }
    Check(true, message);
}
string Temp(string id, string value, string category = "temp") => $"<{category}><id>{id}</id><label>Owned sensor</label><value>{value}</value></{category}>";
try {
    phase = "official-identities";
    foreach (var id in new[] { "TCPUPKG", "TCPU1PKG", "TCPU2PKG", "TCPU3PKG", "TCPU4PKG" }) {
        var row = Aida64CpuTemperature.Parse(Temp(id, "63.25"));
        Check(row.Value == 63.25 && row.Source == "AIDA64" && row.Status == "ready", "Explicit package id " + id);
    }
    foreach (var id in new[] { "TCPU", "TCPU1", "TCPUDIO", "TCPUSOCK", "TCPUIAC", "TCPUGTC", "TCPUTCTL", "TCC-1-1", "TMOBO", "TGPU1DIO", "TCPU5PKG", "TCPU01PKG", "TCPUPKGX", "tcpupkg" })
        Check(Aida64CpuTemperature.Parse(Temp(id, "70")).Value is null, "Non-package id rejected " + id);
    foreach (var category in new[] { "sys", "fan", "volt", "pwr", "temperature", "TEMP" })
        Check(Aida64CpuTemperature.Parse(Temp("TCPUPKG", "60", category)).Value is null, "Category not a temperature " + category);
    Check(Aida64CpuTemperature.Parse(Temp("TCPU1PKG", "42") + Temp("TCPU2PKG", "68") + Temp("TCPUPKG", "55")).Value == 68, "Highest valid package across sockets");
    Check(Aida64CpuTemperature.Parse(Temp("TMOBO", "130") + Temp("TCPU1PKG", "42")).Value == 42, "Board does not override CPU");
    Check(Aida64CpuTemperature.Parse("<sys><id>SMEDTIT</id><value>" + new string('x', 4096) + "</value></sys>" + Temp("TCPUPKG", "56")).Value == 56, "Long unrelated system/media text does not hide CPU");
    foreach (var value in new[] { "0", "-1", "150.01", "999", "NaN", "Infinity", "-Infinity", "60 C", "333 K", "143 F", "60,5", "1,234", "1e2", "" })
        Check(Aida64CpuTemperature.Parse(Temp("TCPUPKG", value)).Value is null, "Invalid value rejected " + value);
    Check(Aida64CpuTemperature.Parse(Temp("TCPUPKG", "150")).Value == 150, "Upper valid bound");
    Check(Aida64CpuTemperature.Parse(Temp("TCPU1PKG", "NaN") + Temp("TCPU2PKG", "52.5")).Value == 52.5, "One bad socket does not invent or hide another valid package");
    Check(Aida64CpuTemperature.Parse(Temp("TCPUPKG", "40") + Temp("TCPUPKG", "55")).Status == "invalid", "Duplicate package identity rejected");
    foreach (var xml in new[] {
        "<temp><id>TCPUPKG</id><value>59</value>",
        "<temp><id>TCPUPKG</id><id>TCPUPKG</id><value>59</value></temp>",
        "<temp><id>TCPUPKG</id><value>59</value><value>60</value></temp>",
        "<temp><id>TCPUPKG</id><value><inner>59</inner></value></temp>",
        "<!DOCTYPE temp SYSTEM 'file:///never-read-owned-test'><temp><id>TCPUPKG</id><value>59</value></temp>",
        "unexpected" + Temp("TCPUPKG", "59"), new string('x', Aida64CpuTemperature.MaximumBytes + 1)
    }) Check(Aida64CpuTemperature.Parse(xml).Value is null, "Malformed/DTD/depth/size rejected");
    Check(Aida64CpuTemperature.Parse("<temp xmlns='urn:other'><id>TCPUPKG</id><value>99</value></temp>").Value is null, "Other namespace is not the documented export");
    Check(Aida64CpuTemperature.Parse("").Status == "no-package", "Empty publisher is unavailable");
    var culture = CultureInfo.CurrentCulture;
    try { CultureInfo.CurrentCulture = CultureInfo.GetCultureInfo("de-DE"); Check(Aida64CpuTemperature.Parse(Temp("TCPUPKG", "62.5")).Value == 62.5, "Invariant Celsius decimal under another locale"); }
    finally { CultureInfo.CurrentCulture = culture; }

    phase = "real-isolated-mapping";
    using (var publisher = new Publisher()) {
        var reader = new Aida64CpuTemperature(publisher.Name, () => true);
        publisher.Write(Temp("TCPU1PKG", "51.5") + Temp("TCPU2PKG", "64.75"));
        Check(reader.Read().Value == 64.75, "Real named mapping through production reader");
        publisher.Write(Temp("TCPUPKG", "NaN")); Check(reader.Read().Status == "invalid", "Mapped invalid value");
        publisher.Write(Temp("TGPU1DIO", "75")); Check(reader.Read().Status == "no-package", "Mapped other sensor");
        publisher.Fill((byte)'x'); Check(reader.Read().Status == "invalid", "Missing zero terminator cannot escape bound");
        publisher.Write(Temp("TCPUPKG", "58.25"));
        Check(new Aida64CpuTemperature(publisher.Name, () => false).Read().Status == "not-running", "Abandoned mapping is rejected even if another reader still holds it");
        Check(new Aida64CpuTemperature(publisher.Name, () => throw new UnauthorizedAccessException()).Read().Status == "unreadable", "Unreadable publisher identity is not permission to use stale bytes");
        var timer = Stopwatch.StartNew();
        for (int i = 0; i < 128; ++i) Check(reader.Read().Value == 58.25, "Repeated bounded read");
        results["mapping128ReadsMs"] = timer.Elapsed.TotalMilliseconds;
        publisher.Dispose(); Check(reader.Read().Status == "not-shared", "Closed publisher leaves no retained consumer mapping/old value");
    }
    Check(new Aida64CpuTemperature("Magic.CpuTemperature.Missing." + Guid.NewGuid().ToString("N")).Read().Status == "not-shared", "Missing mapping is normal unavailable");

    phase = "existing-sources-and-priority";
    int w = 0, a = 0, l = 0;
    var choice = CompositionCardData.ReadCpuTemperature(() => { ++w; return 45; }, () => { ++l; return 50; }, () => { ++a; return new(60, "AIDA64", "ready"); });
    Check(choice.Value == 45 && choice.Source == "Windows CPU thermal zone" && w == 1 && a == 0 && l == 0, "Existing explicit Windows CPU zone wins");
    choice = CompositionCardData.ReadCpuTemperature(() => null, () => { ++l; return 50; }, () => new(60, "AIDA64", "ready"));
    Check(choice.Value == 60 && choice.Source == "AIDA64" && l == 0, "Existing cheap AIDA export avoids WMI");
    choice = CompositionCardData.ReadCpuTemperature(() => null, () => 52, () => new(null, "AIDA64", "not-shared"));
    Check(choice.Value == 52 && choice.Source == "LibreHardwareMonitor", "Existing LHM fallback retained");
    choice = CompositionCardData.ReadCpuTemperature(() => null, () => null, () => new(null, "AIDA64", "not-shared"));
    Check(choice.Value is null && choice.Status == "unavailable" && choice.Source == "", "No reliable source is honest unavailable");
    Check(CompositionCardData.IsCpuZone(@"\_TZ.CPU0") && CompositionCardData.IsCpuZone(@"\_TZ.TCPU") && !CompositionCardData.IsCpuZone(@"\_TZ.TZ00") && !CompositionCardData.IsCpuZone(@"\_SB.GPU0"), "Existing CPU zone identity policy");
    Check(CompositionCardData.IsCpuPackageSensor("/intelcpu/0/temperature/21", "CPU Package") && CompositionCardData.IsCpuPackageSensor("/amdcpu/0/temperature/0", "Core (Tctl/Tdie)") && !CompositionCardData.IsCpuPackageSensor("/lpc/0/temperature/0", "CPU Package") && !CompositionCardData.IsCpuPackageSensor("/intelcpu/0/temperature/22", "Distance to TjMax"), "Existing package vs board/core/distance policy");

    phase = "cadence-and-backoff";
    long now = 0; int reads = 0;
    var sensor = new CompositionCardData.TemperatureSensor(() => { Interlocked.Increment(ref reads); return new TemperatureReading(61, "AIDA64", "ready"); }, () => Interlocked.Read(ref now));
    Check(sensor.LatestReading().Status == "pending", "First read does not block");
    await Wait(() => sensor.LatestReading().Value == 61, "First sample completes");
    var hot = Stopwatch.StartNew();
    for (int i = 0; i < 100000; ++i) sensor.LatestReading();
    results["cached100000ReadsMs"] = hot.Elapsed.TotalMilliseconds;
    Check(reads == 1, "Cached calls never reschedule source");
    now = 9999; sensor.LatestReading(); Check(reads == 1, "Ten-second interval lower boundary");
    now = 10000; sensor.LatestReading(); await Wait(() => reads == 2, "Interval schedules one fresh read");
    await Wait(() => sensor.LatestReading().Value == 61, "Fresh read consumed");
    int misses = 0; now = 0;
    var absent = new CompositionCardData.TemperatureSensor(() => { Interlocked.Increment(ref misses); return new TemperatureReading(null, "", "unavailable"); }, () => Interlocked.Read(ref now));
    absent.LatestReading(); await Wait(() => absent.LatestReading().Status == "unavailable", "Missing completes");
    now = 59999; for (int i = 0; i < 1000; ++i) absent.LatestReading(); Check(misses == 1, "Missing source backs off for 60 seconds");
    now = 60000; absent.LatestReading(); await Wait(() => misses == 2, "Retry boundary");

    phase = "completed-but-not-consumed";
    now = 0;
    var delayed = new CompositionCardData.TemperatureSensor(() => new TemperatureReading(47,"AIDA64","ready"), () => Interlocked.Read(ref now));
    delayed.LatestReading();
    var pendingField = typeof(CompositionCardData.TemperatureSensor).GetField("pending", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!;
    await Wait(() => pendingField.GetValue(delayed) is Task { IsCompleted: true }, "Owned sample completed before consumption");
    now = 30000;
    Check(delayed.LatestReading().Value is null && delayed.LatestReading().Status == "stale", "Late consumption cannot turn an old completed sample fresh");

    phase = "inflight-expiry-and-reset";
    using (var release = new ManualResetEventSlim()) {
        int calls = 0; now = 0;
        var slow = new CompositionCardData.TemperatureSensor(() => { int n = Interlocked.Increment(ref calls); if (n == 2) release.Wait(); return new TemperatureReading(n == 1 ? 55 : n == 2 ? 99 : 63, "AIDA64", "ready"); }, () => Interlocked.Read(ref now));
        slow.LatestReading(); await Wait(() => slow.LatestReading().Value == 55, "Initial value before stall"); now = 10000; slow.LatestReading(); await Wait(() => calls == 2, "One blocked provider read");
        now = 30000; var stale = slow.LatestReading(); Check(stale.Value is null && stale.Status == "stale", "Old value expires while a source is blocked");
        for (int i = 0; i < 1000; ++i) slow.LatestReading(); Check(calls == 2, "No duplicate job while blocked");
        slow.Reset(); Check(slow.LatestReading().Value is null && calls == 2, "Hide/reset neither reuses old value nor duplicates blocked job"); release.Set();
        await Wait(() => slow.LatestReading().Value == 63, "Old epoch completion discarded, fresh epoch read wins"); Check(calls == 3, "Only one next-epoch job");
    }
    now = 0; var broken = new CompositionCardData.TemperatureSensor((Func<TemperatureReading>)(() => throw new IOException("owned failure")), () => now);
    broken.LatestReading(); await Wait(() => broken.LatestReading().Status == "unreadable", "Ordinary reader error is unavailable, not a fake value");

    phase = "production-demand-sample-and-publisher-exit";
    using (var publisher = new Publisher()) {
        publisher.Write(Temp("TCPUPKG", "59.5")); var reader = new Aida64CpuTemperature(publisher.Name, () => true); var packets = new ConcurrentQueue<JsonElement>(); now = 0; int demands = 0;
        using var data = new CompositionCardData(value => packets.Enqueue(JsonSerializer.SerializeToElement(value)),
            () => JsonSerializer.SerializeToElement(new { cpuPercent = 12, metrics = new { gpu = new { available = true, percent = 23 } } }),
            () => { Interlocked.Increment(ref demands); return CompositionCardData.ReadCpuTemperature(() => null, () => null, reader.Read); }, () => 35, () => Interlocked.Read(ref now));
        Check(demands == 0, "No demand creates no sampling job"); data.Demand(["system.status"]);
        await Wait(() => packets.Any(p => p.GetProperty("cpuTemperature").ValueKind == JsonValueKind.Number && p.GetProperty("cpuTemperature").GetDouble() == 59.5), "Actual demand loop emits mapped CPU value");
        var ready = packets.Last(p => p.GetProperty("cpuTemperature").ValueKind == JsonValueKind.Number);
        Check(ready.GetProperty("cpuTemperatureSource").GetString() == "AIDA64" && ready.GetProperty("cpuTemperatureStatus").GetString() == "ready", "Actual serialized sample names source and state"); Check(ready.GetProperty("gpuTemperature").GetDouble() == 35, "GPU value retained");
        publisher.Dispose(); Interlocked.Exchange(ref now, 10000);
        await Wait(() => packets.Any(p => p.GetProperty("cpuTemperatureStatus").GetString() == "unavailable" && p.GetProperty("cpuTemperature").ValueKind == JsonValueKind.Null), "Publisher exit clears stale numeric value on next scheduled read");
        data.Demand([]); await Task.Delay(150); int stopped = packets.Count; await Task.Delay(2200); Check(packets.Count == stopped, "Hidden status card stops the demand loop");
        results["demandSourceReads"] = demands; Check(demands == 2, "Actual loop sampled source twice, not per packet");
    }
    phase = "on-demand-honor-sensor";
    var starter = new HonorSensorHost();
    int starts = 0;
    nint window = 0;
    bool Wake() { Interlocked.Increment(ref starts); window = 17; return true; }
    Check(starter.Resolve(() => false, () => window, Wake) == 0 && starts == 0, "No launch without login");
    Check(starter.Resolve(() => true, () => 35, Wake) == 35 && starts == 0, "Existing host is reused");
    int checkedLogin = 0;
    Check(starter.Resolve(() => ++checkedLogin == 1, () => window, Wake) == 0 && starts == 0, "Sign-out during probe cancels launch");
    var sensors = await Task.WhenAll(Enumerable.Range(0, 8).Select(_ =>
        Task.Run(() => starter.Resolve(() => true, () => window, Wake))));
    Check(starts == 1 && sensors.All(v => v == 17), "Concurrent temperature requests share the startup");
    window = 0;
    Check(starter.Resolve(() => true, () => window, Wake) == 0 && starts == 1, "Do not respawn a dismissed component");
    var blocked = new HonorSensorHost();
    int rejected = 0;
    for (int index=0;index<8;index++)
        Check(blocked.Resolve(() => true, () => 0, () => { ++rejected; return false; }) == 0, "Failed publisher check remains unavailable");
    Check(rejected == 1 && blocked.Resolve(() => true, () => 71, Wake) == 71, "Cool down failed launch and detect an external start");
    using (var image = File.OpenRead(typeof(HonorSensorHost).Assembly.Location))
        Check(!HonorSensorHost.TrustedPublisher(image), "Unsigned fixture cannot be launched as a sensor host");

    phase = "honor";
    bool login = false, accepted = false;
    int current = 0, requests = 0, writes = 0;
    uint allowed = 11;
    ulong Snapshot() => (ulong)(uint)current | 11UL<<4 | (ulong)allowed<<12 | 3UL<<20 | 1UL<<24 | 15UL<<28 | (allowed==11 ? 0UL : 3UL<<40);
    var host = new HonorPerformance(() => login, (msg, mode) =>
    {
        requests++;
        switch (msg)
        {
            case HonorPerformance.Query: return new(0, Snapshot());
            case HonorPerformance.Set:
                writes++;
                if (accepted) current=mode;
                return new(accepted ? 0 : -6, (ulong)(uint)(2 | mode<<4)<<24);
            case HonorPerformance.Cpu: return new(0, 51UL<<8 | 1);
            case HonorPerformance.Gpu: return new(0, 66UL<<8 | 2);
            default: throw new ArgumentOutOfRangeException();
        }
    });
    Check(host.Read().Modes.Length==0 && host.Temperature(HonorPerformance.Cpu)==null &&
        host.Change(3,()=>true).Current==-1 && requests==0, "no requests while signed out");
    login = true;
    Check(host.Read().Modes.Select(m=>m.Id).SequenceEqual(new[]{0,1,3}),"noncontiguous mode IDs");
    Check(host.Temperature(HonorPerformance.Cpu)==51 && host.Temperature(HonorPerformance.Gpu)==66,"distinct sensor readings");
    int guard = requests;
    Check(host.Temperature(HonorPerformance.Set)==null && host.Change(2,()=>true).Current==-1 && requests==guard,"invalid requests rejected");
    allowed = 3;
    Check(host.Change(3,()=>true).Issue=="请连接电源" && writes==0,"reason by ordinal and preflight");
    allowed = 11;
    Check(host.Change(3,()=>false).Current==0 && writes==0,"stale token");
    Check(host.Change(3,()=>{login=false;return true;}).Current==-1 && writes==0,"login rechecked before set");
    login=true;
    Check(host.Change(3,()=>true).Issue.Contains("未能下发") && writes==1,"failure rechecked");
    accepted=true;
    Check(host.Change(3,()=>true).Current==3 && writes==2,"readback after set");
    Check(host.Change(3,()=>true).Current==3 && writes==2,"avoid repeat set");
    foreach(var data in new ulong[]{ 0,1,55UL<<8|2,151UL<<8|1,65535UL<<8|1,1UL<<24|55UL<<8|1 })
        Check(new HonorPerformance(()=>true,(_,_)=>new(0,data)).Temperature(HonorPerformance.Cpu)==null,"malformed/wrong sensor");
    foreach(var code in new[]{-5,-6,-100})
        Check(new HonorPerformance(()=>true,(_,_)=>new(code,55UL<<8|1)).Temperature(HonorPerformance.Cpu)==null,"failed sensor");
    foreach(var data in new ulong[]{0, Snapshot()^3UL<<24, Snapshot()|1UL<<63, Snapshot()|15UL})
        Check(new HonorPerformance(()=>true,(_,_)=>new(0,data)).Read().Modes.Length==0,"malformed mode");
    var down=new HonorPerformance(()=>true,(_,_)=>null);
    Check(CompositionCardData.ReadTemperature(down,HonorPerformance.Cpu,()=>new(42,"existing","ready")).Value==42,"keep existing fallback");
    var vendor=CompositionCardData.ReadTemperature(host,HonorPerformance.Cpu,()=>throw new Exception("unexpected fallback"));
    Check(vendor.Source=="荣耀电脑管家" && vendor.Value==51,"vendor label");
    var gated=new CompositionCardData.TemperatureSensor(()=>vendor,()=>0);
    await Wait(()=>gated.VisibleReading(()=>true).Value==51,"vendor ready");
    Check(gated.VisibleReading(()=>false).Value==null,"cached reading hidden at logout");
    var raced=new HonorPerformance(()=>true,(msg,_)=>msg==HonorPerformance.Query ? new(0,Snapshot()) : null);
    Check(raced.Change(1,()=>true).Issue.Length>0, "timeout cannot claim a successful change");
    results["allPass"] = true;
} catch (Exception error) { results["allPass"] = false; results["error"] = error.ToString(); }
results["checks"] = checks; results["phase"] = phase; results["realInstalledPublisherUsed"] = false; results["realClipboardOrDevicesModified"] = false;
File.WriteAllText(args[0], JsonSerializer.Serialize(results, new JsonSerializerOptions { WriteIndented = true }));
return results["allPass"] is true ? 0 : 1;

sealed class Publisher : IDisposable {
    internal string Name { get; } = "Magic.CpuTemperature.Fixture." + Guid.NewGuid().ToString("N");
    private readonly MemoryMappedFile mapping;
    private readonly MemoryMappedViewAccessor view;
    private bool disposed;
    internal Publisher() { mapping = MemoryMappedFile.CreateNew(Name, 16384, MemoryMappedFileAccess.ReadWrite); view = mapping.CreateViewAccessor(); }
    internal void Write(string value) { var data = Encoding.ASCII.GetBytes(value + "\0"); view.WriteArray(0, data, 0, data.Length); }
    internal void Fill(byte value) { var bytes = Enumerable.Repeat(value, 16384).ToArray(); view.WriteArray(0, bytes, 0, bytes.Length); }
    public void Dispose() { if (disposed) return; disposed = true; view.Dispose(); mapping.Dispose(); }
}
