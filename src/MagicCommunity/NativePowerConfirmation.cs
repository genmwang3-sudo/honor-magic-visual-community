using System.IO;
using System.Text.Json;
namespace MagicCommunity;

// Match the native power and user menus' explicit second-click confirmation.
// Expiry and dismissal cancel the pending action.
internal static class NativePowerConfirmation
{
    internal static void Require(string action,JsonElement result)
    {
        if (action is "sleep" or "restart" or "shutdown" or "exit") RequireConfirmed(result);
    }

    internal static void RequirePanelAction(string kind,string action,JsonElement result)
    {
        if (kind == NativePopupIds.PowerMenu && action == "lock") RequireConfirmed(result);
        else Require(action,result);
    }

    private static void RequireConfirmed(JsonElement result)
    {
        if (!result.TryGetProperty("confirmed",out var confirmed) || confirmed.ValueKind != JsonValueKind.True)
            throw new InvalidDataException("该操作需要确认。");
    }
}
