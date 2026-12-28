using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Security;
using System.Text;
using System.Windows.Threading;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

internal readonly record struct WindowsQuietHoursRule(TimeSpan Start, TimeSpan End, uint Repeat)
{
    private bool Includes(DayOfWeek day) => Repeat switch
    {
        0 => true,
        1 => day is DayOfWeek.Saturday or DayOfWeek.Sunday,
        2 => day is not (DayOfWeek.Saturday or DayOfWeek.Sunday),
        _ => false
    };

    internal bool InEffect(DateTime local)
    {
        var time = local.TimeOfDay;
        if (Start < End) return Includes(local.DayOfWeek) && time >= Start && time < End;
        if (Start == End) return false;
        if (time >= Start) return Includes(local.DayOfWeek);
        var yesterday = (DayOfWeek)(((int)local.DayOfWeek + 6) % 7);
        return time < End && Includes(yesterday);
    }

    internal DateTime? NextBoundary(DateTime local)
    {
        if (Start == End) return null;
        DateTime? next = null;
        for (int day = -1; day <= 7; day++)
        {
            var date = local.Date.AddDays(day);
            if (!Includes(date.DayOfWeek)) continue;
            var start = date + Start;
            var end = date + End + (Start > End ? TimeSpan.FromDays(1) : TimeSpan.Zero);
            if (start > local && (next is null || start < next)) next = start;
            if (end > local && (next is null || end < next)) next = end;
        }
        return next;
    }

    // Windows stores a compatibility copy of the scheduled QuietMoment in
    // CloudStore. Its envelope is version 2 with a Bond Compact Binary v1
    // payload. Unknown layouts stay unavailable instead of muting notifications.
    internal static WindowsQuietHoursRule? Decode(ReadOnlySpan<byte> value)
    {
        if (value.Length is < 21 or > 8192 || !value[..4].SequenceEqual(new byte[] { 2, 0, 0, 0 }) ||
            !value[16..20].SequenceEqual(new byte[] { 0x43, 0x42, 1, 0 })) return null;
        try
        {
            var reader = new RuleReader(value[20..]);
            bool initialized = false, enabled = false;
            // Compact Binary can omit a value set to the default of midnight.
            long start = 0, end = 0;
            uint repeat = 0;
            string profile = "";
            int previousId = -1;
            while (reader.ReadField(out int id, out int type))
            {
                if (id <= previousId) return null;
                previousId = id;
                switch (id)
                {
                    case 10 when type == 2: initialized = reader.ReadBoolean(); break;
                    case 20 when type == 2: enabled = reader.ReadBoolean(); break;
                    case 30 when type == 18: profile = reader.ReadWideString(); break;
                    case 50 when type == 17: start = reader.ReadSigned(); break;
                    case 60 when type == 17: end = reader.ReadSigned(); break;
                    case 70 when type == 5: repeat = checked((uint)reader.ReadVariable()); break;
                    case 10 or 20 or 30 or 50 or 60 or 70: return null;
                    default: reader.Skip(type); break;
                }
            }
            if (!reader.Finished || !initialized || !enabled || start < 0 || start >= TimeSpan.TicksPerDay ||
                end < 0 || end >= TimeSpan.TicksPerDay || start == end || repeat > 2) return null;
            if (profile is not ("" or "Microsoft.QuietHoursProfile.PriorityOnly" or "Microsoft.QuietHoursProfile.AlarmsOnly")) return null;
            return new(TimeSpan.FromTicks(start), TimeSpan.FromTicks(end), repeat);
        }
        catch (Exception error) when (error is InvalidDataException or OverflowException) { return null; }
    }

    private ref struct RuleReader(ReadOnlySpan<byte> value)
    {
        private ReadOnlySpan<byte> remaining = value;
        internal bool Finished => remaining.IsEmpty;
        private byte TakeByte() => Take(1)[0];
        private ReadOnlySpan<byte> Take(int count)
        {
            if (count < 0 || count > remaining.Length) throw new InvalidDataException();
            var head = remaining[..count];
            remaining = remaining[count..];
            return head;
        }
        internal bool ReadField(out int id, out int type)
        {
            int header = TakeByte();
            type = header & 31;
            int encodedId = header >> 5;
            id = encodedId switch
            {
                6 => TakeByte(),
                7 => System.Buffers.Binary.BinaryPrimitives.ReadUInt16LittleEndian(Take(2)),
                _ => encodedId
            };
            return header != 0;
        }
        internal bool ReadBoolean()
        {
            var value = TakeByte();
            if (value > 1) throw new InvalidDataException();
            return value == 1;
        }
        internal ulong ReadVariable()
        {
            ulong value = 0;
            for (int shift = 0; shift < 64; shift += 7)
            {
                byte part = TakeByte();
                if (shift == 63 && part > 1) throw new InvalidDataException();
                value |= (ulong)(part & 127) << shift;
                if ((part & 128) == 0) return value;
            }
            throw new InvalidDataException();
        }
        internal long ReadSigned()
        {
            ulong value = ReadVariable();
            return (long)(value >> 1) ^ -(long)(value & 1);
        }
        internal string ReadWideString() => Encoding.Unicode.GetString(Take(checked((int)ReadVariable() * 2)));
        internal void Skip(int type, int depth = 0)
        {
            switch (type)
            {
                case 2 or 3 or 14: TakeByte(); break;
                case 4 or 5 or 6 or 15 or 16 or 17: ReadVariable(); break;
                case 7: Take(4); break;
                case 8: Take(8); break;
                case 9: Take(checked((int)ReadVariable())); break;
                case 18: Take(checked((int)ReadVariable() * 2)); break;
                case 10 when depth < 3:
                    while (ReadField(out _, out int nested)) Skip(nested, depth + 1);
                    break;
                default: throw new InvalidDataException();
            }
        }
    }
}

