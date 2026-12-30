using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Threading;

namespace MagicCommunity;

// P1/P2 automatic scheduling. Official MagicAnimation schedules only its own
// working-set trim; the system memory-list clean and process freeze are one-shot
// actions there. This module adds an opt-in timer for both, sharing the same
// native primitives as the diagnostics so behaviour cannot drift.
internal sealed class PureNaturalScheduler : IDisposable
{
    internal const string DisableVariable = "MAGICCOMMUNITY_DISABLE_PURE_NATURAL_SCHEDULE";
    internal const long Never = long.MinValue;

    private readonly PureNaturalPolicy policy;
    private readonly Func<long> now;
    private readonly Func<CleanResult> clean;
    private readonly Func<MemoryServiceReceipt?> serviceClean;
    private readonly Func<bool> lowPower;
    private readonly Func<bool> fullscreen;
    private readonly Func<IReadOnlyList<int>> children;
    private readonly Func<IReadOnlyList<int>> allChildren;
    private readonly Func<int, bool> suspend;
    private readonly Func<int, bool> resume;
    private readonly Func<int, bool> trim;
    private readonly Action<string, object> log;
    private readonly List<Timer> timers = [];
    private readonly HashSet<int> frozen = [];
    private readonly object oneShot = new();
    private Timer? takeover;
    private long lastClean = Never, lastFreeze = Never;
    // Process-wide: a manual clean must not overlap a scheduled one, whichever instance runs it.
    private static int cleaning;
    private int freezing, disposed;

    private PureNaturalScheduler(PureNaturalPolicy policy, Func<long> now, Func<CleanResult> clean,
        Func<IReadOnlyList<int>> children, Func<IReadOnlyList<int>> allChildren, Func<int, bool> suspend, Func<int, bool> resume,
        Func<int, bool> trim, Action<string, object> log,
        Func<MemoryServiceReceipt?> serviceClean, Func<bool> lowPower, Func<bool> fullscreen)
    {
        this.serviceClean = serviceClean;
        this.lowPower = lowPower;
        this.fullscreen = fullscreen;
        this.policy = policy;
        this.now = now;
        this.clean = clean;
        this.children = children;
        this.allChildren = allChildren;
        this.suspend = suspend;
        this.resume = resume;
        this.trim = trim;
        this.log = log;
    }

    internal static PureNaturalScheduler? Start(PureNaturalPolicy policy, Action<string, object> log,
        Func<long>? clock = null, Func<CleanResult>? clean = null, Func<IReadOnlyList<int>>? children = null,
        Func<int, bool>? suspend = null, Func<int, bool>? resume = null,
        Func<MemoryServiceReceipt?>? serviceClean = null, Func<bool>? lowPower = null, Func<bool>? fullscreen = null,
        Func<IReadOnlyList<int>>? allChildren = null, Func<int, bool>? trim = null)
    {
        bool disabled = Environment.GetEnvironmentVariable(DisableVariable) == "1";
        bool any = policy.SystemMemoryClean || policy.OwnedProcessFreeze;
        if (!any || disabled)
        {
            log("pure_natural_schedule", new { enabled = false, reason = disabled ? "environment-disabled" : "policy-disabled", policy.SystemMemoryClean, policy.OwnedProcessFreeze });
            return null;
        }
        var scheduler = new PureNaturalScheduler(policy, clock ?? (() => Environment.TickCount64),
            clean ?? PureNaturalNative.Clean,
            children ?? (() => PureNaturalNative.FreezableChildren(Environment.ProcessId)),
            allChildren ?? (() => PureNaturalNative.Children(Environment.ProcessId)),
            suspend ?? PureNaturalNative.Suspend,
            resume ?? PureNaturalNative.Resume,
            trim ?? PureNaturalNative.TrimProcess,
            log,
            serviceClean ?? ServiceClean,
            lowPower ?? (() => CommunityPreferences.Power().Saver),
            fullscreen ?? PureNaturalNative.IsFullscreenBusy);
        int parent = Environment.ProcessId;
        if (policy.SystemMemoryClean)
            scheduler.timers.Add(new Timer(_ => scheduler.CleanTick(), null, policy.SystemCleanIntervalMs, policy.SystemCleanIntervalMs));
        if (policy.OwnedProcessFreeze)
            scheduler.timers.Add(new Timer(_ => scheduler.FreezeTick(parent), null, policy.OwnedFreezeIntervalMs, policy.OwnedFreezeIntervalMs));
        log("pure_natural_schedule", new
        {
            enabled = true,
            systemClean = policy.SystemMemoryClean,
            systemCleanIntervalMs = policy.SystemCleanIntervalMs,
            ownedFreeze = policy.OwnedProcessFreeze,
            ownedFreezeIntervalMs = policy.OwnedFreezeIntervalMs,
            explicitPids = policy.FreezePids,
            memoryServiceInstalled = MemoryServiceClient.Installed(),
            memoryServiceHealthy = MemoryServiceClient.Installed() && MemoryServiceClient.Healthy()
        });
        return scheduler;
    }

