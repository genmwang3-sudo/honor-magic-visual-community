using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

// Compare confirmed input states for the same foreground window. A failed
// sample must not erase the last state before a delayed switch is observed.
internal sealed class NativeInputNotice
{
    private string target = "", layout = "", mode = "";
    private long revision;
    private bool? capsLocked;
    internal JsonObject? Current { get; private set; }
    internal static JsonElement Selected(JsonElement input) =>
        Array(input, "layouts").FirstOrDefault(row => Flag(row, "selected"));

    internal static bool SameSelection(JsonElement first, JsonElement second) =>
        Text(first, "foregroundWindow") == Text(second, "foregroundWindow") &&
        Text(Selected(first), "id") == Text(Selected(second), "id");

    // Retain only a confirmed IME mode, never copy old Caps data over a fresh
    // state or turn a failed lock sample into a successful/unlocked one.
    internal static JsonElement RetainConfirmedIme(JsonElement observed, JsonElement previous)
    {
        if (!Flag(observed, "available") || Flag(observed, "imeAvailable") || !Flag(previous, "imeAvailable") || !SameSelection(previous, observed)) return observed;
        var retained = JsonNode.Parse(observed.GetRawText())!.AsObject();
        foreach (string field in new[] { "imeAvailable", "imeOpen", "imeNative" }) retained[field] = Flag(previous, field);
        return JsonSerializer.SerializeToElement(retained);
    }

    internal void Reset()
    {
        target = layout = mode = "";
        Current = null;
        capsLocked = null;
    }

    internal bool Observe(JsonElement input, bool switchEvent = true)
    {
        var selected = Selected(input);
        string nextTarget = Text(input, "foregroundWindow"), nextLayout = Text(selected, "id");
        if (!Flag(input, "available") || nextLayout.Length == 0 || nextTarget.Length == 0 || nextTarget == "0")
            return false;
        bool chinese = Text(selected, "locale").StartsWith("zh", StringComparison.OrdinalIgnoreCase);
        string nextMode = chinese && Flag(input, "imeAvailable") ? Flag(input, "imeOpen") && Flag(input, "imeNative") ? "中文输入" : "英文输入" : "";
        bool sameTarget = nextTarget == target;
        bool changedLayout = layout != nextLayout;
        bool changedMode = mode.Length > 0 && nextMode.Length > 0 && mode != nextMode;
        bool capsAvailable = Flag(input, "capsLockAvailable") && input.TryGetProperty("capsLock", out var caps) &&
            caps.ValueKind is JsonValueKind.True or JsonValueKind.False;
        bool? nextCaps = capsAvailable ? input.GetProperty("capsLock").GetBoolean() : null;
        bool changedCaps = sameTarget && capsLocked.HasValue && nextCaps.HasValue && capsLocked != nextCaps;
        // Caps can also switch a Chinese IME to Latin mode. The same bounded
        // Caps catch-up contributes one explicit lock notice, not a second IME toast.
        bool changed = switchEvent && sameTarget && (changedCaps || changedLayout ||
            (changedMode && !Flag(input, "capsLockEvent")));
        if (changed)
        {
            string name = Text(selected, "name", Text(selected, "locale"));
            Current = new JsonObject { ["key"] = (++revision).ToString(System.Globalization.CultureInfo.InvariantCulture),
                ["title"] = changedCaps ? "大写锁定" : "输入法",
                ["detail"] = changedCaps ? (nextCaps == true ? "已开启 · ABC" : "已关闭 · abc") +
                    (changedLayout ? " · " + name : "") : nextMode.Length > 0 ? name + " · " + nextMode : name };
        }
        if (!sameTarget || changedLayout || nextMode.Length > 0) mode = nextMode;
        if (!sameTarget || nextCaps.HasValue) capsLocked = nextCaps;
        target = nextTarget;
        layout = nextLayout;
        return changed;
    }
}
