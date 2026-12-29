using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private void LoadPreferences()
    {
        JsonDocument? Read(string name) { string path = Path.Combine(deployment.DataDirectory, name); if (!File.Exists(path)) return null; if (new FileInfo(path).Length > 262144 || (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0) throw new InvalidDataException("Independent preferences exceed bounds or are a link."); return JsonDocument.Parse(File.ReadAllBytes(path), new JsonDocumentOptions { MaxDepth = 8 }); }
        using (var icons = Read("custom-icons.json")) if (icons is not null) foreach (var item in icons.RootElement.EnumerateObject()) { if (customIcons.Count >= 256 || item.Name.Length > 96 || item.Value.GetString()!.Length > 32768) throw new InvalidDataException("Custom icon bound."); customIcons.Add(item.Name, item.Value.GetString()!); }
        try{notificationQuietOptions=NativeNotificationPreferences.Load(deployment.DataDirectory);notificationQuiet=notificationQuietOptions.Quiet;}catch(Exception e)when(e is IOException or InvalidDataException or JsonException or UnauthorizedAccessException or InvalidOperationException or KeyNotFoundException or FormatException){notificationQuietOptions=new();notificationQuiet=false;log("notification_preference_unavailable",new{type=e.GetType().Name});}
        using (var tray = Read("tray-preferences.json")) if (tray is not null) { foreach (var item in tray.RootElement.GetProperty("promoted").EnumerateObject()) { if (trayPromoted.Count >= 256 || item.Name.Length > 33280) throw new InvalidDataException("Tray preference bound."); trayPromoted.Add(item.Name, item.Value.GetBoolean()); } foreach (var item in Array(tray.RootElement, "order")) { if (trayOrder.Count >= 256 || item.GetString()!.Length > 33280) throw new InvalidDataException("Tray order bound."); trayOrder.Add(item.GetString()!); }
            trayListView = NativeTrayView.Read(tray.RootElement);
            if (tray.RootElement.TryGetProperty("lowerMenu", out var lowerMenu)) foreach (var item in lowerMenu.EnumerateObject()) {
                if (trayLowerMenu.Count >= 256 || item.Name.Length > 33280) throw new InvalidDataException("Tray menu preference bound.");
                trayLowerMenu.Add(item.Name, item.Value.GetBoolean());
            }
        }
    }
    private void WindowsQuietHoursChanged(bool active)
    {
        if (Volatile.Read(ref closing) != 0) return;
        windowsNotificationQuiet = active;
        QueueExtensionProjection();
        _ = RefreshNotificationPanel();
    }

    private async Task RefreshNotificationPanel(string? expectedToken = null,JsonElement? notificationProvider=null)
    {
        string token;long epoch;
        lock (currentGate)
        {
            if (currentKind != "@magic/notifications" || currentToken is not { } visible ||
                (expectedToken is not null && expectedToken != visible)||notificationClearingToken==visible) return;
            token = visible;epoch=notificationPanelEpoch;
        }
        try {
            // Event-driven, only while this panel is visible. Reading a fresh
            // snapshot also prevents a late capture/quiet refresh from reviving
            // ordinary rows after Windows has already cleared them.
            JsonElement provider;
            try{provider=await presentation.Origins.Enrich(notificationProvider??await backend.Request("notifications-read",new{},stop.Token),stop.Token);}
            catch(Exception error)when(error is not (OperationCanceledException or OutOfMemoryException)){
                log("notification_panel_provider_unavailable",new{type=error.GetType().Name});
                var cached=presentation.State.Providers.GetValueOrDefault("notifications");
                provider=JsonSerializer.SerializeToElement(new{available=false,access=Text(cached,"access"),notifications=System.Array.Empty<object>()});
            }
            NativeSystemPanel panel;
            lock(currentGate){
            if(currentKind!="@magic/notifications"||currentToken!=token||notificationClearingToken==token||notificationPanelEpoch!=epoch)return;
            var state=presentation.State;var providers=new Dictionary<string,JsonElement>(state.Providers){["notifications"]=provider};
            panel = BuildNotifications(state with{Providers=providers});
            captureNotices.Attach(panel);
            panel.Data["hostPid"] = Environment.ProcessId;
            currentPanel = panel;
            }
            await popups.Update(JsonSerializer.SerializeToElement(new { token, data = panel.Data }), stop.Token);
        }
        catch (OperationCanceledException) { }
        catch (Exception error) when (error is not OutOfMemoryException)
        { log("notification_panel_refresh_unavailable", new { type = error.GetType().Name }); }
    }

    private async Task AuthorizeNotifications()
    {
        await popups.Close(stop.Token);
        var before = await backend.Request("notifications-status", new { }, stop.Token);
        string consentScope = Text(before, "consentScope");
        if (consentScope.Length == 0) throw new InvalidOperationException("当前运行身份不支持通知授权。");
        string executable = Path.Combine(deployment.CodeDirectory, "MagicNotificationPermission.exe");
        if (!deployment.Files.TryGetValue("MagicNotificationPermission.exe", out var expected)) throw new InvalidOperationException("缺少通知授权助手。" + InstalledDesktop.Repair);
        using (var file = File.OpenRead(executable)) if (!Convert.ToHexString(SHA256.HashData(file)).Equals(expected, StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException("Permission helper hash differs.");
        var start = new ProcessStartInfo(executable) { UseShellExecute = false };
        LiquidGlassProcessEnvironment.Configure(start, CommunityPreferences.Load(deployment.Root));
        using var process = Process.Start(start) ?? throw new IOException("通知授权窗口未启动。");
        using var deadline = CancellationTokenSource.CreateLinkedTokenSource(stop.Token); deadline.CancelAfter(TimeSpan.FromMinutes(3)); await process.WaitForExitAsync(deadline.Token);
        if (process.ExitCode != 0) throw new InvalidOperationException("通知授权未完成。");
        using (var identity = System.Security.Principal.WindowsIdentity.GetCurrent()) StateStore.AtomicWrite(Path.Combine(deployment.DataDirectory, "notification-consent.json"), JsonSerializer.Serialize(new { protocol = "Magic.Notification.Consent/1", family = consentScope, userSid = identity.User!.Value, flow = "explicit-user-interface", requestedUtc = DateTimeOffset.UtcNow }), null);
        var status = await backend.Request("notifications-status", new { }, stop.Token); if (!Flag(status, "available") || Text(status, "access") != "allowed") throw new InvalidOperationException("通知权限尚未授予；可在 Windows 设置中单独允许 Magic 视界社区版。");
        await backend.Request("notifications-subscribe", new { enabled = true }, stop.Token);
    }
    private async Task ConnectWifi(JsonElement args, string token)
    {
        string adapter = Text(args, "interfaceId"), profile = Text(args, "profile");
        if (profile.Length > 0) { try { await backend.Request("wifi-action", new { action = "connect-profile", interfaceId = adapter, profile }, stop.Token); } finally { NetworkActionCompleted(token); } return; }
        long authentication=(long)Number(args,"authentication"),cipher=(long)Number(args,"cipher");string hex=Text(args,"ssidHex");
        if(!NativeSystemPanel.WifiDirectSupported(authentication,cipher)){OpenUri("ms-settings:network-wifi");return;}
        if (!NativeSystemPanel.WifiPasswordRequired(authentication,cipher)) { try { await backend.Request("wifi-action", new { action = "connect-network", interfaceId = adapter, ssidHex = hex, authentication,cipher,password = "" }, stop.Token); } finally { NetworkActionCompleted(token); } return; }
        networkDetails.Hide(token);
        var panel=NativeSystemPanel.WifiPassword(args);
        lock (currentGate) { if (currentToken != token) return; currentPanel = panel; }
        await popups.Update(JsonSerializer.SerializeToElement(new { token, data = panel.Data }), stop.Token);
    }
}
