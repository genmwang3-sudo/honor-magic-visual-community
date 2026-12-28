using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;
namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private readonly NativeClockTools clockTools = new();
    private readonly NativeClockPreferences clockPreferences;

    private void ProjectClockPreferences(JsonObject projection)
    {
        projection.Remove(NativeClockPreferences.Key);
        if (clockPreferences.ShowSeconds is { } show) projection[NativeClockPreferences.Key] = show;
    }
    private void AttachCalendarPanel(NativeSystemPanel panel, string error = "") =>
        NativeClockPanel.Attach(panel, clockTools.Snapshot(), clockPreferences.ShowSeconds, error);

    private bool OwnsCalendar(string token)
    {
        lock (currentGate) return currentToken == token && currentKind == "@magic/calendar-popup";
    }
    private async Task PublishCalendarPanel(string token, string error = "")
    {
        if (!OwnsCalendar(token)) return;
        var panel = NativeSystemPanel.Build("@magic/calendar-popup", presentation.State);
        AttachCalendarPanel(panel, error); panel.Data["hostPid"] = Environment.ProcessId;
        lock (currentGate) { if (currentToken != token || currentKind != "@magic/calendar-popup") return; currentPanel = panel; }
        await popups.Update(JsonSerializer.SerializeToElement(new { token, data = panel.Data }), stop.Token);
    }
    private async Task ClockToolsCommand(string token, JsonElement args, JsonElement result)
    {
        if (!OwnsCalendar(token)) return;
        string operation = Text(args, "operation"), error = "";
        try
        {
            if (NativeClockPanel.Apply(clockTools, clockPreferences, args, result)) QueueExtensionProjection();
        }
        catch (Exception e) when (e is InvalidDataException or ArgumentException or IOException or UnauthorizedAccessException)
        {
            // InvalidDataException does not derive from IOException. Always acknowledge
            // the command, so a rejected draft cannot leave the renderer waiting.
            error = e is InvalidDataException or ArgumentException ? "小时应为 0–99，分钟应为 0–59。" : "操作未完成，请检查当前状态。";
            log("clock_tools_rejected", new { operation, type = e.GetType().Name });
        }
        await PublishCalendarPanel(token, error);
    }
}
