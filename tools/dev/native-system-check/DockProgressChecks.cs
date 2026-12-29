using MagicCommunity;
using System.Diagnostics;
using System.Text.Json;

internal static class DockProgressChecks
{
    internal static async Task Run(NativeSystemClient backend, Dictionary<string, bool> checks)
    {
        void Check(string name, bool ok)
        {
            checks[name] = ok;
            if (!ok) throw new InvalidDataException(name);
        }
        await backend.Request("subscribe", new { windows = true, system = false });
        using var fixture = new Fixture(progressBar: true);
        fixture.SetProgress(40);
        string hwnd = fixture.Window.ToInt64().ToString(System.Globalization.CultureInfo.InvariantCulture);
        async Task<JsonElement> Current()
        {
            var result = await backend.Request("dock-progress-read", new { });
            return result.GetProperty("operations").EnumerateArray().FirstOrDefault(value =>
                value.GetProperty("hwnd").GetString() == hwnd);
        }
        async Task<bool> AwaitSample(Func<JsonElement, bool> matches)
        {
            var timer = Stopwatch.StartNew();
            while (timer.ElapsedMilliseconds < 4500)
            {
                if (matches(await Current())) return true;
                await Task.Delay(60);
            }
            return false;
        }
        bool WithProgress(JsonElement sample, double fraction, string state) =>
            sample.ValueKind == JsonValueKind.Object &&
            sample.GetProperty("pid").GetInt32() == Environment.ProcessId &&
            sample.GetProperty("processCreated").GetString()!.Length > 0 &&
            sample.GetProperty("state").GetString() == state &&
            Math.Abs(sample.GetProperty("fraction").GetDouble() - fraction) < 0.001;

        var control = await backend.Request("dock-progress-subscribe", new { enabled = true });
        Check("dock-progress-subscribed", control.GetProperty("subscribed").GetBoolean());
        Check("dock-progress-discovers-existing-standard-control", await AwaitSample(value => WithProgress(value, .2, "normal")));
        // Older common-control activations expose the range without PBM_GETSTATE.
        bool paused = fixture.SetProgress(130, paused: true);
        Check("dock-progress-updates-standard-control", await AwaitSample(value => WithProgress(value, .65, paused ? "paused" : "normal")));
        fixture.ShowProgress(false);
        Check("dock-progress-clears-when-control-is-hidden", await AwaitSample(value => value.ValueKind == JsonValueKind.Undefined));
        fixture.SetProgress(180);
        fixture.ShowProgress(true);
        Check("dock-progress-discovers-control-shown-after-subscribe", await AwaitSample(value => WithProgress(value, .9, "normal")));
        await backend.Request("dock-progress-subscribe", new { enabled = false });
        var stopped = await backend.Request("dock-progress-read", new { });
        Check("dock-progress-unsubscribe-releases-results", stopped.GetProperty("operations").GetArrayLength() == 0);
        await backend.Request("unsubscribe", new { });
    }
}
