using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace MagicCommunity;

internal static class PureNaturalSchedulerTests
{
    public static object Run(string root)
    {
        string folder = Path.Combine(root, "evidence", "preview", "pure-natural-schedule-" + DateTime.UtcNow.ToString("yyyyMMdd-HHmmss-fff"));
        Directory.CreateDirectory(folder);
        var checks = new List<string>();
        var logs = new List<string>();
        void Check(string name, Action test) { test(); checks.Add(name); }
        void Expect(bool value, string text) { if (!value) throw new InvalidOperationException(text); }
        void Log(string name, object value) => logs.Add(name);

        Check("disabled-policy-does-not-start", () =>
        {
            var scheduler = PureNaturalScheduler.Start(new PureNaturalPolicy(), Log, () => 0L,
                () => throw new InvalidOperationException("clean must not run"),
                () => [], _ => throw new InvalidOperationException("suspend must not run"), _ => true);
            Expect(scheduler is null, "disabled policy started a scheduler");
        });
        Check("clean-interval-is-enforced", () =>
        {
            long now = 1_000_000L;
            int cleans = 0;
            var policy = new PureNaturalPolicy { SystemMemoryClean = true, SystemCleanIntervalMs = 60_000 };
            using var scheduler = PureNaturalScheduler.Start(policy, Log, () => now,
                () => { cleans++; return new CleanResult(true, new MemorySample(1, 100), new MemorySample(1, 200), [], 0, 0); },
                () => [], _ => true, _ => true, () => null, lowPower: () => false)!;
            scheduler.CleanTick();
            Expect(cleans == 1, "first scheduled clean skipped");
            scheduler.CleanTick();
            Expect(cleans == 1, "interval did not suppress a second clean");
            now += 60_000;
            scheduler.CleanTick();
            Expect(cleans == 2, "elapsed interval did not allow a clean");
        });
        Check("freeze-targets-owned-children-only", () =>
        {
            long now = 5_000_000L;
            var suspended = new List<int>();
            var policy = new PureNaturalPolicy { OwnedProcessFreeze = true, OwnedFreezeIntervalMs = 60_000, FreezePids = [999_999] };
            using var scheduler = PureNaturalScheduler.Start(policy, Log, () => now,
                () => new CleanResult(true, new MemorySample(1, 1), new MemorySample(1, 1), [], 0, 0),
                () => [4242, 4243], pid => { suspended.Add(pid); return true; }, _ => true,
                lowPower: () => false, fullscreen: () => false, allChildren: () => [])!;
            scheduler.FreezeTick(1);
            Expect(suspended.SequenceEqual([4242, 4243]), "explicit foreign pid was not filtered: " + string.Join(",", suspended));
            Expect(scheduler.FrozenCount == 2, "frozen count mismatch");
        });
        Check("dispose-resumes-every-frozen-process", () =>
        {
            long now = 9_000_000L;
            var resumed = new List<int>();
            var policy = new PureNaturalPolicy { OwnedProcessFreeze = true, OwnedFreezeIntervalMs = 60_000 };
            var scheduler = PureNaturalScheduler.Start(policy, Log, () => now,
                () => new CleanResult(true, new MemorySample(1, 1), new MemorySample(1, 1), [], 0, 0),
                () => [5150, 5151], _ => true, pid => { resumed.Add(pid); return true; },
                lowPower: () => false, fullscreen: () => false, allChildren: () => [])!;
            scheduler.FreezeTick(1);
            scheduler.Dispose();
            Expect(resumed.SequenceEqual([5150, 5151]), "dispose did not resume all: " + string.Join(",", resumed));
            Expect(scheduler.FrozenCount == 0, "frozen table not cleared");
        });
        Check("clean-failure-is-logged-not-thrown", () =>
        {
            long now = 0L;
            var policy = new PureNaturalPolicy { SystemMemoryClean = true, SystemCleanIntervalMs = 60_000 };
            using var scheduler = PureNaturalScheduler.Start(policy, Log, () => now,
                () => throw new IOException("boom"), () => [], _ => true, _ => true, () => null, lowPower: () => false)!;
            scheduler.CleanTick();
            Expect(logs.Contains("pure_natural_clean_failed"), "failure was not logged");
        });
        Check("battery-saver-skips-scheduled-clean", () =>
        {
            int before = logs.Count, cleans = 0, serviced = 0;
            var policy = new PureNaturalPolicy { SystemMemoryClean = true };
            using var scheduler = PureNaturalScheduler.Start(policy, Log, () => 0L,
                () => { cleans++; return new CleanResult(true, new MemorySample(1, 1), new MemorySample(1, 1), [], 0, 0); },
                () => [], _ => true, _ => true, () => { serviced++; return null; }, lowPower: () => true)!;
            scheduler.CleanTick();
            Expect(cleans == 0 && serviced == 0, "battery saver still cleaned: clean=" + cleans + " service=" + serviced);
            var own = logs.Skip(before).ToList();
            Expect(own.Contains("pure_natural_clean_skip") && !own.Contains("pure_natural_clean"), "skip/clean events differ: " + string.Join(",", own));
        });
        Check("service-clean-is-preferred", () =>
        {
            int cleans = 0, serviced = 0;
            var policy = new PureNaturalPolicy { SystemMemoryClean = true };
            using var scheduler = PureNaturalScheduler.Start(policy, Log, () => 0L,
                () => { cleans++; return new CleanResult(true, new MemorySample(1, 1), new MemorySample(1, 1), [], 0, 0); },
                () => [], _ => true, _ => true, () => { serviced++; return new MemoryServiceReceipt(true, 0, 0, true, 0, 100, 209715300); },
                lowPower: () => false)!;
            var outcome = scheduler.CleanOnce("manual", false);
            Expect(outcome is { Source: "service", AvailableDeltaBytes: 209715200, Effective: true, Summary: "已释放 200 MB" }, "service path was not used: " + outcome);
            Expect(serviced == 1 && cleans == 0, "in-process fallback ran although the service answered");
        });
        Check("manual-clean-ignores-interval-and-battery-saver", () =>
        {
            int before = logs.Count, cleans = 0, serviced = 0;
            int notHeld = PureNaturalNative.StatusPrivilegeNotHeld;
            var outcome = PureNaturalScheduler.CleanNow(Log, () => 0L,
                () => { cleans++; return new CleanResult(true, new MemorySample(1, 100), new MemorySample(1, 250), [], notHeld, notHeld); },
                () => { serviced++; return null; }, lowPower: () => true);
            Expect(outcome is { Source: "in-process", PrivilegeNotHeld: true, Effective: false, Summary: "需要管理员权限或安装内存服务" }, "manual clean did not fall back in-process: " + outcome);
            var own = logs.Skip(before).ToList();
            Expect(cleans == 1 && serviced == 1 && own.Contains("pure_natural_clean") && !own.Contains("pure_natural_clean_skip"), "manual clean was skipped by battery saver: " + string.Join(",", own));
            Expect(own.Contains("pure_natural_clean_own_trim"), "fallback own-process trim was not logged: " + string.Join(",", own));
        });
        Check("reload-restarts-from-the-policy-file", () =>
        {
            string home = Path.Combine(folder, "reload");
            PureNaturalConfig.Save(home, new PureNaturalPolicy { SystemMemoryClean = true });
            using var schedule = new PureNaturalSchedule(home, Log);
            Expect(schedule.Current is not null, "enabled policy did not start a scheduler");
            PureNaturalConfig.Save(home, new PureNaturalPolicy());
            schedule.Reload().GetAwaiter().GetResult();
            Expect(schedule.Current is null, "reload kept a scheduler for a disabled policy");
            PureNaturalConfig.Save(home, new PureNaturalPolicy { OwnedProcessFreeze = true });
            schedule.Reload().GetAwaiter().GetResult();
            Expect(schedule.Current is not null, "reload did not start a scheduler for an enabled policy");
            schedule.Dispose();
            schedule.Reload().GetAwaiter().GetResult();
            Expect(schedule.Current is null, "reload restarted a disposed schedule");
            Expect(!logs.Contains("pure_natural_schedule_reload_failed"), "reload failed: " + string.Join(",", logs));
        });
        Check("default-policy-keeps-automation-off", () =>
        {
            var policy = new PureNaturalPolicy();
            Expect(!policy.SystemMemoryClean && !policy.OwnedProcessFreeze, "automation default changed to on");
            PureNaturalConfig.Validate(policy);
        });
        Check("apply-mode-required-for-service-and-migration", () =>
        {
            var plan = PureNaturalConfig.Plan(folder, new PureNaturalPolicy { ServiceControls = true, DiskMigration = true });
            var serialized = System.Text.Json.JsonSerializer.Serialize(plan);
            Expect(serialized.Contains("\"execute\":false"), "dry-run plan claimed execute");
        });
        Check("fullscreen-skips-scheduled-clean-only", () =>
        {
            int cleans = 0;
            var events = new List<string>();
            void Trace(string name, object value) => events.Add(name + ":" + System.Text.Json.JsonSerializer.Serialize(value));
            using var scheduler = PureNaturalScheduler.Start(new PureNaturalPolicy { SystemMemoryClean = true }, Trace, () => 0L,
                () => { cleans++; return new CleanResult(true, new MemorySample(1, 1), new MemorySample(1, 1), [], 0, 0); },
                () => [], _ => true, _ => true, () => null, lowPower: () => false, fullscreen: () => true)!;
            scheduler.CleanTick();
            Expect(cleans == 0, "full-screen scheduled clean ran");
            Expect(events.Any(e => e.StartsWith("pure_natural_clean_skip:") && e.Contains("\"trigger\":\"schedule\"") && e.Contains("\"reason\":\"fullscreen\"")),
                "full-screen skip not logged: " + string.Join(" | ", events));
            Expect(scheduler.CleanOnce("manual", false) is { Source: "in-process" } && cleans == 1, "manual clean was blocked by full screen");
        });
        Check("takeover-clean-runs-once-and-ignores-the-interval", () =>
        {
            int cleans = 0;
            var events = new List<string>();
            using var fired = new ManualResetEventSlim();
            // CleanOnce logs after the clean itself, so the log line is the reliable "done" signal.
            using var scheduler = PureNaturalScheduler.Start(new PureNaturalPolicy { SystemMemoryClean = true },
                (name, value) =>
                {
                    events.Add(name + ":" + System.Text.Json.JsonSerializer.Serialize(value));
                    if (name == "pure_natural_clean" && events[^1].Contains("\"trigger\":\"desktop-takeover\"")) fired.Set();
                }, () => 0L,
                () => { cleans++; return new CleanResult(true, new MemorySample(1, 1), new MemorySample(1, 1), [], 0, 0); },
                () => [], _ => true, _ => true, () => null, lowPower: () => false, fullscreen: () => false)!;
            scheduler.CleanTick();
            scheduler.ScheduleOneShotClean(20);
            Expect(fired.Wait(TimeSpan.FromSeconds(5)), "takeover clean did not fire");
            Expect(cleans == 2 && events.Any(e => e.StartsWith("pure_natural_clean:") && e.Contains("\"trigger\":\"desktop-takeover\"")),
                "takeover clean not attributed: " + string.Join(" | ", events));
            Expect(events.Any(e => e.StartsWith("pure_natural_clean_scheduled:") && e.Contains("\"delayMs\":20")), "armed clean was not logged");
            Thread.Sleep(150);
            Expect(cleans == 2, "takeover clean repeated");
        });
        Check("takeover-clean-obeys-avoidance-and-needs-the-timer-on", () =>
        {
            int cleans = 0;
            var events = new List<string>();
            void Trace(string name, object value) => events.Add(name + ":" + System.Text.Json.JsonSerializer.Serialize(value));
            CleanResult Clean() { cleans++; return new CleanResult(true, new MemorySample(1, 1), new MemorySample(1, 1), [], 0, 0); }
            using (var busy = PureNaturalScheduler.Start(new PureNaturalPolicy { SystemMemoryClean = true }, Trace, () => 0L, Clean,
                () => [], _ => true, _ => true, () => null, lowPower: () => false, fullscreen: () => true)!)
            {
                busy.ScheduleOneShotClean(20);
                Thread.Sleep(300);
                Expect(cleans == 0 && events.Any(e => e.StartsWith("pure_natural_clean_skip:") && e.Contains("\"trigger\":\"desktop-takeover\"") && e.Contains("\"reason\":\"fullscreen\"")),
                    "full-screen takeover clean not skipped: " + string.Join(" | ", events));
            }
            events.Clear();
            using (var freezeOnly = PureNaturalScheduler.Start(new PureNaturalPolicy { OwnedProcessFreeze = true }, Trace, () => 0L, Clean,
                () => [], _ => true, _ => true, () => null, lowPower: () => false, fullscreen: () => false)!)
            {
                freezeOnly.ScheduleOneShotClean(20);
                Thread.Sleep(200);
                Expect(cleans == 0 && !events.Contains("pure_natural_clean_scheduled"), "freeze-only policy armed a takeover clean: " + string.Join(" | ", events));
            }
            var late = PureNaturalScheduler.Start(new PureNaturalPolicy { SystemMemoryClean = true }, Trace, () => 0L, Clean,
                () => [], _ => true, _ => true, () => null, lowPower: () => false, fullscreen: () => false)!;
            late.ScheduleOneShotClean(150);
            late.Dispose();
            late.ScheduleOneShotClean(20);
            Thread.Sleep(400);
            Expect(cleans == 0, "disposed scheduler still cleaned: " + cleans);
        });
        Check("freeze-skips-fullscreen-and-battery-saver", () =>
        {
            int suspended = 0, trimmed = 0;
            var events = new List<string>();
            void Trace(string name, object value) => events.Add(name + ":" + System.Text.Json.JsonSerializer.Serialize(value));
            var policy = new PureNaturalPolicy { OwnedProcessFreeze = true, OwnedFreezeIntervalMs = 60_000 };
            using (var fs = PureNaturalScheduler.Start(policy, Trace, () => 1_000L,
                () => new CleanResult(true, new MemorySample(1, 1), new MemorySample(1, 1), [], 0, 0),
                () => [1001], _ => { suspended++; return true; }, _ => true,
                lowPower: () => false, fullscreen: () => true, allChildren: () => [2001], trim: _ => { trimmed++; return true; })!)
            {
                fs.FreezeTick(1);
                Expect(suspended == 0 && trimmed == 0, "fullscreen freeze ran");
                Expect(events.Any(e => e.StartsWith("pure_natural_freeze_skip:") && e.Contains("\"reason\":\"fullscreen\"")),
                    "fullscreen freeze skip not logged: " + string.Join(" | ", events));
            }
            events.Clear();
            using (var saver = PureNaturalScheduler.Start(policy, Trace, () => 1_000L,
                () => new CleanResult(true, new MemorySample(1, 1), new MemorySample(1, 1), [], 0, 0),
                () => [1001], _ => { suspended++; return true; }, _ => true,
                lowPower: () => true, fullscreen: () => false, allChildren: () => [2001], trim: _ => { trimmed++; return true; })!)
            {
                saver.FreezeTick(1);
                Expect(suspended == 0 && trimmed == 0, "battery-saver freeze ran");
                Expect(events.Any(e => e.StartsWith("pure_natural_freeze_skip:") && e.Contains("\"reason\":\"battery-saver\"")),
                    "battery-saver freeze skip not logged: " + string.Join(" | ", events));
            }
        });
        Check("protected-runtime-processes-are-never-freezable", () =>
        {
            foreach (string image in new[]
            {
                "MagicSystemNative.exe", "MagicDesktopComposition.exe", "MagicDesktopGuard.exe",
                "MagicTaskbarGuard.exe", "MagicWindowAction.exe", "MagicMemoryService.exe",
                "MagicEarlyStartupService.exe", "MagicNotificationPermission.exe", "MagicNativeEntry.exe",
                "MagicMonitorPlugin.exe", "MagicAiQuotaPlugin.exe", "BiliDynamicCardService.exe",
                "node.exe", "conhost.exe", "", "   "
            })
                Expect(PureNaturalNative.IsProtectedFreezeProcess(image), "protected process not guarded: " + image);
            Expect(!PureNaturalNative.IsProtectedFreezeProcess("OptionalIdleHelper.exe"), "optional helper falsely protected");
            var suspended = new List<int>();
            var trimmed = new List<int>();
            var policy = new PureNaturalPolicy { OwnedProcessFreeze = true, OwnedFreezeIntervalMs = 60_000 };
            using var scheduler = PureNaturalScheduler.Start(policy, Log, () => 2_000L,
                () => new CleanResult(true, new MemorySample(1, 1), new MemorySample(1, 1), [], 0, 0),
                () => [3001], pid => { suspended.Add(pid); return true; }, _ => true,
                lowPower: () => false, fullscreen: () => false, allChildren: () => [3001, 4001, 4002],
                trim: pid => { trimmed.Add(pid); return true; })!;
            scheduler.FreezeTick(1);
            Expect(suspended.SequenceEqual([3001]), "unexpected suspend set: " + string.Join(",", suspended));
            Expect(trimmed.SequenceEqual([4001, 4002]), "unfrozen children should be trimmed only: " + string.Join(",", trimmed));
        });

        return new { version = AppController.Version, at = DateTimeOffset.Now, allPass = true, checks, testDirectory = folder, scope = "Injected clock and fakes; the only waits are the short takeover one-shot timers. No foreign process action. The manual check trims only the test process's own working set, and the reload check writes only its own policy fixture under the evidence folder." };
    }
}
