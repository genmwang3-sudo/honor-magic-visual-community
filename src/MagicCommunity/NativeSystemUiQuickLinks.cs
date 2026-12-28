using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Text.Json;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private async Task OpenWindowsQuickLink(JsonElement offered, JsonElement command)
    {
        if (!NativeWindowsQuickLinks.OfferedBy(offered)) throw new InvalidDataException("此入口不属于 Dock 开始菜单。");
        var action = NativeWindowsQuickLinks.Resolve(Text(command, "destination"));
        await popups.Close(stop.Token);
        if (action.Kind == "desktop") { showDesktopCommand.Request(Notice); return; }
        // Shell activation and UAC may wait. Keep them off the shared bar command reader.
        _ = Task.Run(async () =>
        {
            try
            {
                if (Volatile.Read(ref closing) != 0 || stop.IsCancellationRequested) return;
                if (action.Kind == "run") { await WindowsRunDialogCommand.Open(stop.Token); return; }
                if (action.Kind == "power") { ExecutePowerAction(action.Target); return; }
                Process.Start(NativeWindowsQuickLinks.StartInfo(action))?.Dispose();
            }
            catch (Win32Exception error) when (error.NativeErrorCode == 1223) { /* User dismissed UAC. */ }
            catch (OperationCanceledException) when (stop.IsCancellationRequested) { }
            catch (Exception error) when (error is not OutOfMemoryException) { await Notice(error); }
        });
    }
}
