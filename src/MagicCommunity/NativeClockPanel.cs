using System.Globalization;
using System.IO;
using static MagicCommunity.NativeSystemPanel;
using System.Text.Json;
namespace MagicCommunity;

internal static class NativeClockPanel
{
    internal static void Attach(NativeSystemPanel panel, NativeClockTools.State state, bool? seconds, string error = "")
    {
        panel.Data["clockTools"] = JsonSerializer.SerializeToNode(state);
        if (seconds is { } show) panel.Data[NativeClockPreferences.Key] = show;
        panel.Data["clockError"] = error;
        void Add(string id, string operation, int value = 0) =>
            panel.Commands[id] = NativeSystemPanel.Local("clock-tools", new { operation, value });
        Add("clock:seconds", "seconds");
        foreach (string view in new[] { "calendar", "countdown", "stopwatch" }) Add("clock:" + view, view);
        Add("clock:cd-set", "cd-set"); Add("clock:cd-toggle", "cd-toggle"); Add("clock:cd-reset", "cd-reset");
        Add("clock:cd-minus5", "cd-adjust", -5); Add("clock:cd-minus1", "cd-adjust", -1);
        Add("clock:cd-plus1", "cd-adjust", 1); Add("clock:cd-plus5", "cd-adjust", 5);
        Add("clock:sw-toggle", "sw-toggle"); Add("clock:sw-lap", "sw-lap"); Add("clock:sw-reset", "sw-reset");
    }
    internal static bool Apply(NativeClockTools clockTools, NativeClockPreferences clockPreferences, JsonElement args, JsonElement result)
    {
        string operation = Text(args, "operation");
        // Navigation may keep a complete draft, but missing or half-edited fields must
        // never trap the user on a tab or replace an exact paused remainder.
        bool changingView = operation is "calendar" or "countdown" or "stopwatch";
        if (Flag(result, "clockEdited") && (operation is "cd-set" or "cd-toggle" or "cd-adjust" ||
            changingView && clockTools.Snapshot().view == "countdown"))
        {
            var fields = Object(result, "fields");
            if (int.TryParse(Text(fields, "clock:cd-hours"), NumberStyles.None, CultureInfo.InvariantCulture, out int hours) &&
                int.TryParse(Text(fields, "clock:cd-minutes"), NumberStyles.None, CultureInfo.InvariantCulture, out int minutes) &&
                hours is >= 0 and <= 99 && minutes is >= 0 and <= 59)
                clockTools.SetCountdown(hours, minutes);
            else if (!changingView)
                throw new InvalidDataException("小时应为 0–99，分钟应为 0–59。");
        }
        switch (operation)
        {
            case "seconds":
                double value = Number(result, "value", -1);
                if (value is not (0 or 1)) throw new InvalidDataException("显示秒状态无效。");
                clockPreferences.Set(value == 1); return true;
            case "calendar": case "countdown": case "stopwatch": clockTools.Select(operation); break;
            case "cd-set": break;
            case "cd-toggle": clockTools.ToggleCountdown(); break;
            case "cd-reset": clockTools.ResetCountdown(); break;
            case "cd-adjust": clockTools.AdjustCountdown((int)Number(args, "value")); break;
            case "sw-toggle": clockTools.ToggleStopwatch(); break;
            case "sw-lap": clockTools.Lap(); break;
            case "sw-reset": clockTools.ResetStopwatch(); break;
            default: throw new InvalidDataException("未知时钟操作。");
        }
        return false;
    }
}
