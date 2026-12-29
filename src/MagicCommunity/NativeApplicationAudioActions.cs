using System.Text.Json;
using System.Text.Json.Nodes;
namespace MagicCommunity;

internal static class NativeApplicationAudioActions
{
    // Called only for an explicit offered command, under the existing config gate.
    internal static async Task Apply(NativeSystemPanel.Command command, JsonElement result,
        NativeApplicationAudio.Identity app, NativeApplicationAudioPin pins,
        Func<Task<(JsonElement Configuration, JsonElement Launches)>> read,
        Func<JsonObject, Task> save)
    {
        if (!NativeApplicationAudio.Valid(app) || NativeApplicationAudio.Text(JsonSerializer.SerializeToElement(command.Arguments), "key") != app.Key)
            throw new InvalidOperationException("应用音频来源已变化。");
        if (command.Local == "application-audio-card") {
            pins.Set(NativeApplicationAudioPanel.Toggle(result) ? app : pins.Card?.Key == app.Key ? null : pins.Card); return;
        }
        if (command.Local == "application-audio-unlink") { pins.SetDock(app.Key, null); return; }
        if (command.Local != "application-audio-dock") throw new InvalidOperationException("未提供这个固定操作。");
        bool enabled = NativeApplicationAudioPanel.Toggle(result);
        var state = await read();
        var previous = pins.Dock.FirstOrDefault(x => x.App.Key == app.Key);
        if (enabled) {
            var plan = NativeApplicationAudioDock.Pin(state.Configuration, state.Launches, app, previous);
            // Ownership is durable before creating a row. Uncertain config writes
            // leave an inert association; discovery never creates or repairs rows.
            pins.SetDock(app.Key, plan.Link);
            if (plan.Changed) await save(plan.Configuration);
        } else if (previous is not null) {
            var plan = NativeApplicationAudioDock.Unpin(state.Configuration, state.Launches, previous);
            if (plan.Changed) await save(plan.Configuration);
            pins.SetDock(app.Key, null);
        }
    }
}
