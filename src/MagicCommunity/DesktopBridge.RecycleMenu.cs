using System.IO;
using System.Text.Json;
namespace MagicCommunity;
public sealed partial class DesktopBridge
{
    private string[]? ContextMenuSelection(string route,JsonElement body)
    {
        if(body.TryGetProperty("recycleDockKey",out var entry)){
            // Only the authenticated composition Dock's currently offered module
            // may query this fixed namespace identity. Never trust a client path.
            if(!compositionRenderer||entry.ValueKind!=JsonValueKind.String||
               body.TryGetProperty("itemId",out _)||body.TryGetProperty("itemIds",out _)||body.TryGetProperty("folder",out _))
                throw new InvalidDataException("回收站菜单目标无效。");
            if(route=="/menu-dismiss")return null;
            string monitor=String(body,"recycleMonitor");
            if(!controller.Screens.Any(s=>s.Id==String(body,"monitorId")&&string.Equals(s.Device,monitor,StringComparison.OrdinalIgnoreCase)))
                throw new InvalidDataException("回收站所在屏幕已变化。");
            DockRecycleDrop.RequireTarget(nativeShellGeometry,monitor,entry.GetString()??"");
            return route is "/desktop-context-native-open" or "/desktop-context-locate" or "/desktop-context-open" or "/desktop-context-prefetch"
                ?[ShellClipboardCommands.RecycleBinTarget]:null;
        }
        return route=="/desktop-properties"||route is "/desktop-context-native-open" or "/desktop-context-locate" or "/desktop-context-open" or "/desktop-context-prefetch"&&
            (body.TryGetProperty("itemId",out _)||body.TryGetProperty("itemIds",out _))?KnownSelection(body):null;
    }
}