    internal int FrozenCount { get { lock (frozen) return frozen.Count; } }

    // Prefer the LocalSystem service so the desktop keeps its normal token. Without the
    // service process a pipe connect would wait out its whole timeout, so fall back at once.
    private static MemoryServiceReceipt? ServiceClean() => MemoryServiceClient.Installed() ? MemoryServiceClient.Clean() : null;

    internal void CleanTick()
    {
        if (Volatile.Read(ref disposed) != 0) return;
        CleanOnce("schedule", true);
    }

    // Scheduled and manual cleans share this path. Returns null when the tick was
    // skipped, busy, disposed or failed; failures are logged, never thrown.
    internal CleanOutcome? CleanOnce(string trigger, bool scheduled, bool throttled = true)
    {
        if (Volatile.Read(ref disposed) != 0) return null;
        if (Interlocked.Exchange(ref cleaning, 1) != 0) return null;
        try
        {
            long tick = now();
            long previous = Interlocked.Read(ref lastClean);
            if (throttled && scheduled && previous != Never && tick - previous < policy.SystemCleanIntervalMs) return null;
            // Battery-saver and full-screen avoidance protect the timer only: a manual request is the user's own choice.
            if (scheduled && lowPower())
            {
                log("pure_natural_clean_skip", new { trigger, reason = "battery-saver" });
                return null;
            }
            if (scheduled && fullscreen())
            {
                log("pure_natural_clean_skip", new { trigger, reason = "fullscreen" });
                return null;
            }
            var serviced = serviceClean();
            var outcome = serviced is { } receipt ? Outcome(receipt) : Outcome(clean());
            Interlocked.Exchange(ref lastClean, tick);
            log("pure_natural_clean", new
            {
                trigger,
                source = outcome.Source,
                purgeStatus = Hex(outcome.PurgeStatus),
                emptyWorkingSetsStatus = Hex(outcome.EmptyWorkingSetsStatus),
                availableDeltaBytes = outcome.AvailableDeltaBytes,
                privilegeNotHeld = outcome.PrivilegeNotHeld,
                effective = outcome.Effective
            });
            return outcome;
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            log("pure_natural_clean_failed", new { type = error.GetType().Name, message = error.Message });
            return null;
        }
        finally { Interlocked.Exchange(ref cleaning, 0); }
    }

    private static CleanOutcome Outcome(MemoryServiceReceipt r) =>
        new("service", r.AvailableDeltaBytes, r.Effective, r.PrivilegeNotHeld, r.PurgeStatus, r.EmptyStatus);

    private static CleanOutcome Outcome(CleanResult r) =>
        new("in-process", r.AvailableDeltaBytes, r.Effective, r.PrivilegeNotHeld, r.PurgeStatus, r.EmptyWorkingSetsStatus);

    // Manual clean from the settings page. It runs whether or not the timers are on and
    // ignores the interval, battery-saver and full-screen avoidance; the process-wide gate keeps
    // it from overlapping a scheduled clean.
    internal static CleanOutcome? CleanNow(Action<string, object> log, Func<long>? clock = null,
        Func<CleanResult>? clean = null, Func<MemoryServiceReceipt?>? serviceClean = null, Func<bool>? lowPower = null)
    {
        var one = new PureNaturalScheduler(new PureNaturalPolicy(), clock ?? (() => Environment.TickCount64),
            clean ?? PureNaturalNative.Clean, () => [], () => [], _ => true, _ => true, _ => true, log,
            serviceClean ?? ServiceClean, lowPower ?? (() => CommunityPreferences.Power().Saver), PureNaturalNative.IsFullscreenBusy);
        var outcome = one.CleanOnce("manual", false);
        // Without the service a normal token cannot purge the system lists, so at least trim the own working set.
        if (outcome is { Source: "in-process" })
            log("pure_natural_clean_own_trim", new { trigger = "manual", succeeded = PureNaturalEngine.TrimCurrentProcess() });
        return outcome;
    }

