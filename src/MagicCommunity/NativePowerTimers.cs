using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows.Threading;

namespace MagicCommunity;

// The adapter owns active timers. Closing a popup discards only its draft.
// This timer arms for the nearest deadline and is stopped when no action is pending.
internal sealed class NativePowerTimers : IDisposable
{
    internal const int MaxHistory = 3;
    private const int MaxMinutes = 23 * 60 + 59;
    private static readonly string[] Actions = ["lock", "sleep", "restart", "shutdown"];

    private sealed record Scheduled(int Minutes, long Deadline);
    private readonly Dispatcher dispatcher;
    private readonly DispatcherTimer timer;
    private readonly Action<string[]> execute;
    private readonly Func<long> clock;
    private readonly string path;
    private readonly Dictionary<string, Scheduled> scheduled = new(StringComparer.Ordinal);
    private Dictionary<string, int[]>? history;
    private bool disposed;

    internal NativePowerTimers(string directory, Dispatcher dispatcher, Action<string[]> execute, Func<long>? clock = null)
    {
        path = Path.Combine(directory, "power-timer-history.json");
        this.dispatcher = dispatcher;
        this.execute = execute;
        this.clock = clock ?? AwakeMilliseconds;
        timer = new DispatcherTimer(DispatcherPriority.Normal, dispatcher);
        timer.Tick += OnTick;
    }

    internal static bool Supports(string action) => action is "lock" or "sleep" or "restart" or "shutdown";

    internal void AttachPanel(NativeSystemPanel panel)
    {
        foreach (string action in Actions)
            panel.Commands.Add("power-timer:" + action, NativeSystemPanel.Local("power-timer", new { action }));
        panel.Data["powerTimers"] = JsonSerializer.SerializeToNode(Snapshot());
    }

    internal Dictionary<string, object> Snapshot()
    {
        dispatcher.VerifyAccess();
        history ??= ReadHistory();
        return Actions.ToDictionary(action => action, action =>
        {
            var job = scheduled.GetValueOrDefault(action);
            return (object)new { deadline = job?.Deadline ?? 0, minutes = job?.Minutes ?? 0, history = history.GetValueOrDefault(action) ?? [] };
        }, StringComparer.Ordinal);
    }

    internal void Change(string action, string change, int minutes)
    {
        dispatcher.VerifyAccess();
        ObjectDisposedException.ThrowIf(disposed, this);
        if (!Supports(action)) throw new InvalidDataException("未提供此定时操作。");
        switch (change)
        {
            case "start":
                if (minutes is < 1 or > MaxMinutes) throw new InvalidDataException("请设置 1 分钟到 23 小时 59 分钟以内的定时。");
                if (scheduled.ContainsKey(action)) return;
                UpdateHistory(action, minutes, true);
                long now = clock();
                // A manual lock/sleep request has its own deadline regardless
                // of the user's Windows inactivity policy or input activity.
                scheduled.Add(action, new(minutes, now + minutes * 60_000L));
                ArmNext(now);
                break;
            case "cancel":
                if (scheduled.Remove(action)) ArmNext(clock());
                break;
            case "forget":
                if (minutes is < 1 or > MaxMinutes) throw new InvalidDataException("历史设定的时间无效。");
                UpdateHistory(action, minutes, false);
                break;
            default: throw new InvalidDataException("定时命令无效。");
        }
    }

    private Dictionary<string, int[]> ReadHistory()
    {
        try
        {
            using var input = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
            if (input.Length > 4096) return new(StringComparer.Ordinal);
            var saved = JsonSerializer.Deserialize<Dictionary<string, int[]>>(input);
            return saved is null ? new(StringComparer.Ordinal) : saved
                .Where(item => Supports(item.Key) && item.Value is not null)
                .ToDictionary(item => item.Key, item => item.Value.Where(n => n is > 0 and <= MaxMinutes).Distinct().Take(MaxHistory).ToArray(),
                    StringComparer.Ordinal);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        {
            return new(StringComparer.Ordinal);
        }
    }

    private void UpdateHistory(string action, int minutes, bool add)
    {
        history ??= ReadHistory();
        var old = history.GetValueOrDefault(action) ?? [];
        var entries = old.Where(value => value != minutes);
        var updated = (add ? entries.Prepend(minutes) : entries).Take(MaxHistory).ToArray();
        if (old.SequenceEqual(updated)) return;

        var next = new Dictionary<string, int[]>(history, StringComparer.Ordinal) { [action] = updated };
        StateStore.AtomicWrite(path, JsonSerializer.Serialize(next), null);
        history = next;
    }

    private void ArmNext(long now)
    {
        timer.Stop();
        if (scheduled.Count == 0) return;
        long next = scheduled.Values.Min(job => job.Deadline);
        timer.Interval = TimeSpan.FromMilliseconds(Math.Max(1, next - now));
        timer.Start();
    }

    private void OnTick(object? sender, EventArgs args) => RunDue();

    internal void RunDue()
    {
        dispatcher.VerifyAccess();
        if (disposed) return;
        long now = clock();
        var due = scheduled.Where(entry => entry.Value.Deadline <= now).OrderBy(entry => entry.Value.Deadline)
            .Select(entry => entry.Key).ToArray();
        foreach (string action in due) scheduled.Remove(action);
        ArmNext(now);
        if (due.Length != 0) execute(due);
    }

    public void Dispose()
    {
        dispatcher.VerifyAccess();
        if (disposed) return;
        disposed = true;
        timer.Stop();
        timer.Tick -= OnTick;
        scheduled.Clear();
    }

    // Use the same Windows awake clock as the native countdown badges.
    private static long AwakeMilliseconds()
    {
        QueryUnbiasedInterruptTime(out ulong time);
        return (long)(time / 10_000);
    }

    [DllImport("kernel32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool QueryUnbiasedInterruptTime(out ulong unbiasedTime);
}
