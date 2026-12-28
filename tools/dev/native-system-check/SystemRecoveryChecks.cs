using MagicCommunity;
using System.Text.Json;

internal static class SystemRecoveryChecks
{
    // Fully synthetic. Never touches a device, registry value, or UAC prompt.
    internal static async Task Run(string path)
    {
        var passed = new List<string>();
        void Check(string id, bool ok)
        {
            if (!ok) throw new InvalidOperationException(id);
            passed.Add(id);
        }

        var empty = JsonSerializer.SerializeToElement(new { });
        var stale = JsonSerializer.SerializeToElement(new { id = 123 });
        var state = new NativeSystemPresentationSession.Published(empty, empty,
            new Dictionary<string,JsonElement> { ["mixer"] = stale, ["microphone"] = stale, ["other"] = empty });
        var events = new List<string>();
        int mixer = 0, input = 0;
        Task<JsonElement> Request(string operation, object args, CancellationToken cancel, CancellationToken budget)
        {
            if (operation == "mixer-read")
            {
                if (++mixer <= 4) throw new NativeSystemRequestException("changed", NativeMediaEndpoints.DeviceInvalidated, operation);
            }
            else if (operation == "microphone-read")
            {
                if (++input == 2) throw new NativeSystemRequestException("muted", -1, operation);
            }
            else throw new InvalidOperationException("Unexpected device write");
            return Task.FromResult(empty);
        }

        var endpoints = new NativeMediaEndpoints(Request, (key, _) => events.Add(key));
        var first = (await endpoints.Read(state, default)).Providers;
        Check("one-retry-no-old-ids", mixer == 2 && input == 1 && !first.ContainsKey("mixer")
            && first["microphone"].GetRawText() == "{}" && state.Providers["mixer"].GetRawText() == stale.GetRawText());
        var second = await endpoints.Read(state, default);
        Check("both-down-no-retry-storm", mixer == 4 && input == 2 && second.Providers.Count == 1
            && second.Providers.ContainsKey("other") && events.Count == 2);
        Check("degraded-media-panel-builds", NativeSystemPanel.Build("@magic/media-popup", second).Data["rows"] != null);
        var restored = (await endpoints.Read(state, default)).Providers;
        Check("restore-on-next-read", restored.Count == 3 && events.Count(k => k == "media_endpoint_recovered") == 2);
        int once = 0;
        var race = new NativeMediaEndpoints((op, _, _, _) => ++once == 1 ?
            throw new NativeSystemRequestException("changed", NativeMediaEndpoints.DeviceInvalidated, op) :
            Task.FromResult(empty), (_, _) => { });
        Check("first-retry-recovered", (await race.Read(state, default)).Providers.ContainsKey("mixer") && once == 3);
        try { await endpoints.Read(state, new CancellationToken(true)); Check("cancel", false); }
        catch (OperationCanceledException) { Check("cancel-propagates", true); }
        var dead = new NativeMediaEndpoints((_, _, _, _) => throw new IOException(), (_, _) => { });
        try { await dead.Read(state, default); Check("transport", false); }
        catch (IOException) { Check("transport-propagates", true); }

        var theme = new NativeThemeChange();
        var intent = theme.Begin(true)!;
        Check("lock-both-directions", theme.Pending == true && theme.Begin(false) == null && theme.Begin(true) == null);
        NativeSystemPanel Display(bool? final) => NativeSystemPanel.Build("@magic/quick-settings", state,
            displayView:true, pendingTheme:theme.Pending, resolvedTheme:final);
        var preview = Display(false);
        var row = preview.Data["rows"]!.AsArray().Single(r => r!["id"]!.GetValue<string>() == "appearance-theme")!;
        Check("preview-not-grey-or-executable", row["active"]!.GetValue<bool>() && row["enabled"]!.GetValue<bool>() &&
            row["value"]!.GetValue<double>() == 1 && !preview.Commands.ContainsKey("appearance-theme"));
        var deadline = TimeSpan.FromSeconds(1);
        bool applied = false;
        var ok = await NativeThemeChange.Apply(intent, (value, _) => applied = value, () => applied, deadline, default);
        Check("verified-success", ok.Dark && ok.Problem == null && theme.End(intent) && theme.Pending == null);
        Check("unlocked", Display(true).Commands.ContainsKey("appearance-theme"));
        var next = theme.Begin(false)!;
        Check("late-completion-cannot-unlock-next", !theme.End(intent) && theme.Pending == false);
        var failed = await NativeThemeChange.Apply(next, (_, _) => throw new UnauthorizedAccessException(), () => true, deadline, default);
        Check("failure-rollback", failed.Dark && failed.Problem != null);
        var partial = await NativeThemeChange.Apply(next, (_, _) => throw new IOException(), () => false, deadline, default);
        Check("failure-after-effective-change", !partial.Dark && partial.Problem != null);
        var mismatch = await NativeThemeChange.Apply(next, (_, _) => { }, () => true, deadline, default);
        Check("external-change", mismatch.Dark && mismatch.Problem != null);
        var unknown = await NativeThemeChange.Apply(next, (_, _) => { }, () => null, deadline, default);
        Check("unreadable", unknown.Dark && unknown.Problem != null);
        using var unblock = new ManualResetEventSlim(false);
        var done = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        var timeout = await NativeThemeChange.Apply(next, (_, token) =>
        {
            unblock.Wait(TimeSpan.FromSeconds(3));
            done.TrySetResult(token.IsCancellationRequested);
        }, () => true, TimeSpan.FromMilliseconds(100), default);
        Check("stalled-worker-releases-ui", timeout.Dark && timeout.Problem?.Contains("超时") == true && theme.End(next));
        unblock.Set();
        Check("late-worker-cancelled", await done.Task.WaitAsync(TimeSpan.FromSeconds(2)));
        try { await NativeThemeChange.Apply(next, (_, _) => { }, () => true, deadline, new(true)); Check("stop", false); }
        catch (OperationCanceledException) { Check("stop-no-notice", true); }

        const ulong snapshot = 1UL<<52 | 1UL<<24 | 1UL<<20 | 1UL<<12 | 1UL<<4;
        int requests = 0, confirmations = 0, status = -3;
        bool login = true;
        var honor = new HonorPerformance(() => login, (op, _) =>
        {
            if (op != HonorPerformance.Query) throw new InvalidOperationException("No writes during authorization");
            requests++;
            return new(status, snapshot);
        });
        var denied = honor.Read();
        Check("no-inferred-mode-from-rejection", denied.Current == -1 && denied.Modes.Length == 0 &&
            denied.Action == HonorPerformance.Recovery.Authorize && confirmations == 0);
        NativeSystemPanel Power(HonorPerformance.State data) => NativeSystemPanel.Build("@magic/quick-settings",
            state, powerView:true, honorServices:login, honorMode:new(data, true, false));
        var power = Power(denied);
        Check("single-line-authorization", power.Commands["honor-mode"].Local == "honor-authorize" &&
            !power.Data.ToJsonString().Contains("honor-issue") && !power.Data.ToJsonString().Contains(denied.Issue));
        var declined = honor.AuthorizeRead(() => true, _ => { confirmations++; return false; });
        var manager = Power(declined);
        Check("cancel-keeps-manager", confirmations == 1 && manager.Commands["honor-mode"].Local == "honor-power" &&
            manager.Commands["honor-manager"].Local == "honor-power");
        var noAccess = honor.AuthorizeRead(() => true, _ => true);
        Check("no-prompt-loop-after-denial", noAccess.Action == HonorPerformance.Recovery.Manager);
        login = false;
        int before = requests;
        honor.AuthorizeRead(() => true, _ => { confirmations++; return true; });
        Check("no-signed-out-authorization", confirmations == 1 && requests == before &&
            !Power(denied).Commands.ContainsKey("honor-mode"));
        login = true;
        honor.AuthorizeRead(() => false, _ => { confirmations++; return true; });
        Check("no-stale-authorization", confirmations == 1 && requests == before);
        var bound = honor.AuthorizeRead(() => true, current =>
        {
            confirmations++;
            var collision = honor.AuthorizeRead(() => true, _ => { confirmations++; return true; });
            Check("single-confirmation", collision.Current == -1 && current());
            status = 0;
            return true;
        });
        Check("reread-flag52-not-an-error", bound.Current == 0 && bound.Modes.Length == 1 && confirmations == 2);
        honor.AuthorizeRead(() => true, _ => { confirmations++; return true; });
        Check("already-recovered-no-authorize", confirmations == 2);
        var extended = new HonorPerformance(() => true, (_, _) => new(0, snapshot | 6UL<<20));
        Check("keep-known-modes-in-longer-response", extended.Read().Current == 0);
        var malformed = new HonorPerformance(() => true, (_, _) => new(0, snapshot | 8UL<<20));
        Check("reject-count-above-eight", malformed.Read().Current == -1);
        status = -100;
        Check("generic-status-no-elevation", Power(honor.Read()).Commands["honor-mode"].Local == "honor-refresh");
        var fixture = Task.FromResult(empty);
        Task<JsonElement> Fast(string operation, object args, CancellationToken ct, CancellationToken budget) => fixture;
        async Task<NativeSystemPresentationSession.Published> Original()
        {
            var providers = new Dictionary<string, JsonElement>(state.Providers);
            providers["mixer"] = await Fast("mixer-read", new { }, default, default);
            providers["microphone"] = await Fast("microphone-read", new { }, default, default);
            return state with { Providers = providers };
        }
        var fast = new NativeMediaEndpoints(Fast, (_, _) => throw new InvalidOperationException("Healthy reads should not log"));
        long Bytes(bool control)
        {
            long start = GC.GetAllocatedBytesForCurrentThread();
            for (int i = 0; i < 4096; ++i)
            {
                var request = control ? Original() : fast.Read(state, default);
                if (!request.IsCompletedSuccessfully) throw new InvalidOperationException("Expected synchronous fixture");
            }
            return (GC.GetAllocatedBytesForCurrentThread() - start) / 4096;
        }
        Bytes(true); Bytes(false);
        var originalBytes = Bytes(true);
        var candidateBytes = Bytes(false);
        File.WriteAllText(path, JsonSerializer.Serialize(new { count=passed.Count, passed, originalBytes, candidateBytes },
            new JsonSerializerOptions { WriteIndented=true }));
        Console.WriteLine($"PASS {passed.Count} recovery checks");
    }
}
