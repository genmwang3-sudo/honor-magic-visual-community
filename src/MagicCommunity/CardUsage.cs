using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Windows.Interop;
using System.Windows.Threading;

namespace MagicCommunity;

// One instance per desktop runtime. All accounting runs on its dispatcher.
internal sealed class CardUsage : IDisposable
{
    internal readonly record struct Sample(DateTime Local, long AwakeMs, uint IdleMs, string? App);
    internal interface ISource : IDisposable
    {
        void Start(Action<bool> tick);
        Sample Read(bool refresh);
    }

    private readonly string directory;
    private readonly Func<ISource> create;
    private ISource? source;
    private bool visible, installed, disposed, dirty, failed;
    private Sample? previous;
    private long lastWrite;
    private Day day = new();
    private object? projection;
    private readonly Dictionary<string,string> icons = new();
    private bool loadingIcons;
    private int generation;
    private async void LoadIcons(WindowsSource owner, string[] names)
    {
        var epoch=generation;
        loadingIcons=true;
        var paths=names.Select(name=>(name,path:owner.Paths.GetValueOrDefault(name))).ToArray();
        try
        {
            var found=await Task.Run(() =>
            {
                var batch=new Dictionary<string,string>();
                foreach (var (name,known) in paths)
                {
                    var path=known;
                    if (path==null && name.Length>0 && name.IndexOfAny(Path.GetInvalidFileNameChars())<0)
                    {
                        var running=System.Diagnostics.Process.GetProcessesByName(name);
                        try
                        {
                            foreach(var process in running)
                            {
                                try { path=process.MainModule?.FileName; }
                                catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or InvalidOperationException) { }
                                if(path!=null) break;
                            }
                        }
                        finally { foreach(var process in running)process.Dispose(); }
                    }
                    if(path!=null && SmallCardIcon.Read(path) is string png)batch[name]=png;
                }
                return batch;
            });
            if(epoch!=generation || !visible || source!=owner || found.Count==0)return;
            foreach(var pair in found)icons[pair.Key]=pair.Value;
            projection=null;
            Changed?.Invoke();
        }
        catch (Exception ex) when(ex is not OutOfMemoryException) { /* Keep the generic glyph. */ }
        finally { loadingIcons=false; }
    }
    internal bool Enabled { get; private set; }
    internal event Action? Changed;
    private string Consent => Path.Combine(directory, "consent-v1");
    internal CardUsage(string root) : this(root, () => new WindowsSource()) { }
    internal CardUsage(string root, Func<ISource> create)
    {
        directory = Path.Combine(root, "usage");
        this.create = create;
        try { Enabled = new FileInfo(Consent) is { Exists: true, Length: 1 } && File.ReadAllText(Consent) == "1"; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
    }

    internal void SetEnabled(bool value)
    {
        if (disposed || Enabled == value) return;
        if (!value) Stop();
        try { StateStore.AtomicWrite(Consent, value ? "1" : "0", null); }
        finally
        {
            if (!value) Enabled = false;
            projection = null;
        }
        Enabled = value;
        failed = false;
        Demand(visible, installed);
        Changed?.Invoke();
    }

    internal void Retry()
    {
        if (disposed || !Enabled || !failed || !installed) return;
        failed = false;
        Demand(visible, installed);
        Changed?.Invoke();
    }

    internal void Demand(bool visible, bool installed)
    {
        if (disposed) return;
        this.installed = installed;
        this.visible = visible && installed;
        if(!this.visible){ generation++; icons.Clear(); projection=null; }
        if (!Enabled || !installed)
        {
            Stop();
            failed = false;
            return;
        }
        if (source != null || failed) return;
        try
        {
            source = create();
            source.Start(Tick);
            previous = source.Read(true);
            lastWrite = previous.Value.AwakeMs;
            Load(DateOnly.FromDateTime(previous.Value.Local));
            projection = null;
        }
        catch
        {
            failed = true;
            Stop(false);
        }
    }

    private sealed class Day
    {
        public int Schema { get; set; } = 1;
        public DateOnly Date { get; set; }
        public long[] Milliseconds { get; set; } = new long[96];
        public Dictionary<string,long> Apps { get; set; } = new();
    }
    private string FileFor(DateOnly date) => Path.Combine(directory, $"daily-{date.DayNumber % 14:D2}.json");
    private void Load(DateOnly date)
    {
        var path = FileFor(date);
        day = new Day { Date = date };
        if (!File.Exists(path)) return;
        if (new FileInfo(path).Length > 256 * 1024) throw new InvalidDataException();
        var saved = JsonSerializer.Deserialize<Day>(File.ReadAllBytes(path));
        if (saved is not { Schema: 1, Milliseconds.Length: 96, Apps.Count: <= 96 }
            || saved.Milliseconds.Any(v => v < 0 || v > 172800000)
            || saved.Apps.Any(p => p.Key.Length is 0 or > 64 || p.Value < 0 || p.Value > 172800000)
            || saved.Milliseconds.Sum() != saved.Apps.Values.Sum()) throw new InvalidDataException();
        if (saved.Date == date) day = saved;
    }

    private void Flush()
    {
        if (!dirty) return;
        StateStore.AtomicWrite(FileFor(day.Date), JsonSerializer.Serialize(day), null);
        dirty = false;
    }

    private static int Category(string name) => name switch
    {
        "bilibili" or "douyin" or "qqlive" or "iqiyi" or "vlc" => 0,
        "chrome" or "msedge" or "firefox" or "weibo" or "zhihu" => 1,
        "winword" or "excel" or "powerpnt" or "wps" or "notion" or "dingtalk" or "feishu" or "notepad" => 2,
        _ => 3
    };

    private void Account(Sample now)
    {
        if (previous is not Sample old) return;
        previous = now;
        var elapsed = now.AwakeMs - old.AwakeMs;
        // A long dispatcher stall gives no trustworthy foreground attribution.
        if (elapsed is > 0 and <= 60000 && old.App is string app)
        {
            const int idleLimit = 300000;
            long start = 0, end = elapsed;
            if (old.IdleMs >= idleLimit)
                start = now.IdleMs >= idleLimit ? elapsed : Math.Max(0, elapsed - now.IdleMs);
            else
                end -= Math.Max(0, (long)now.IdleMs - idleLimit);
            if (now.IdleMs == uint.MaxValue || old.IdleMs == uint.MaxValue) end = 0;
            while (start < end)
            {
                var dt = old.Local.AddMilliseconds(start);
                Roll(DateOnly.FromDateTime(dt));
                var duration = Math.Min(end - start, 3600000 - dt.TimeOfDay.Ticks % TimeSpan.TicksPerHour / 10000);
                var key = day.Apps.Count >= 95 && !day.Apps.ContainsKey(app) ? "其他" : app;
                day.Milliseconds[dt.Hour * 4 + Category(key)] += duration;
                day.Apps[key] = day.Apps.GetValueOrDefault(key) + duration;
                dirty = true;
                start += duration;
            }
        }
        Roll(DateOnly.FromDateTime(now.Local));
    }

    private void Roll(DateOnly date)
    {
        if (day.Date == date) return;
        Flush();
        Load(date);
        projection = null;
    }

    private void Tick(bool refresh)
    {
        if (source == null || !previous.HasValue) return;
        bool notify = false;
        try
        {
            var now = source.Read(refresh);
            var midnight = previous.Value.Local.Date != now.Local.Date;
            var paused = previous.Value.App != null && now.App == null;
            Account(now);
            if (now.AwakeMs - lastWrite >= 60000 || (paused && dirty))
            {
                var update = dirty;
                Flush();
                lastWrite = now.AwakeMs;
                if (update) projection = null;
            }
            notify = visible && projection == null && (paused || now.AwakeMs == lastWrite || midnight);
        }
        catch
        {
            failed = true;
            Stop(false);
            notify = visible;
        }
        if (notify) Changed?.Invoke();
    }

    // Daily records contain executable base names. Keep their time in the shared
    // timeline and persisted totals, but reserve ranking slots for other apps.
    private static readonly HashSet<string> DesktopProcesses = new(StringComparer.OrdinalIgnoreCase)
    {
        "MagicCommunity", "MagicDesktopComposition", "MagicNativeEntry", "MagicSystemNative",
        "MagicDesktopGuard", "MagicTaskbarGuard", "MagicWindowAction", "MagicNotificationPermission",
        "MagicEarlyStartupService", "MagicMotionR1Target", "MagicStartStyleInjector"
    };

    internal object Projection => projection ??= Snapshot();
    private object Snapshot()
    {
        var hours = new int[24][];
        int[] cats = new int[4];
        // Distribute only whole minutes, preferring the largest fractional cells.
        int remaining = (int)(day.Milliseconds.Sum() / 60000);
        for (int h = 0; h < 24; h++)
        {
            hours[h] = new int[4];
            for (int c = 0; c < 4; c++)
            {
                cats[c] += hours[h][c] = (int)(day.Milliseconds[h*4+c] / 60000);
                remaining -= hours[h][c];
            }
        }
        foreach (var i in Enumerable.Range(0, 96).OrderByDescending(i => day.Milliseconds[i] % 60000).Take(remaining))
        {
            hours[i/4][i%4]++;
            cats[i%4]++;
        }
        var top = day.Apps.Where(pair => !DesktopProcesses.Contains(pair.Key))
            .OrderByDescending(pair => pair.Value).Take(8).ToArray();
        if(visible && source is WindowsSource owner && !loadingIcons){
            var shown=top.Take(4).Select(pair=>pair.Key).ToArray();
            foreach(var old in icons.Keys.ToArray())if(!shown.Contains(old))icons.Remove(old);
            var missing=shown.Where(name=>!icons.ContainsKey(name)).ToArray();
            if(missing.Length!=0)LoadIcons(owner,missing);
        }
        return new
        {
            enabled = Enabled, available = source != null && !failed, date = day.Date,
            totalMinutes = cats.Sum(), hours, cats,
            apps = top
                .Select(pair => new { name = pair.Key, icon = icons.GetValueOrDefault(pair.Key), minutes = (int)(pair.Value / 60000) }).ToArray(),
            at = DateTimeOffset.Now.ToUnixTimeMilliseconds()
        };
    }

    private void Stop(bool save = true)
    {
        if (source == null) return;
        var active = source;
        source = null; generation++; icons.Clear();
        try { if (save && previous.HasValue) Account(active.Read(false)); }
        catch { }
        finally { active.Dispose(); }
        try { if (save) Flush(); } catch { }
        previous = null;
        dirty = false;
        day = new();
        projection = null;
    }

    public void Dispose()
    {
        disposed = true;
        Stop();
    }
    private sealed class WindowsSource : ISource
    {
        private readonly DispatcherTimer timer = new(DispatcherPriority.Background) { Interval = TimeSpan.FromSeconds(15) };
        private HwndSource? window;
        private nint power, hook;
        private bool session, display, registered, queued;
        private string? app;
        private ForegroundProc? callback;
        private Action<bool>? tick;
        private static readonly Guid SessionDisplay = new("2b84c20e-ad23-4ddf-93db-05ffbd7efca5");

        public void Start(Action<bool> tick)
        {
            this.tick = tick;
            window = new HwndSource(new HwndSourceParameters("MagicCommunity.Usage") { WindowStyle = 0, Width = 0, Height = 0 });
            window.AddHook(Message);
            registered = WTSRegisterSessionNotification(window.Handle, 0);
            var id = SessionDisplay;
            power = RegisterPowerSettingNotification(window.Handle, ref id, 0);
            callback = Foreground;
            hook = SetWinEventHook(3, 3, 0, callback, 0, 0, 0);
            if (!registered || power == 0 || hook == 0) throw new InvalidOperationException();
            session = Unlocked();
            timer.Tick += Timer;
            timer.Start();
        }

        private static bool Unlocked()
        {
            // WTSInfoEx, x64 WTSINFOEXW level 1. Fail closed on unknown session flags.
            if (!WTSQuerySessionInformationW(0, -1, 25, out var data, out var bytes)) return false;
            try { return bytes >= 20 && Marshal.ReadInt32(data) == 1 && Marshal.ReadInt32(data, 12) == 0 && Marshal.ReadInt32(data, 16) == 1; }
            finally { WTSFreeMemory(data); }
        }

        private void Timer(object? sender, EventArgs args) => tick?.Invoke(false);
        private void Foreground(nint handle, uint type, nint hwnd, int obj, int child, uint tid, uint time)
        {
            if (!session || !display || queued || window == null) return;
            queued = true;
            window.Dispatcher.InvokeAsync(() => { queued = false; tick?.Invoke(true); });
        }

        private nint Message(nint hwnd, int msg, nint wp, nint lp, ref bool handled)
        {
            if (msg == 0x2b1)
                session = (int)wp is not (2 or 4 or 6 or 7) && Unlocked();
            else if (msg == 0x218 && wp == 0x8013 && lp != 0 && Marshal.PtrToStructure<Guid>(lp) == SessionDisplay && Marshal.ReadInt32(lp,16) == 4)
                display = Marshal.ReadInt32(lp,20) is 1 or 2;
            else return 0;
            tick?.Invoke(true);
            return 0;
        }

        public Sample Read(bool refresh)
        {
            if (!QueryUnbiasedInterruptTime(out var time)) throw new InvalidOperationException();
            var input = new LastInput { Size = 8 };
            var idle = GetLastInputInfo(ref input) ? unchecked((uint)Environment.TickCount64 - input.Time) : uint.MaxValue;
            if (refresh) app = session && display ? Identify() : null;
            return new(DateTime.Now, (long)(time / 10000), idle, app);
        }

        internal readonly Dictionary<string,string> Paths=new();
        private string Identify()
        {
            GetWindowThreadProcessId(GetForegroundWindow(), out var pid);
            var process = OpenProcess(0x1000, false, pid);
            if (process != 0)
            {
                try
                {
                    int size = 512;
                    var path = new StringBuilder(size);
                    if (QueryFullProcessImageNameW(process, 0, path, ref size))
                    {
                        var name = Path.GetFileNameWithoutExtension(path.ToString()).ToLowerInvariant();
                        if (name.Length is > 0 and <= 64) {
                            if(Paths.Count>=96 && !Paths.ContainsKey(name))Paths.Clear();
                            Paths[name]=path.ToString();
                            return name;
                        }
                    }
                }
                finally { CloseHandle(process); }
            }
            return "受保护的应用";
        }

        public void Dispose()
        {
            tick = null;
            timer.Stop();
            timer.Tick -= Timer;
            if (hook != 0) UnhookWinEvent(hook);
            if (power != 0) UnregisterPowerSettingNotification(power);
            if (window != null)
            {
                if (registered) WTSUnRegisterSessionNotification(window.Handle);
                window.RemoveHook(Message);
                window.Dispose();
                window = null;
            }
        }

        [StructLayout(LayoutKind.Sequential)] private struct LastInput { public uint Size, Time; }
        private delegate void ForegroundProc(nint handle, uint type, nint hwnd, int obj, int child, uint tid, uint time);
        [DllImport("user32")] private static extern nint SetWinEventHook(uint first, uint last, nint module, ForegroundProc proc, uint pid, uint tid, uint flags);
        [DllImport("user32")] private static extern bool UnhookWinEvent(nint hook);
        [DllImport("user32")] private static extern nint GetForegroundWindow();
        [DllImport("user32")] private static extern uint GetWindowThreadProcessId(nint hwnd, out uint pid);
        [DllImport("user32")] private static extern bool GetLastInputInfo(ref LastInput input);
        [DllImport("user32")] private static extern nint RegisterPowerSettingNotification(nint hwnd, ref Guid guid, uint flags);
        [DllImport("user32")] private static extern bool UnregisterPowerSettingNotification(nint registration);
        [DllImport("wtsapi32")] private static extern bool WTSRegisterSessionNotification(nint hwnd, uint flags);
        [DllImport("wtsapi32")] private static extern bool WTSUnRegisterSessionNotification(nint hwnd);
        [DllImport("wtsapi32")] private static extern bool WTSQuerySessionInformationW(nint server, int session, int kind, out nint data, out int bytes);
        [DllImport("wtsapi32")] private static extern void WTSFreeMemory(nint data);
        [DllImport("kernel32")] private static extern bool QueryUnbiasedInterruptTime(out ulong time);
        [DllImport("kernel32")] private static extern nint OpenProcess(uint access, bool inherit, uint pid);
        [DllImport("kernel32", CharSet = CharSet.Unicode, ExactSpelling = true)] private static extern bool QueryFullProcessImageNameW(nint process, int flags, StringBuilder name, ref int size);
        [DllImport("kernel32")] private static extern bool CloseHandle(nint handle);
    }
}
