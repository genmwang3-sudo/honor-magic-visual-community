using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using Microsoft.Win32;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal sealed partial class NativeSystemUiSession
{
    private readonly List<JsonObject> orderReceipts = [];
    private readonly Dictionary<string, string> customIcons = new(StringComparer.Ordinal);
    private static readonly HashSet<string> SettingsUris = new(StringComparer.Ordinal) { "ms-settings:", BluetoothSettingsUri, "ms-settings:network-wifi", NativeMobileHotspotState.SettingsUri, "ms-settings:sound", "ms-settings:powersleep", "ms-settings:notifications", "ms-settings:regionlanguage", "ms-settings:dateandtime", "ms-settings:privacy-notifications", "ms-settings:display", "ms-settings:nightlight" };
    private async Task LocalCommand(Command action, JsonElement result, string token)
    {
        var args = JsonSerializer.SerializeToElement(action.Arguments);
        if (await ApplicationAudioCommand(action, result, token)) return;
        switch (action.Local)
        {
            case "music-custom-save":
                var width = NativeToolbarMusicWidth.ReadOptions(result);
                music.SaveCustom(Text(result, "text"), Flag(result, "always"), width.Limit, width.Auto);
                QueueExtensionProjection();
                await PublishMusicPanel(stop.Token);
                break;
            case "music-pin":
                music.Change(Text(args,"sessionId"),null);
                QueueExtensionProjection();
                break;
            case "music-source":
                const string sourcePrefix="music-source:";
                string destination=Text(result,"destination");
                if(destination.Length==0){
                    await popups.Update(JsonSerializer.SerializeToElement(new{token,close=true}),stop.Token);
                    await OpenMediaSource(args);
                }
                else if(destination.StartsWith(sourcePrefix,StringComparison.Ordinal)){
                    music.Change(Text(args,"nativeSessionId"),destination[sourcePrefix.Length..]);
                    QueueExtensionProjection();
                }
                break;
            case "notification-quiet": case "notification-quiet-game": case "notification-quiet-schedule":
            case "notification-quiet-time": case "notification-quiet-step": case "notification-quiet-day":
                await ChangeNotificationQuiet(action.Local,args,result,token);break;
            case "notification-quiet-drawer":
                notificationQuietExpanded=args.GetProperty("expanded").GetBoolean();
                await PublishNotificationQuietPanel(token);break;
            case "power-timer":
                string change = Text(result, "destination");
                int duration = result.TryGetProperty("value", out var delay) && delay.ValueKind == JsonValueKind.Number &&
                    delay.TryGetInt32(out int value) ? value : 0;
                await ui.InvokeAsync(() =>
                {
                    if (popups.Owns(token) && Volatile.Read(ref closing) == 0)
                        powerTimers.Change(Text(args, "action"), change, duration);
                });
                await RefreshPowerTimers(token);
                break;
            case "apps-item": case "apps-control": await AppsCommand(action, result, token); break;
            case "apps-recent":
                string recent = Text(args, "path");
                if (!WindowsStartRecent.CanOpen(recent)) throw new InvalidOperationException("该最近使用项目已不可用。");
                await popups.Close(stop.Token);
                AppController.LaunchTarget(recent);
                break;
            case "apps-shortcut":
                await popups.Close(stop.Token);
                Process.Start(AppsShortcutProcess(Text(args, "location")))?.Dispose();
                break;
            case "settings-uri": string uri = Text(args, "uri"); if (!SettingsUris.Contains(uri)) throw new InvalidDataException("Settings destination differs."); OpenUri(uri); break;
            case "panel": await popups.Close(stop.Token); await Open(Text(args, "kind"), args); break;
            case "clock-tools": await ClockToolsCommand(token, args, result); break;
            case "hotspot-action": await MobileHotspotAction(token,Text(result,"destination"));break;
            case "hotspot-set": await SetMobileHotspot(token, Flag(args, "enabled")); break;
            case "hotspot-refresh": await RefreshMobileHotspot(token); break;
            case "center-edit":
                await UpdateQuickSettings(token, stop.Token, centerEditing: Flag(args, "editing"));
                break;
            case "center-view":
                await UpdateQuickSettings(token, stop.Token, centerView: Text(args, "view"));
                break;
            case "center-screenshot":
                await OpenNativeScreenSnip(token);
                break;
            case "center-add":
                await UpdateQuickSettings(token, stop.Token,
                    centerChange: new("add", Text(args, "module"), "", false));
                if (Text(args, "module") == NativeControlCenter.MobileHotspot) _ = RefreshMobileHotspot(token);
                break;
            case "center-layout":
                await UpdateQuickSettings(token, stop.Token,
                    centerChange: new(Text(result, "change"), Text(result, "module"),
                        Text(result, "destination"), Flag(result, "after")));
                break;
            case "dock-pin-display":
                if (popups.Owns(token)) await ToggleDockPin(result, Text(args, "key"));
                break;
            case "stage-toggle": await ToggleStageManager(result); break;
            case "dock-pin-toggle": await ToggleDockPin(result); break;
            case "stage-display":
                await ToggleStageManager(result, Text(args, "id"));
                await popups.Update(JsonSerializer.SerializeToElement(new { token, close = true }), stop.Token);
                break;
            case "center-module":
                string module = Text(args, "module");
                string extension = Text(args, "extension");
                if (extension.Length > 0)
                    await extensions.InvokeControlCenter(extension);
                else if (module != "magic.quick-settings")
                {
                    await popups.Close(stop.Token);
                    await ActivateBuiltInModule(module, "center:tile:" + module, result);
                }
                break;
            case "appearance-theme":
                BeginThemeChange(token, Flag(args, "dark"), result);
                break;
            case "honor-authorize":
            case "honor-expand":
            case "honor-refresh":
            case "honor-select":
                await PowerModeCommand(token, action.Local, (int)Number(args, "mode", -1));
                break;
            case "honor-power": HonorPcManager.RequireSignedIn(); OpenUri(HonorPcManager.Find() ?? throw new InvalidOperationException("未找到荣耀电脑管家。")); break;
            case "tray-view":
                SaveTrayView(Flag(args, "list"));
                break;
            case "tray":
                int button = (int)Number(result, "button");
                if (button is 7 or 8) { if (Number(result, "button") == button) await PopupTrayHover(args, result, token, button == 7); break; }
                if (button is 4 or 5 or 6) { await TrayPreference(args, result, token); break; }
                // The native tray stays open across activation and double clicks.
                // Capture coordinates at the gesture, not after an async dispatch.
                GetCursorPos(out var point); await TrayAction(Text(args, "iconId"), button == 2 ? "context" : button == 3 ? "double-click" : button == 1 ? "middle" : "activate", result.TryGetProperty("x",out _)?Number(result,"x"):point.X, result.TryGetProperty("y",out _)?Number(result,"y"):point.Y); break;
            case "notification-capture-copy":
                await CopyNotificationCapture(Text(args, "notificationId"));
                break;
            case "notification-capture-dismiss":
                await DismissCaptureNotification(Text(args,"notificationId"),token);
                break;
            case "notification-capture-clear":
                await ClearCaptureNotifications(Flag(args,"windows"),token);
                break;
            case "notification-open":
                await OpenNotification(Text(args, "notificationId"), Text(args, "appId"), closePanel: true);
                break;
            case "windows-notifications":
                await popups.Close(stop.Token);
                OpenUri(NativeNotificationWindows.CenterUri);
                break;
            case "notifications-authorize": await AuthorizeNotifications(); break;
            case "bluetooth-refresh": bluetoothDetails.Invalidate(); bluetoothDetails.Show(token); break;
            case "bluetooth-connect-windows":
                await popups.Close(stop.Token);
                OpenUri(BluetoothSettingsUri);
                break;
            case "wifi-auth": OpenUri(NativeNetworkPortal.AuthenticationUri);break;
            case "wifi-connect": await ConnectWifi(args, token); break;
            case "app-launch": await popups.Close(stop.Token); Launch(args, false); break;
            default: throw new InvalidDataException("Local action is not offered.");
        }
    }
    private async Task<bool> TrayAction(string iconId, string action, double x, double y)
    {
        // The clicked renderer grants this adapter input rights. Delegate only
        // to our owned backend; it validates the live icon owner before granting
        // that process permission to show its own window/menu.
        bool delegated = AllowSetForegroundWindow((uint)backend.ProcessId);
        var response = await backend.Request("tray-action", new { iconId, action, x, y, anchorResolved = true }, stop.Token);
        log("independent_native_tray_action", new { action, delegated, callbackPosted = Flag(response, "accepted"), ownerForegroundGranted = Flag(response, "ownerForegroundGranted") });
        return Flag(response,"accepted");
    }
    private static void OpenApplication(string aumid)
    {
        if (!NativeJumpLists.ValidId(aumid)) throw new InvalidDataException("Application identity differs.");
        OpenUri("shell:AppsFolder\\" + aumid);
    }
    private readonly SemaphoreSlim applicationActivation = new(1,1);
    private async Task OpenNotification(string id, string appId, bool closePanel = false)
    {
        if(captureNotices.OpenPath(id,appId) is {} capturePath){
            if(closePanel)await popups.Close(stop.Token);
            OpenUri(capturePath);return;
        }
        // Without an unambiguous saved file keep the existing Windows app
        // activation path, still requiring this exact source to be present.
        id=captureNotices.SourceId(id);
        // Repeated clicks must not toggle a tray-owned window open and closed.
        if(!await applicationActivation.WaitAsync(0,stop.Token))return;
        try
        {
            var provider = presentation.State.Providers.GetValueOrDefault("notifications");
            if (!NativeNotificationWindows.HasSource(provider, id, appId))
                provider = await backend.Request("notifications-read", new { }, stop.Token);
            if (!NativeNotificationWindows.HasSource(provider, id, appId))
                throw new InvalidOperationException("这条通知已失效，请在通知中心重新选择。");
            if (closePanel) await popups.Close(stop.Token);
            await OpenNotificationApplicationCore(appId);
        }
        finally { applicationActivation.Release(); }
    }
    private async Task OpenNotificationApplicationCore(string aumid)
    {
        if (NativeNotificationWindows.StandardDestination(aumid) is { } destination)
        {
            OpenUri(destination);
            return;
        }
        var state=presentation.State;
        var resolved=Array(state.Providers.GetValueOrDefault("launches"),"items").ToDictionary(item=>Text(item,"id"),item=>Text(item,"target"));
        var targets=new List<string>();
        foreach(string surface in new[]{"toolbar","dock"})foreach(string section in new[]{"left","center","right"})
            foreach(var item in Array(Object(Object(state.Configuration,surface),"sections"),section))
                if(Text(item,"aumid").Equals(aumid,StringComparison.OrdinalIgnoreCase))targets.Add(resolved.GetValueOrDefault(Text(item,"id"),Text(Object(item,"launch"),"executable",Text(item,"target"))));
        targets.AddRange(applicationEntries.Where(entry=>entry.Aumid.Equals(aumid,StringComparison.OrdinalIgnoreCase)).Select(entry=>entry.Target));
        var snapshot=await backend.Request("snapshot",new{},stop.Token);
        if(NativeNotificationWindows.BrowserSource(aumid,snapshot,targets)){
            OpenUri(NativeNotificationWindows.CenterUri);
            return;
        }
        string launchId = aumid;
        if (notificationWindows.Find(aumid,snapshot,targets,NativeNotificationWindows.WindowAppId).ValueKind != JsonValueKind.Object)
        {
            // A tray-resident app is already installed and running. Resolve its
            // live instance before an AppsFolder lookup can fail or launch it.
            if(NativeNotificationWindows.CanRestoreResident(aumid,targets)&&await ActivateResidentApplication(aumid,targets))return;
            var registered = await RegisteredApplication.ResolveAsync(aumid, stop.Token);
            launchId = registered.Aumid;
            if (registered.Executable.Length > 0) targets.Add(registered.Executable);
            if(!registered.Registered||NativeNotificationWindows.BrowserSource(launchId,snapshot,targets)){
                OpenUri(NativeNotificationWindows.CenterUri);
                return;
            }
        }
        await notificationWindows.Open(aumid,snapshot,targets,window=>PerformWindowAction(JsonSerializer.SerializeToElement(new{nativeWindowId=Text(window,"id"),hwnd=long.Parse(Text(window,"hwnd"),System.Globalization.CultureInfo.InvariantCulture)}),"activate"),_=>OpenApplication(launchId),NativeNotificationWindows.WindowAppId,()=>ActivateResidentApplication(aumid,targets));
    }
    private async Task<bool> ActivateResidentApplication(string appId,IEnumerable<string> targets)
    {
        var paths=NativeNotificationWindows.ResidentPaths(targets);
        // Process existence alone does not imply a tray-resident application:
        // Explorer, for example, owns the desktop even with no folder open.
        // Use the captured tray identity, whose PID/creation time is rechecked
        // by TrayAction, rather than blocking every background process.
        var tray=await backend.Request("tray-read",new{},stop.Token);
        var ids=NativeNotificationWindows.ResidentTrayIds(appId,tray,paths);
        if(ids.Length==0 && NativeNotificationWindows.IsQq(appId,paths) && QqProcessRunning()){
            var registered=await RegisteredApplication.ResolveAsync("QQ",stop.Token);
            if(registered.Registered && !string.IsNullOrWhiteSpace(registered.Executable)){
                paths=[registered.Executable];
                ids=NativeNotificationWindows.ResidentTrayIds(appId,tray,paths);
            }
            if(ids.Length==0 && registered.Registered && NativeNotificationWindows.RequestQqTrayRegistration(registered.Executable)){
                for(int attempt=0;attempt<4 && ids.Length==0;attempt++){
                    await Task.Delay(100,stop.Token);
                    tray=await backend.Request("tray-read",new{},stop.Token);
                    ids=NativeNotificationWindows.ResidentTrayIds(appId,tray,paths);
                }
            }
            log("notification_qq_tray_recovery",new{matched=ids.Length});
            if(ids.Length==0)throw new InvalidOperationException("QQ 正在运行。请从系统托盘打开对应的 QQ 账号。");
        }
        if(ids.Length==0)return false;
        string? id=ids.Length==1?ids[0]:null;
        if(id is not null){
            var snapshot=await backend.Request("snapshot",new{},stop.Token);
            var existing=notificationWindows.Find(appId,snapshot,paths,NativeNotificationWindows.WindowAppId);
            if(existing.ValueKind==JsonValueKind.Object){
                await PerformWindowAction(JsonSerializer.SerializeToElement(new{nativeWindowId=Text(existing,"id"),hwnd=long.Parse(Text(existing,"hwnd"),System.Globalization.CultureInfo.InvariantCulture)}),"activate");
                return true;
            }
            GetCursorPos(out var point);
            var target=await NativeNotificationWindows.RestoreTrayWindow(
                action=>TrayAction(id,action,point.X,point.Y),
                ()=>notificationWindows.WaitForWindow(appId,paths,
                    ()=>backend.Request("snapshot",new{},stop.Token),
                    ms=>Task.Delay(ms,stop.Token),NativeNotificationWindows.WindowAppId));
            if(target.ValueKind==JsonValueKind.Object){
                await PerformWindowAction(JsonSerializer.SerializeToElement(new{nativeWindowId=Text(target,"id"),hwnd=long.Parse(Text(target,"hwnd"),System.Globalization.CultureInfo.InvariantCulture)}),"activate");
                return true;
            }
            log("notification_resident_window_missing",new{application=appId});
        }
        throw new InvalidOperationException("应用正在运行。请从系统托盘打开对应的已有窗口。");
    }
    private static bool QqProcessRunning()
    {
        using var current=Process.GetCurrentProcess();var processes=Process.GetProcessesByName("QQ");
        try{
            foreach(var process in processes){
                try{if(process.SessionId==current.SessionId)return true;}
                catch(InvalidOperationException){/* Process exited during the snapshot. */}
            }
            return false;
        }finally{foreach(var process in processes)process.Dispose();}
    }
    private async Task OpenDockApplication(JsonElement item)
    {
        if(settingsDock?.IsPin(item)==true) { await ui.InvokeAsync(()=>community("settings")).Task.Unwrap();return; }
        if(settingsDock?.ClaimsSettings(item)==true)throw new InvalidOperationException("社区版设置入口已变化，请重新固定。");
        bool ownsActivation=false;
        try
        {
            if(NativeSteamDock.ComponentCandidate(item))
            {
                // Bound metadata work with the existing activation guard, off
                // the shared command reader; visible-window actions bypass it.
                if(!await applicationActivation.WaitAsync(0,stop.Token))return;
                ownsActivation=true;
                item=await Task.Run(()=>NativeSteamDock.Normalize(item),stop.Token).ConfigureAwait(false);
                stop.Token.ThrowIfCancellationRequested();
            }
            string appId=Text(item,"umid",Text(item,"aumid"));
            string[] targets=[Text(Object(item,"nativeLaunch"),"executable"),Text(item,"iconExecutable"),Text(item,"path",Text(item,"target"))];
            var launch=Object(item,"nativeLaunch");
            // Preserve explicit arguments, file/folder links and browser intent.
            var arguments=launch.ValueKind==JsonValueKind.Object&&launch.TryGetProperty("arguments",out var args)?args:default;
            if(ApplicationIconIdentity.DedicatedBrowserApp(Text(item,"iconExecutable"),appId)||
                !NativeNotificationWindows.ResidentDockLaunch(Text(launch,"executable",Text(item,"path",Text(item,"target"))),arguments)||
                !NativeNotificationWindows.CanRestoreResident(appId,targets)){Launch(item,false);return;}
            if(!ownsActivation)
            {
                if(!await applicationActivation.WaitAsync(0,stop.Token))return;
                ownsActivation=true;
            }
            if(!await ActivateResidentApplication(appId,targets))Launch(item,false);
        }
        finally{if(ownsActivation)applicationActivation.Release();}
    }
    private async Task DispatchDockApplication(JsonElement item)
    {
        try{await OpenDockApplication(item);}
        catch(Exception error)when(error is not OutOfMemoryException){await Notice(error);}
    }
    private static void Launch(JsonElement item, bool administrator)
    {
        string aumid = Text(item, "umid", Text(item, "aumid")); var launch = Object(item, "nativeLaunch"); string target = Text(launch, "executable", Text(item, "path", Text(item, "target")));
        if(ApplicationIconIdentity.DedicatedBrowserApp(target,aumid))
        {
            string launchArguments=Text(launch,"arguments",string.Join(" ",Array(launch,"arguments").Select(value=>value.GetString())));
            if(!ApplicationIconIdentity.UsesLaunchArguments(target,launchArguments)){
                if(administrator)throw new InvalidOperationException("此站点应用不支持以管理员身份运行。");
                OpenApplication(aumid);
                return;
            }
        }
        if ((target.Length == 0 || !File.Exists(target) && !Directory.Exists(target)) && aumid.Length > 0) { if (administrator) throw new InvalidOperationException("此打包应用不支持此管理员启动方式。"); OpenApplication(aumid); return; }
        if (!Path.IsPathFullyQualified(target) || target.StartsWith(@"\\", StringComparison.Ordinal) || (!File.Exists(target) && !Directory.Exists(target))) throw new FileNotFoundException("程序或文件已移动。", target);
        var start = new ProcessStartInfo(target) { UseShellExecute = true }; if (administrator) start.Verb = "runas";
        string working = Text(launch, "workingDirectory"); if (working.Length > 0 && Directory.Exists(working)) start.WorkingDirectory = working;
        else if(Path.GetExtension(target).Equals(".exe",StringComparison.OrdinalIgnoreCase))start.WorkingDirectory=Path.GetDirectoryName(target)!;
        if (launch.ValueKind == JsonValueKind.Object && launch.TryGetProperty("arguments", out var arguments)) { if (arguments.ValueKind == JsonValueKind.Array) foreach (var argument in arguments.EnumerateArray()) start.ArgumentList.Add(argument.GetString() ?? ""); else if (arguments.ValueKind == JsonValueKind.String) start.Arguments = arguments.GetString() ?? ""; }
        Process.Start(start)?.Dispose();
    }
    private async Task ApplicationCommand(JsonElement item, string verb)
    {
        if (verb == "launch") { _=DispatchDockApplication(item); return; }
        if (verb == "new-instance") { Launch(item, false); return; }
        if (verb is "runas" or "run-as") { Launch(item, true); return; }
        if (verb == "open-location")
        {
            string path = Text(item, "location", Text(item, "path")); if (!Path.IsPathFullyQualified(path)) throw new InvalidOperationException("此应用没有可打开的本地位置。");
            if (!File.Exists(path) && !Directory.Exists(path)) throw new FileNotFoundException("应用所在位置已变化，请重新打开开始菜单。", path);
            await popups.Close(stop.Token);
            var start = new ProcessStartInfo(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe")) { UseShellExecute = false }; start.ArgumentList.Add("/select,"); start.ArgumentList.Add(path); Process.Start(start)?.Dispose(); return;
        }
        if (verb == "edit-icon") { await EditIcon(Text(item, "id")); return; }
        await configurationGate.WaitAsync(stop.Token);
        try
        {
            var read = await backend.Request("configuration-read", new { }, stop.Token); var config = JsonNode.Parse(read.GetProperty("configuration").GetRawText())!.AsObject();
            string id = Text(item, "id"); bool found = false;
            foreach (string section in new[] { "left", "center", "right" })
            {
                var list = config["dock"]!["sections"]![section]!.AsArray(); for (int n = list.Count - 1; n >= 0; --n) if (list[n]!["id"]!.GetValue<string>() == id) { if (verb is "unpin" or "remove") list.RemoveAt(n); else {list[n]!["pinned"] = true;settingsDock?.UpgradePinnedRow(list[n]!.AsObject(),item);} found = true; }
            }
            if (!found && verb == "pin") config["dock"]!["sections"]!["center"]!.AsArray().Add(ConfigurationApplication(item, true));
            await SaveConfiguration(config);
        }
        finally { configurationGate.Release(); }
    }
    internal async Task PinDockFiles(string monitor, IReadOnlyList<string> paths)
    {
        if (!Array(CurrentView, "monitors").Any(screen => Text(screen, "id") == monitor && Flag(screen, "dock")))
            throw new InvalidDataException("Dock 已不可用，请重新拖入。");
        await PinDockFiles(paths);
    }

    private async Task PinDockFiles(IReadOnlyList<string> paths)
    {
        var files = ValidateDockFilePins(paths);
        await configurationGate.WaitAsync(stop.Token);
        try
        {
            var read = await backend.Request("configuration-read", new { }, stop.Token);
            var config = JsonNode.Parse(read.GetProperty("configuration").GetRawText())!.AsObject();
            if (PinDockPaths(config, files)) await SaveConfiguration(config);
        }
        finally { configurationGate.Release(); }
    }

    internal static string[] ValidateDockFilePins(IReadOnlyList<string> paths)
    {
        if (paths.Count is < 1 or > 100) throw new InvalidDataException("一次可以固定 1 到 100 个项目。");
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var result = new List<string>(paths.Count);
        foreach (var path in paths)
        {
            if (!WindowsStartSearch.IsLocalPath(path)) throw new InvalidDataException("只能固定可访问的本地文件或文件夹。");
            string full = Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));
            if (!File.Exists(full) && !Directory.Exists(full))
                throw new FileNotFoundException("拖入的文件或文件夹已不可用。");
            if (seen.Add(full)) result.Add(full);
        }
        return result.ToArray();
    }

    internal static bool PinDockPaths(JsonObject configuration, IEnumerable<string> paths)
    {
        bool changed = false;
        var sections = configuration["dock"]!["sections"]!.AsObject();
        var existing = new[] { "left", "center", "right" }.SelectMany(side => sections[side]!.AsArray())
            .OfType<JsonObject>().Where(row => row["kind"]?.GetValue<string>() == "application")
            .ToLookup(row => row["target"]?.GetValue<string>() ?? "", StringComparer.OrdinalIgnoreCase);
        foreach (var path in paths)
        {
            var pinned = existing[path].FirstOrDefault(row => row["pinned"]?.GetValue<bool>() == true);
            if (pinned is not null) continue;
            if (existing[path].FirstOrDefault() is { } retained)
            {
                retained["pinned"] = true;
            }
            else
            {
                string name = Directory.Exists(path) ? Path.GetFileName(path) : Path.GetFileNameWithoutExtension(path);
                var row = JsonSerializer.SerializeToElement(new {
                    id = WindowsStartCatalog.Id("dock-file:" + path), path, label = string.IsNullOrEmpty(name) ? path : name, umid = ""
                });
                sections["center"]!.AsArray().Add(ConfigurationApplication(row, true));
            }
            changed = true;
        }
        return changed;
    }

    private static JsonObject ConfigurationApplication(JsonElement row, bool pinned)
    {
        string path = Text(row, "path"); string aumid = Text(row, "umid"); if (path.Length == 0 && aumid.Length == 0) throw new InvalidDataException("App launch identity is unavailable.");
        var item = new JsonObject { ["id"] = Text(row, "id"), ["kind"] = "application", ["displayName"] = Text(row, "label"), ["target"] = path, ["aumid"] = aumid, ["pinned"] = pinned, ["allowPin"] = true };
        if (row.TryGetProperty("nativeLaunch", out var launch)) item["launch"] = JsonNode.Parse(launch.GetRawText()); return item;
    }
    // Resolve the original menu gap against the freshly read configuration.
    // Never derive a replacement position from the cursor over a submenu.
    internal sealed record ToolbarInsertion(JsonArray Section, JsonNode? Before)
    {
        internal static ToolbarInsertion? Read(JsonElement command, JsonObject config, JsonElement view, bool enabled)
        {
            if (!command.TryGetProperty("toolbarSlot", out var slot)) return null; // keyboard / older renderer
            static InvalidDataException Stale() => new("顶栏布局或模块状态已变化，请重新右键添加。");
            if (slot.ValueKind != JsonValueKind.Object ||
                !slot.TryGetProperty("revision", out var rev) || rev.ValueKind != JsonValueKind.Number ||
                !rev.TryGetInt64(out long revision) || revision != config["revision"]!.GetValue<long>() ||
                !slot.TryGetProperty("checked", out var state) || state.ValueKind is not (JsonValueKind.True or JsonValueKind.False) ||
                state.GetBoolean() != enabled ||
                !slot.TryGetProperty("before", out var anchor) || anchor.ValueKind != JsonValueKind.String)
                throw Stale();
            string monitor = Text(slot, "monitor"), section = Text(slot, "section");
            if (section is not ("left" or "center" or "right") || monitor.Length == 0 ||
                !Array(view, "monitors").Any(m => Text(m, "id") == monitor && Flag(m, "toolbar")))
                throw Stale();
            var rows = config["toolbar"]!["sections"]![section]!.AsArray();
            string before = anchor.GetString()!;
            if (before.Length == 0) return new(rows, null);
            return new(rows, rows.FirstOrDefault(row => row?["id"]?.GetValue<string>() == before) ?? throw Stale());
        }

        internal void Insert(JsonObject row)
        {
            if (ReferenceEquals(Before, row)) throw new InvalidDataException("顶栏位置已失效，请重新打开菜单。");
            if (row.Parent is JsonArray old) old.Remove(row);
            Section.Insert(Before is null ? Section.Count : Section.IndexOf(Before), row);
        }
    }

    private async Task ConfigureBar(string surface, JsonElement command)
    {
        string verb = Text(command, "verb"), id = Text(command, "id"), destination = Text(command, "destination"), token = Text(command, "orderToken");
        if(verb=="toggle-extension"){if(surface!="toolbar")throw new InvalidOperationException("外部扩展仅支持顶栏。");await ToggleExtension(destination,command);return;}
        if (verb == "windows-settings") { OpenUri("ms-settings:"); return; }
        if (verb == "settings") { await ui.InvokeAsync(() => community("settings")).Task.Unwrap(); return; }
        if (verb is "edit-icon" or "edit-custom-icon") { await EditIcon(id); return; }
        if (verb == "pin-file")
        {
            string? file = await ui.InvokeAsync(() => { var picker = new OpenFileDialog { Title = "固定到 Dock", CheckFileExists = true }; return picker.ShowDialog() == true ? picker.FileName : null; });
            if (file is not null) await PinDockFiles([file]);
            return;
        }
        await configurationGate.WaitAsync(stop.Token);
        try
        {
            var read = await backend.Request("configuration-read", new { }, stop.Token); var config = JsonNode.Parse(read.GetProperty("configuration").GetRawText())!.AsObject(); NativeSystemBarDefaults.NormalizeToolbarMusic(config); var bar = config[surface]!.AsObject(); var sections = bar["sections"]!.AsObject();
            if (verb == "restore") NativeSystemBarDefaults.RestoreToolbar(config,surface);
            else if (verb == "lock") bar["locked"] = !(bar["locked"]?.GetValue<bool>() ?? false);
            else if (verb == "order")
            {
                if (bar["locked"]?.GetValue<bool>() == true) throw new InvalidOperationException("请先解锁模块顺序。");
                var known = new Dictionary<string, JsonNode>(StringComparer.Ordinal); foreach (string section in new[] { "left", "center", "right" }) foreach (var item in sections[section]!.AsArray()) known.Add(item!["id"]!.GetValue<string>(), item.DeepClone()); var visible = Enumerable.Range(0, 1).SelectMany(_ => new[] { "left", "center", "right" }.SelectMany(g => Array(Object(CurrentView, surface), g))).Select(r => Text(r, "id")).ToHashSet(StringComparer.Ordinal); var required = known.Keys.Where(visible.Contains).ToHashSet(StringComparer.Ordinal);
                foreach (string section in new[] { "left", "center", "right" }) foreach (var row in Array(Object(CurrentView, surface), section)) if (Text(row, "type") == "AppOrFile" && !known.ContainsKey(Text(row, "id"))) known.Add(Text(row, "id"), ConfigurationApplication(row, false));
                var order = Array(command, "order").Select(x => x.GetString() ?? "").ToArray(); if (order.Length > 514 || order.Distinct().Count() != order.Length || order.Count(x => x == "@boundary:left") != 1 || order.Count(x => x == "@boundary:right") != 1) throw new InvalidDataException("模块顺序格式无效。");
                if (command.TryGetProperty("dockPinId", out _))
                {
                    string pinId = Text(command, "dockPinId");
                    var target = command.GetProperty("dockPinTarget");
                    if (surface != "dock" || target.ValueKind is not (JsonValueKind.True or JsonValueKind.False) ||
                        !visible.Contains(pinId) || !order.Contains(pinId) || !known.TryGetValue(pinId, out var app) ||
                        app["kind"]?.GetValue<string>() != "application")
                        throw new InvalidDataException("Dock 中的应用已变化，请重试。");
                    bool pinned = target.GetBoolean();
                    if (pinned && app["allowPin"]?.GetValue<bool>() == false)
                        throw new InvalidOperationException("此应用无法固定到 Dock。");
                    app["pinned"] = pinned;
                    if(pinned){var offered=Array(Object(CurrentView,"dock"),"left").Concat(Array(Object(CurrentView,"dock"),"center")).Concat(Array(Object(CurrentView,"dock"),"right")).FirstOrDefault(row=>Text(row,"id")==pinId);settingsDock?.UpgradePinnedRow(app.AsObject(),offered);}
                }
                var next = new JsonObject { ["left"] = new JsonArray(), ["center"] = new JsonArray(), ["right"] = new JsonArray() }; string group = "left"; bool left = false, right = false; var seen = new HashSet<string>(StringComparer.Ordinal);
                foreach (string key in order) { if (key == "@boundary:left") { if (right) throw new InvalidDataException("Section boundary order differs."); left = true; group = "center"; } else if (key == "@boundary:right") { if (!left) throw new InvalidDataException("Section boundary order differs."); right = true; group = "right"; } else { if (!known.TryGetValue(key, out var row)) throw new InvalidDataException("模块已变化，请重试。"); seen.Add(key); next[group]!.AsArray().Add(row.DeepClone()); } }
                if (!required.IsSubsetOf(seen)) throw new InvalidDataException("顺序变更缺少原有组件。"); foreach (string oldSection in new[] { "left", "center", "right" }) foreach (var hidden in sections[oldSection]!.AsArray()) if (!seen.Contains(hidden!["id"]!.GetValue<string>())) next[oldSection]!.AsArray().Add(hidden.DeepClone()); bar["sections"] = next;
            }
            else if (verb is "toggle-module" or "toggle-media")
            {
                string module = verb == "toggle-media" ? "magic.player" : destination;
                if (!NativePlacement.Bar(module, surface)) throw new InvalidDataException("此位置不支持该组件。");
                var catalog = await backend.Request("configuration-catalog", new { }, stop.Token); if (!Array(catalog, "modules").Any(m => m.ValueKind == JsonValueKind.String ? m.GetString() == module : Text(m, "id") == module)) throw new InvalidDataException("模块不在内置目录中。");
                var slot = surface == "toolbar" && command.TryGetProperty("toolbarSlot", out _)
                    ? ToolbarInsertion.Read(command, config, CurrentView, sections.Any(group =>
                        group.Value!.AsArray().Any(row => row?["module"]?.GetValue<string>() == module)))
                    : null;
                bool removed = false; foreach (string group in new[] { "left", "center", "right" }) { var list = sections[group]!.AsArray(); for (int n = list.Count - 1; n >= 0; --n) if (list[n]!["module"]?.GetValue<string>() == module) { list.RemoveAt(n); removed = true; } }
                if (!removed)
                {
                    var row = new JsonObject { ["id"] = surface + ":" + module, ["kind"] = "module", ["module"] = module };
                    if (slot is null) sections[surface == "toolbar" ? "right" : "center"]!.AsArray().Add(row);
                    else slot.Insert(row);
                }
            }
            else if (verb == "remove")
            {
                bool removed = false; foreach (string group in new[] { "left", "center", "right" }) { var list = sections[group]!.AsArray(); for (int n = list.Count - 1; n >= 0; --n) if (list[n]!["id"]!.GetValue<string>() == id) { list.RemoveAt(n); removed = true; } }
                if (!removed) throw new InvalidDataException("组件已移除。");
            }
            else if (verb == "separator")
            {
                string anchor = destination.StartsWith("before:", StringComparison.Ordinal) ? destination[7..] : destination.StartsWith("after:", StringComparison.Ordinal) ? destination[6..] : ""; var separator = new JsonObject { ["id"] = "separator:" + Guid.NewGuid().ToString("N"), ["kind"] = "separator" }; bool inserted = false;
                foreach (string group in new[] { "left", "center", "right" }) { var list = sections[group]!.AsArray(); for (int n = 0; n < list.Count; ++n) if (list[n]!["id"]!.GetValue<string>() == anchor) { list.Insert(n + (destination.StartsWith("after:", StringComparison.Ordinal) ? 1 : 0), separator); inserted = true; break; } if (inserted) break; }
                if (!inserted) sections["center"]!.AsArray().Add(separator);
            }
            else throw new InvalidOperationException("此菜单动作尚未连接独立配置。");
            await SaveConfiguration(config); if (token.Length > 0) { lock (orderReceipts) { orderReceipts.Add(new() { ["token"] = token, ["ok"] = true,["revision"]=config["revision"]!.GetValue<long>() }); while (orderReceipts.Count > 32) orderReceipts.RemoveAt(0); } }
        }
        catch (Exception error) { if (token.Length > 0) { lock (orderReceipts) { orderReceipts.Add(new() { ["token"] = token, ["ok"] = false, ["error"] = error.Message }); while (orderReceipts.Count > 32) orderReceipts.RemoveAt(0); } } throw; }
        finally { configurationGate.Release(); }
    }
    private async Task ToggleStageManager(JsonElement trigger, string? selectedDisplay = null)
    {
        bool chooseDisplay = false;
        await configurationGate.WaitAsync(stop.Token);
        try
        {
            var monitors = Array(CurrentView, "monitors").Where(m => Text(m, "id").Length > 0).ToArray();
            var response = await backend.Request("configuration-read", new { }, stop.Token);
            var config = JsonNode.Parse(response.GetProperty("configuration").GetRawText())!.AsObject();
            var preferences = config["preferences"]!.AsObject();
            const string key = NativeSystemPresentation.StagePreference;
            const string displayKey = NativeSystemPresentation.StageDisplayPreference;
            string display = preferences[displayKey]?.GetValue<string>() ?? "";
            bool enabled = preferences[key]?.GetValue<bool>() == true &&
                (display.Length == 0 ? monitors.Length == 1 : monitors.Any(m => Text(m, "id") == display));
            if (selectedDisplay is null && enabled)
            {
                preferences[key] = false;
                await SaveConfiguration(config);
            }
            else if (selectedDisplay is null && monitors.Length > 1) chooseDisplay = true;
            else
            {
                display = selectedDisplay ?? (monitors.Length == 1 ? Text(monitors[0], "id") : "");
                if (display.Length == 0 || !monitors.Any(m => Text(m, "id") == display))
                    throw new InvalidOperationException("找不到该屏幕，请重新选择。");
                preferences[displayKey] = display;
                preferences[key] = true;
                await SaveConfiguration(config);
            }
        }
        finally { configurationGate.Release(); }
        if (chooseDisplay) await Open(NativePopupIds.StageDisplay, trigger);
    }

    private async Task ToggleDockPin(JsonElement command, string? selection = null)
    {
        var targets = NativeDockPin.Targets(Array(CurrentView, "monitors"));
        if (selection is null && targets.Length > 1)
        {
            await send(new { type = "dock-pin-result", dockPinToken = Number(command, "dockPinToken") });
            await Open(NativePopupIds.DockPinDisplay, command);
            return;
        }

        bool pinned;
        long revision;
        string scope;
        await configurationGate.WaitAsync(stop.Token);
        try
        {
            targets = NativeDockPin.Targets(Array(CurrentView, "monitors"));
            var chosen = selection == "all" || selection is null && targets.Length == 1 ? targets :
                targets.Where(screen => Text(screen, "dockPinKey").Equals(selection, StringComparison.OrdinalIgnoreCase)).ToArray();
            if (chosen.Length == 0) throw new InvalidOperationException("找不到该屏幕，请重新选择。");

            var read = await backend.Request("configuration-read", new { }, stop.Token);
            var config = JsonNode.Parse(read.GetProperty("configuration").GetRawText())!.AsObject();
            var preferences = config["preferences"]!.AsObject();
            var saved = NativeDockPin.Read(JsonSerializer.SerializeToElement(preferences), targets);
            bool? requested = selection is null && command.TryGetProperty("dockPinTarget", out var target) &&
                target.ValueKind is JsonValueKind.True or JsonValueKind.False ? target.GetBoolean() : null;
            pinned = NativeDockPin.Change(saved, chosen.Select(screen => Text(screen, "dockPinKey")), requested);
            preferences[NativeDockPin.DisplaysPreference] = NativeDockPin.Write(saved);
            await SaveConfiguration(config);
            revision = config["revision"]!.GetValue<long>();
            scope = selection == "all" ? "全部屏幕的 Dock" : targets.Length == 1 ? "底部dock栏" :
                $"屏幕 {System.Array.IndexOf(targets, chosen[0]) + 1} 的 Dock";
        }
        finally { configurationGate.Release(); }
        await send(new
        {
            type = "card-notice", title = "Dock", text = scope + (pinned ? "已固定" : "已取消固定"),
            dockPinToken = Number(command, "dockPinToken"), dockPinRevision = revision
        });
    }

    private async Task SaveConfiguration(JsonObject config)
    {
        long prior = config["revision"]!.GetValue<long>(); config["revision"] = prior + 1;
        await backend.Request("configuration-write", new { expectedRevision = prior, configuration = config }, stop.Token);
    }
    private async Task EditIcon(string id)
    {
        string? path = await ui.InvokeAsync(() => { var picker = new OpenFileDialog { Title = "选择图标", Filter = "图标或图片|*.ico;*.png;*.jpg;*.jpeg;*.webp;*.exe;*.lnk", CheckFileExists = true }; return picker.ShowDialog() == true ? picker.FileName : null; }); if (path is null) return;
        lock (customIcons) { if (customIcons.Count >= 256 && !customIcons.ContainsKey(id)) throw new InvalidOperationException("自定义图标已达到数量上限。"); customIcons[id] = path; StateStore.AtomicWrite(Path.Combine(deployment.DataDirectory, "custom-icons.json"), JsonSerializer.Serialize(customIcons), null); }
        await send(new { type = "icons-invalidated", keys = new[] { id } });
    }
}