    // Only direct children of this process are frozen; explicit PIDs must also
    // be present in that child list, so a policy file cannot target user apps.
    internal void FreezeTick(int parentPid)
    {
        if (Volatile.Read(ref disposed) != 0) return;
        if (Interlocked.Exchange(ref freezing, 1) != 0) return;
        try
        {
            long tick = now();
            long previous = Interlocked.Read(ref lastFreeze);
            if (previous != Never && tick - previous < policy.OwnedFreezeIntervalMs) return;
            if (lowPower())
            {
                log("pure_natural_freeze_skip", new { trigger = "schedule", reason = "battery-saver" });
                return;
            }
            if (fullscreen())
            {
                log("pure_natural_freeze_skip", new { trigger = "schedule", reason = "fullscreen" });
                return;
            }
            var owned = new HashSet<int>(children());
            var chosen = new List<int>();
            foreach (int pid in policy.FreezePids)
                if (owned.Contains(pid)) chosen.Add(pid);
            foreach (int pid in owned)
                if (!chosen.Contains(pid)) chosen.Add(pid);
            int suspended = 0;
            lock (frozen)
            {
                foreach (int pid in chosen)
                {
                    if (frozen.Contains(pid)) continue;
                    if (suspend(pid)) { frozen.Add(pid); suspended++; }
                }
            }
            int trimmed = 0;
            foreach (int pid in allChildren())
            {
                bool isFrozen;
                lock (frozen) isFrozen = frozen.Contains(pid);
                if (!isFrozen && trim(pid)) trimmed++;
            }
            Interlocked.Exchange(ref lastFreeze, tick);
            log("pure_natural_freeze", new { trigger = "schedule", owned = owned.Count, suspended, trimmed, frozen = FrozenCount, explicitPids = policy.FreezePids });
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            log("pure_natural_freeze_failed", new { type = error.GetType().Name, message = error.Message });
        }
        finally { Interlocked.Exchange(ref freezing, 0); }
    }

    // One extra clean shortly after a desktop takeover, for users who turned the timer on. It
    // keeps the battery-saver and full-screen avoidance but not the interval throttle: the
    // periodic timer would otherwise swallow it whenever a clean ran within the last interval.
    // Arming again replaces a pending clean; Dispose drops it.
    internal void ScheduleOneShotClean(int delayMs = 30_000)
    {
        lock (oneShot)
        {
            if (Volatile.Read(ref disposed) != 0 || !policy.SystemMemoryClean) return;
            takeover?.Dispose();
            int delay = Math.Max(0, delayMs);
            takeover = new Timer(_ => CleanOnce("desktop-takeover", true, throttled: false), null, delay, Timeout.Infinite);
            log("pure_natural_clean_scheduled", new { trigger = "desktop-takeover", delayMs = delay });
        }
    }

    public void Dispose()
    {
        if (Interlocked.Exchange(ref disposed, 1) != 0) return;
        lock (oneShot) { takeover?.Dispose(); takeover = null; }
        foreach (var timer in timers) timer.Dispose();
        timers.Clear();
        int resumed = 0;
        lock (frozen)
        {
            foreach (int pid in frozen)
                if (resume(pid)) resumed++;
            frozen.Clear();
        }
        log("pure_natural_schedule_stopped", new { resumed, frozen = FrozenCount });
    }

    private static string Hex(int value) => "0x" + ((uint)value).ToString("X8");
}

internal readonly record struct CleanOutcome(string Source, long AvailableDeltaBytes, bool Effective, bool PrivilegeNotHeld,
    int PurgeStatus, int EmptyWorkingSetsStatus)
{
    // Inline feedback for the settings page; no dialog interrupts the user.
    internal string Summary => Effective
        ? AvailableDeltaBytes >= 1048576 ? $"已释放 {AvailableDeltaBytes >> 20} MB" : "已清理"
        : PrivilegeNotHeld ? "需要管理员权限或安装内存服务" : "清理未生效";
}

// Owns the live scheduler so the settings page can apply a policy change without a
// restart. Start() may touch the service pipe, so Reload always runs off the caller's
// thread, and reloads never overlap each other or Dispose.
internal sealed class PureNaturalSchedule : IDisposable
{
    private readonly string root;
    private readonly Action<string, object> log;
    private readonly object gate = new();
    private PureNaturalScheduler? current;
    private bool disposed;

    internal PureNaturalSchedule(string root, Action<string, object> log)
    {
        this.root = root;
        this.log = log;
        current = PureNaturalScheduler.Start(PureNaturalConfig.Load(root), log);
    }

    internal PureNaturalScheduler? Current { get { lock (gate) return current; } }

    // Armed from StartDesktop. Reload replaces the live scheduler, so a takeover clean that is
    // still pending when the policy changes is dropped with the scheduler that was armed.
    internal void RequestDesktopTakeoverClean(int delayMs = 30_000) => Current?.ScheduleOneShotClean(delayMs);

    // Re-reads data/pure-natural.json and restarts the timers from it. A failure is
    // logged rather than thrown because the caller is the settings UI; the timers then
    // stay off until the file is fixed and reloaded.
    internal Task Reload() => Task.Run(() =>
    {
        lock (gate)
        {
            if (disposed) return;
            current?.Dispose();
            current = null;
            try { current = PureNaturalScheduler.Start(PureNaturalConfig.Load(root), log); }
            catch (Exception error) when (error is not OutOfMemoryException)
            {
                log("pure_natural_schedule_reload_failed", new { type = error.GetType().Name, message = error.Message });
            }
        }
    });

    public void Dispose()
    {
        lock (gate)
        {
            disposed = true;
            current?.Dispose();
            current = null;
        }
    }
}