internal sealed class WindowsQuietHours : IDisposable
{
    private const string Cache = @"Software\Microsoft\Windows\CurrentVersion\CloudStore\Store\Cache\DefaultAccount";
    private const string Schedule = @"$quietmomentscheduled$windows.data.notifications.quietmoment";
    private const uint NotifyName = 1, NotifyValue = 4, ThreadAgnostic = 0x10000000;
    private readonly Dispatcher dispatcher;
    private readonly Action<bool> changed;
    private readonly DispatcherTimer boundary;
    private readonly EventWaitHandle signal = new(false, EventResetMode.ManualReset);
    private RegisteredWaitHandle? wait;
    private RegistryKey? watched;
    private WindowsQuietHoursRule? rule;
    private int pending;
    private volatile bool disposed;
    internal bool Active { get; private set; }

    internal WindowsQuietHours(Dispatcher dispatcher, Action<bool> changed)
    {
        this.dispatcher = dispatcher;
        this.changed = changed;
        boundary = new DispatcherTimer(DispatcherPriority.Normal, dispatcher);
        boundary.Tick += (_, _) => ApplyClock(notify: true);
        Reload(notify: false);
        try
        {
            SystemEvents.TimeChanged += TimeChanged;
            SystemEvents.PowerModeChanged += PowerChanged;
        }
        catch (InvalidOperationException) { }
    }

    internal static WindowsQuietHoursRule? Read()
    {
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(Cache + "\\" + Schedule + @"\Current", writable: false);
            return key?.GetValue("Data") is byte[] data ? WindowsQuietHoursRule.Decode(data) : null;
        }
        catch (Exception error) when (error is IOException or SecurityException or UnauthorizedAccessException) { return null; }
    }

    private void Reload(bool notify)
    {
        wait?.Unregister(null);
        wait = null;
        watched?.Dispose();
        watched = null;
        signal.Reset();
        try
        {
            watched = Registry.CurrentUser.OpenSubKey(Cache + "\\" + Schedule, writable: false);
            bool subtree = watched is not null;
            watched ??= Registry.CurrentUser.OpenSubKey(Cache, writable: false);
            if (watched is not null && RegNotifyChangeKeyValue(watched.Handle, subtree,
                NotifyName | (subtree ? NotifyValue : 0) | ThreadAgnostic, signal.SafeWaitHandle, true) == 0)
                wait = ThreadPool.RegisterWaitForSingleObject(signal, (_, _) => QueueReload(), null,
                    Timeout.Infinite, executeOnlyOnce: true);
        }
        catch (Exception error) when (error is IOException or SecurityException or UnauthorizedAccessException) { }
        rule = Read();
        ApplyClock(notify);
    }

    private void QueueReload()
    {
        if (disposed || dispatcher.HasShutdownStarted || Interlocked.Exchange(ref pending, 1) != 0) return;
        dispatcher.BeginInvoke(DispatcherPriority.Normal, new Action(() =>
        {
            Interlocked.Exchange(ref pending, 0);
            if (!disposed) Reload(notify: true);
        }));
    }

    private void TimeChanged(object? sender, EventArgs args) => QueueReload();
    private void PowerChanged(object? sender, PowerModeChangedEventArgs args)
    {
        if (args.Mode == PowerModes.Resume) QueueReload();
    }

    private void ApplyClock(bool notify)
    {
        boundary.Stop();
        var now = DateTime.Now;
        bool active = rule?.InEffect(now) == true;
        bool updated = active != Active;
        Active = active;
        if (rule?.NextBoundary(now) is { } next)
        {
            var delay = next.ToUniversalTime() - now.ToUniversalTime();
            boundary.Interval = delay > TimeSpan.FromMilliseconds(100) ? delay : TimeSpan.FromMilliseconds(100);
            boundary.Start();
        }
        if (updated && notify) changed(active);
    }

    public void Dispose()
    {
        if (disposed) return;
        disposed = true;
        boundary.Stop();
        SystemEvents.TimeChanged -= TimeChanged;
        SystemEvents.PowerModeChanged -= PowerChanged;
        wait?.Unregister(null);
        watched?.Dispose();
        signal.Dispose();
    }

    [DllImport("advapi32.dll")]
    private static extern int RegNotifyChangeKeyValue(SafeRegistryHandle key, bool watchSubtree, uint filter,
        SafeWaitHandle change, bool asynchronous);
}
