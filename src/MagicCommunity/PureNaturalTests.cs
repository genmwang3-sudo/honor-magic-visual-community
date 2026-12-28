using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace MagicCommunity;

internal static class PureNaturalTests
{
    public static object Run(string root)
    {
        string folder = Path.Combine(root, "evidence", "preview", "pure-natural-" + DateTime.UtcNow.ToString("yyyyMMdd-HHmmss-fff"));
        Directory.CreateDirectory(folder);
        var checks = new List<string>();
        var logs = new List<object>();
        long now = 1_000_000L;
        long workingSet = 200L * 1024 * 1024;
        bool lowPower = false;
        bool trimOk = true;
        int collect = 0;
        int trim = 0;
        void Check(string name, Action test) { test(); checks.Add(name); }
        void Expect(bool value, string text) { if (!value) throw new InvalidOperationException(text); }
        using var engine = PureNaturalEngine.ForTest(true, () => workingSet, () => now, () => lowPower,
            () => collect++, () => { trim++; return trimOk; }, (name, value) => logs.Add(new { name, value }));

        Check("threshold-trims-and-calls-strategy", () =>
        {
            var result = engine.TrimIfNeeded(PureNaturalEngine.StartupThresholdBytes, "startup");
            Expect(result.Trimmed && result.Succeeded && result.Reason == "trimmed", "threshold trim failed");
            Expect(collect == 1 && trim == 1 && engine.TrimCount == 1, "trim strategy not invoked once");
        });
        Check("minimum-interval-is-enforced", () =>
        {
            now += 1_000;
            var result = engine.TrimIfNeeded(PureNaturalEngine.StartupThresholdBytes, "startup");
            Expect(!result.Trimmed && result.Reason == "interval", "minimum interval ignored");
            Expect(collect == 1 && trim == 1, "interval trim unexpectedly invoked strategy");
        });
        Check("below-threshold-is-preserved", () =>
        {
            now += PureNaturalEngine.MinimumIntervalMs;
            workingSet = 10L * 1024 * 1024;
            var result = engine.TrimIfNeeded(PureNaturalEngine.StartupThresholdBytes, "startup");
            Expect(!result.Trimmed && result.Reason == "below-threshold", "below-threshold trim accepted");
        });
        Check("battery-saver-defers-trim", () =>
        {
            now += PureNaturalEngine.MinimumIntervalMs;
            workingSet = 200L * 1024 * 1024;
            lowPower = true;
            var result = engine.TrimIfNeeded(PureNaturalEngine.StartupThresholdBytes, "startup");
            Expect(!result.Trimmed && result.Reason == "battery-saver", "battery saver trim accepted");
            lowPower = false;
        });
        Check("api-failure-does-not-advance-schedule", () =>
        {
            now += PureNaturalEngine.MinimumIntervalMs;
            trimOk = false;
            var result = engine.TrimIfNeeded(PureNaturalEngine.PeriodicThresholdBytes, "periodic");
            Expect(result.Trimmed && !result.Succeeded && result.Reason == "api-failed", "API failure misreported");
            Expect(engine.TrimCount == 1, "failed trim incremented success count");
        });
        Check("retry-after-api-failure-succeeds", () =>
        {
            now += PureNaturalEngine.MinimumIntervalMs;
            trimOk = true;
            var result = engine.TrimIfNeeded(PureNaturalEngine.InteractionThresholdBytes, "interaction");
            Expect(result.Trimmed && result.Succeeded && engine.TrimCount == 2, "retry did not recover");
            Expect(collect == 3 && trim == 3, "strategy call count mismatch");
        });
        Check("disabled-engine-never-calls-strategy", () =>
        {
            using var disabled = PureNaturalEngine.ForTest(false, () => workingSet, () => now, () => false,
                () => collect++, () => { trim++; return true; }, (name, value) => logs.Add(new { name, value }));
            var result = disabled.TrimIfNeeded(PureNaturalEngine.StartupThresholdBytes, "startup");
            Expect(!result.Trimmed && result.Reason == "disabled", "disabled engine accepted trim");
            Expect(collect == 3 && trim == 3, "disabled engine invoked strategy");
        });
        Check("win32-working-set-api-is-available", () =>
        {
            Expect(PureNaturalEngine.TrimCurrentProcess(), "EmptyWorkingSet and SetProcessWorkingSetSize both failed");
        });
        Check("preference-default-is-enabled", () =>
        {
            Expect(new CommunityPreferences().WorkingSetTrim, "working-set trim preference default changed");
        });
        Check("evaluation-receipts-are-bounded", () =>
        {
            Expect(logs.Count == 7, "unexpected diagnostic count");
            Expect(PureNaturalEngine.StartupThresholdBytes < PureNaturalEngine.InteractionThresholdBytes &&
                PureNaturalEngine.InteractionThresholdBytes < PureNaturalEngine.PeriodicThresholdBytes,
                "threshold ordering changed");
        });
        string companionProbe = "";
        Check("fullscreen-defers-trim-like-battery-saver", () =>
        {
            int fullScreenTrims = 0;
            var events = new List<string>();
            using var gaming = PureNaturalEngine.ForTest(true, () => workingSet, () => now, () => false,
                () => { }, () => { fullScreenTrims++; return true; }, (name, _) => events.Add(name), fullscreen: () => true);
            var result = gaming.TrimIfNeeded(PureNaturalEngine.StartupThresholdBytes, "periodic");
            Expect(!result.Trimmed && result.Reason == "fullscreen", "full-screen trim accepted: " + result.Reason);
            Expect(fullScreenTrims == 0 && events.SequenceEqual(["pure_natural_skip"]), "full-screen trim touched the strategy");
            // Battery saver keeps precedence, the same order the scheduler skips in.
            Expect(PureNaturalEngine.Evaluate(200, long.MaxValue, 0, true, true, true).Reason == "battery-saver", "reason precedence changed");
        });
        Check("companions-follow-only-a-successful-own-trim", () =>
        {
            int trims = 0, companionCalls = 0;
            bool ok = false, busy = false;
            var events = new List<string>();
            using var engine = PureNaturalEngine.ForTest(true, () => workingSet, () => long.MaxValue, () => false, () => { },
                () => { trims++; return ok; }, (name, value) => events.Add(name + ":" + System.Text.Json.JsonSerializer.Serialize(value)),
                fullscreen: () => busy, trimCompanions: () => { companionCalls++; return new CompanionTrim(2, 1); });
            busy = true;
            engine.TrimIfNeeded(0, "periodic");
            busy = false;
            engine.TrimIfNeeded(0, "startup");
            Expect(trims == 1 && companionCalls == 0, "companions trimmed without a successful own trim: " + companionCalls);
            // AppController.Log keeps the anonymous members' names, so the receipt is PascalCase here.
            Expect(events[1].Contains("\"Reason\":\"api-failed\"") && events[1].Contains("\"childrenTrimmed\":0"), "failed trim log differs: " + events[1]);
            ok = true;
            engine.TrimIfNeeded(0, "interaction");
            Expect(companionCalls == 1 && events[2].Contains("\"Reason\":\"trimmed\"") && events[2].Contains("\"childrenTrimmed\":2") &&
                events[2].Contains("\"explorerTrimmed\":1"), "companion counts not logged: " + events[2]);
            var interval = engine.TrimIfNeeded(0, "periodic");
            Expect(interval.Reason == "interval" && companionCalls == 1, "interval skip still trimmed companions");
            using var fragile = PureNaturalEngine.ForTest(true, () => workingSet, () => long.MaxValue, () => false, () => { },
                () => true, (name, value) => events.Add(name + ":" + System.Text.Json.JsonSerializer.Serialize(value)),
                trimCompanions: () => throw new IOException("companions unavailable"));
            var result = fragile.TrimIfNeeded(0, "startup");
            Expect(result.Succeeded && events.Count(e => e.StartsWith("pure_natural_companions_failed:")) == 1, "companion failure escaped or was not logged: " + string.Join(" | ", events));
        });
        Check("win32-companion-primitives-are-safe-here", () =>
        {
            // Only this test process is trimmed; explorer is read, never touched.
            Expect(PureNaturalNative.TrimProcess(Environment.ProcessId), "EmptyWorkingSet on the test process failed");
            Expect(PureNaturalNative.ForegroundProcessId() >= 0, "foreground pid is negative");
            var watch = System.Diagnostics.Stopwatch.StartNew();
            var explorers = PureNaturalNative.CurrentSessionExplorers();
            watch.Stop();
            int session = System.Diagnostics.Process.GetCurrentProcess().SessionId;
            foreach (int pid in explorers)
            {
                using var process = System.Diagnostics.Process.GetProcessById(pid);
                Expect(process.ProcessName == "explorer" && process.SessionId == session, "foreign process returned: " + pid);
            }
            companionProbe = $"{explorers.Count} explorer(s) in {watch.ElapsedMilliseconds} ms, fullscreen busy={PureNaturalNative.IsFullscreenBusy()}";
        });
        Check("fullscreen-gate-follows-the-native-rule", () =>
        {
            // CoversMonitor is the ±2 px rule of NativeTrueFullscreen in the renderer, applied to the client
            // area: a titled window sized past the monitor is short by its title bar and is no game.
            var monitor = new PureNaturalNative.NativeRect { Left = 0, Top = 0, Right = 2560, Bottom = 1600 };
            PureNaturalNative.NativeRect Area(int left, int top, int right, int bottom) => new() { Left = left, Top = top, Right = right, Bottom = bottom };
            Expect(PureNaturalNative.CoversMonitor(Area(0, 0, 2560, 1600), monitor, false), "borderless window on the monitor rejected");
            Expect(PureNaturalNative.CoversMonitor(Area(2, 2, 2558, 1598), monitor, false), "2 px inset rejected");
            Expect(!PureNaturalNative.CoversMonitor(Area(3, 0, 2560, 1600), monitor, false), "3 px inset accepted");
            Expect(!PureNaturalNative.CoversMonitor(Area(0, 31, 2560, 1600), monitor, false), "client area short by a title bar accepted");
            Expect(!PureNaturalNative.CoversMonitor(Area(100, 100, 2660, 1700), monitor, false), "window offset from the monitor accepted");
            Expect(!PureNaturalNative.CoversMonitor(Area(0, 0, 2560, 1600), monitor, true), "maximized window with a frame accepted");
            var secondary = Area(2560, 0, 5120, 1600);
            Expect(PureNaturalNative.CoversMonitor(secondary, secondary, false), "full-screen window on the secondary monitor rejected");
        });
        Check("child-snapshot-lists-a-real-direct-child", () =>
        {
            // The old field layout read the thread count as the parent pid, so every owned-child
            // feature silently saw nothing. One short-lived own child proves the real snapshot.
            var start = new System.Diagnostics.ProcessStartInfo("cmd.exe", "/c ping -n 4 127.0.0.1") { CreateNoWindow = true, UseShellExecute = false };
            using var child = System.Diagnostics.Process.Start(start)!;
            try
            {
                var children = PureNaturalNative.Children(Environment.ProcessId);
                Expect(children.Contains(child.Id), "direct child not listed: [" + string.Join(",", children) + "]");
            }
            finally { if (!child.HasExited) child.Kill(entireProcessTree: true); }
        });
        return new
        {
            version = AppController.Version,
            at = DateTimeOffset.Now,
            allPass = true,
            checks,
            testDirectory = folder,
            companionProbe,
            scope = "Owned policy and Win32 working-set API checks; no system memory-list command, no suspend, and no third-party process action beyond reading process names. One short-lived own child (cmd/ping) is started and ended for the snapshot check"
        };
    }
}
