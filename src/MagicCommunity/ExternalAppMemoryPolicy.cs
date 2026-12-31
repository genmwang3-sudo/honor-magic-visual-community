namespace MagicCommunity;

internal sealed record ExternalMemoryTarget(int Pid, long Created, string Image, long Window, bool Minimized, bool Focused);
internal readonly record struct ExternalMemorySample(ulong Cpu, ulong Io, ulong WorkingSet, ulong PrivateBytes, uint Faults);

// A finite, event-driven set of minimized applications. A background episode is
// consumed on success AND failure. No periodic sweeping or child-process walk.
internal sealed class ExternalAppMemoryPolicy
{
    internal const long IdleMs = 600_000, PressureIdleMs = 120_000, ProbeMs = 2_000, BackoffMs = 900_000;
    internal const ulong MinimumWorkingSet = 96UL * 1024 * 1024;
    private sealed class Entry(ExternalMemoryTarget target, long since)
    {
        internal ExternalMemoryTarget Target = target;
        internal long Since = since, Retry;
        internal bool Consumed;
    }
    private readonly Dictionary<(int,long), Entry> entries = [];
    private readonly Dictionary<(int,long),long> attempts = [];
    internal bool Enabled { get; private set; } = true;
    internal int Count => entries.Count;
    internal int PendingCount=>entries.Values.Count(e=>!e.Consumed);
    internal void SetEnabled(bool enabled) { if (Enabled == enabled) return; Enabled = enabled; entries.Clear(); attempts.Clear(); }
    internal void Observe(IEnumerable<ExternalMemoryTarget> windows, long now)
    {
        if (!Enabled) return;
        foreach(var key in attempts.Where(x=>x.Value<=now).Select(x=>x.Key).ToArray())attempts.Remove(key);
        var groups = windows.Take(512).GroupBy(w => (w.Pid,w.Created)).ToArray();
        var live = new HashSet<(int,long)>();
        foreach (var group in groups) {
            if (group.Key.Pid <= 4 || group.Key.Created <= 0 || group.Any(w => !w.Minimized || w.Focused) ||
                group.Select(w => w.Image).Distinct(StringComparer.OrdinalIgnoreCase).Count() != 1) continue;
            live.Add(group.Key); var target = group.First();
            if (!entries.TryGetValue(group.Key, out var entry)) entries[group.Key] = new(target, now){Retry=attempts.GetValueOrDefault(group.Key)};
            else if (!StringComparer.OrdinalIgnoreCase.Equals(entry.Target.Image,target.Image)) entries.Remove(group.Key);
            else entry.Target = target;
        }
        foreach (var key in entries.Keys.Where(k => !live.Contains(k)).ToArray()) entries.Remove(key);
    }
    internal ExternalMemoryTarget? Next(long now, bool pressure) => !Enabled ? null : entries.Values
        .Where(e => !e.Consumed && now >= Math.Max(e.Since + (pressure ? PressureIdleMs : IdleMs), e.Retry))
        .OrderBy(e => e.Since).Select(e => e.Target).FirstOrDefault();
    internal long? Deadline(bool pressure) => !Enabled ? null : entries.Values.Where(e => !e.Consumed)
        .Select(e => (long?)Math.Max(e.Since + (pressure ? PressureIdleMs : IdleMs),e.Retry)).Min();
    internal bool Contains(ExternalMemoryTarget target) => Enabled && entries.TryGetValue((target.Pid,target.Created),out var e) &&
        !e.Consumed && e.Target.Window==target.Window && e.Target.Image.Equals(target.Image,StringComparison.OrdinalIgnoreCase);
    internal bool Tracks(int pid, long created) => Enabled && entries.ContainsKey((pid, created));
    internal void Consume(ExternalMemoryTarget target,long now) { if(entries.TryGetValue((target.Pid,target.Created),out var e)){e.Consumed=true;e.Retry=now+BackoffMs;if(attempts.Count<512||attempts.ContainsKey((target.Pid,target.Created)))attempts[(target.Pid,target.Created)]=e.Retry;} }
    internal static bool Quiet(ExternalMemorySample before, ExternalMemorySample after) => after.Cpu >= before.Cpu &&
        after.Cpu-before.Cpu <= 200_000 && before.Io==after.Io && after.WorkingSet>=MinimumWorkingSet;
}
