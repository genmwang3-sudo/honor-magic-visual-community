using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace MagicCommunity;

// Renderer rows carry opaque offered command IDs. Windows identities and action
// arguments remain in this adapter; click payloads cannot choose HWNDs or APIs.
internal sealed partial class NativeSystemPanel
{
    internal const string BluetoothSettingsUri = "ms-settings:bluetooth";
    internal sealed record Command(string Operation, JsonObject Arguments, string Local = "", string ValueField = "", bool BooleanValue = false);
    internal JsonObject Data { get; } = new() { ["rows"] = new JsonArray() };
    internal Dictionary<string, Command> Commands { get; } = new(StringComparer.Ordinal);
    private JsonArray Rows => Data["rows"]!.AsArray();
    internal void Add(string id, string label, string detail = "", Command? command = null, string control = "button", bool active = false, double value = 0, string? image = null)
    {
        if (Rows.Count >= 192) return;
        if(control=="slider")control="range"; if(control=="radio")control="button"; if(control=="toggle")value=active?1:0;
        if (label.Length > 256) label = label[..256]; if (detail.Length > 512) detail = detail[..512];
        Rows.Add(new JsonObject { ["id"] = id, ["label"] = label, ["detail"] = detail, ["enabled"] = command is not null, ["control"] = control, ["active"] = active, ["value"] = value, ["image"] = image ?? "" });
        if (command is not null) Commands.Add(id, command);
    }
    internal static string Text(JsonElement value, string key, string fallback = "") => value.ValueKind == JsonValueKind.Object && value.TryGetProperty(key, out var field) && field.ValueKind == JsonValueKind.String ? field.GetString() ?? fallback : fallback;
    internal static bool Flag(JsonElement value, string key) => value.ValueKind == JsonValueKind.Object && value.TryGetProperty(key, out var field) && field.ValueKind == JsonValueKind.True;
    internal static double Number(JsonElement value, string key, double fallback = 0) => value.ValueKind == JsonValueKind.Object && value.TryGetProperty(key, out var field) && field.ValueKind == JsonValueKind.Number && field.TryGetDouble(out double n) && double.IsFinite(n) ? n : fallback;
    internal static JsonElement[] Array(JsonElement value, string key) => value.ValueKind == JsonValueKind.Object && value.TryGetProperty(key, out var field) && field.ValueKind == JsonValueKind.Array ? field.EnumerateArray().ToArray() : [];
    internal static JsonElement Object(JsonElement value, string key) => value.ValueKind == JsonValueKind.Object && value.TryGetProperty(key, out var field) && field.ValueKind == JsonValueKind.Object ? field : default;
    internal static Command Backend(string operation, object arguments, string valueField = "", bool boolean = false) => new(operation, JsonSerializer.SerializeToNode(arguments)!.AsObject(), ValueField: valueField, BooleanValue: boolean);
    internal static Command Local(string action, object? arguments = null) => new("", arguments is null ? new() : JsonSerializer.SerializeToNode(arguments)!.AsObject(), action);
    private static readonly ConcurrentDictionary<string, (string Name, string Friendly)> ApplicationNames = new(StringComparer.OrdinalIgnoreCase);

    private static string TrayApplicationName(JsonElement icon)
    {
        string name = Text(icon, "appName");
        if (!string.IsNullOrWhiteSpace(name)) return name.Trim();
        return ApplicationName(Text(icon,"executable"),"未命名应用");
    }

    internal static string ApplicationName(string path,string fallback,bool allowExecutableFallback=true)
    {
        string stem=Path.GetFileNameWithoutExtension(path);
        if(string.IsNullOrWhiteSpace(stem))return fallback;
        if (ApplicationNames.TryGetValue(path, out var name)) return allowExecutableFallback ? name.Name : name.Friendly.Length>0 ? name.Friendly : fallback;
        if (ApplicationNames.Count >= 256 || !Path.IsPathFullyQualified(path) || path.StartsWith(@"\\", StringComparison.Ordinal))
            return allowExecutableFallback ? stem : fallback;

        // Retain provenance so media can request a human name without changing
        // the existing tray/Dock executable fallback or adding another cache.
        var resolved = ApplicationNames.GetOrAdd(path, executable =>
        {
            try
            {
                if (new DriveInfo(Path.GetPathRoot(executable)!).DriveType == DriveType.Fixed)
                {
                    var info = FileVersionInfo.GetVersionInfo(executable);
                    string product=info.ProductName?.Trim()??"",description=info.FileDescription?.Trim()??"";
                    string file=Path.GetFileName(executable),baseName=Path.GetFileNameWithoutExtension(executable);
                    bool Friendly(string value)=>value.Length>0&&!value.Equals(file,StringComparison.OrdinalIgnoreCase)&&!value.Equals(baseName,StringComparison.OrdinalIgnoreCase);
                    string friendly=Friendly(product)?product:Friendly(description)?description:"";
                    string legacy=product.Length>0?product:description.Length>0?description:stem;
                    return (legacy,friendly);
                }
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException or System.Security.SecurityException) { }
            return (stem,"");
        });
        return allowExecutableFallback ? resolved.Name : resolved.Friendly.Length>0 ? resolved.Friendly : fallback;
    }

    internal sealed record HonorView(HonorPerformance.State? State = null, bool Expanded = false, bool Busy = true)
    {
        internal void AddTo(NativeSystemPanel panel)
        {
            if (!Busy && State is not { Current: >= 0 })
            {
                if (State?.Action == HonorPerformance.Recovery.Unavailable)
                {
                    panel.Add("honor-mode", "荣耀性能模式", "暂不可用", null);
                    return;
                }
                var (label, action) = State?.Action switch
                {
                    HonorPerformance.Recovery.Authorize => ("授权读取", "honor-authorize"),
                    HonorPerformance.Recovery.Manager => ("打开管家", "honor-power"),
                    _ => ("重试", "honor-refresh")
                };
                panel.Add("honor-mode", "荣耀性能模式", label, Local(action));
                return;
            }
            string badge = Busy ? (State == null ? "读取中" : "切换中") :
                State!.Current == 4 ? "静音" : State.Name;
            panel.Add("honor-mode", "荣耀性能模式", badge + (Busy ? "" : Expanded ? " ︿" : " ﹀"),
                Busy ? null : Local("honor-expand"));
            if (!Expanded || State == null) return;
            foreach (var mode in State.Modes)
            {
                bool active = State.Current == mode.Id;
                string reason = active ? " · 当前" : mode.Available ? "" : " · " + mode.Reason;
                panel.Add("honor-choice:" + mode.Id, mode.Name + "模式" + reason,
                    command: !Busy && !active && mode.Available ? Local("honor-select", new { mode = mode.Id }) : null, active: active);
            }
            if (!Busy && State.Current >= 0) panel.Add("honor-refresh", "刷新可用模式", command: Local("honor-refresh"));
        }
    }

    internal static NativeSystemPanel Build(string kind, NativeSystemPresentationSession.Published state, bool powerView = false, bool notificationQuiet = false, bool displayView = false, bool honorServices = false, bool brightnessDiscovering = false, bool windowsQuiet = false,
        NativeControlCenter.View? controlCenter = null, bool centerSubview = false, bool stageEnabled = false, JsonElement stageDisplays = default, NativeMobileHotspotState? mobileHotspot = null, HonorView? honorMode = null,
        bool? pendingTheme = null, bool? resolvedTheme = null)
    {
        kind=NativePopupIds.Canonical(kind);
        if (kind is NativePopupIds.StageDisplay or NativePopupIds.DockPinDisplay)
            return BuildDisplaySelector(stageDisplays, kind == NativePopupIds.DockPinDisplay);
        if(kind=="@magic/notifications")return Notifications(state,new(Quiet:notificationQuiet),false,windowsQuiet,false,false);
        var panel = new NativeSystemPanel();
        panel.Data["title"]=kind switch{"@magic/system-tray"=>"系统托盘","@magic/keyboard-selector"=>"键盘布局","@magic/calendar-popup"=>"日历","@magic/user-menu"=>"用户菜单","@magic/notifications"=>"通知中心","@magic/bluetooth-popup"=>"蓝牙","@magic/network-popup"=>"网络","@magic/media-popup"=>"音量与媒体","@magic/quick-settings"=>"快捷设置","@magic/power-menu"=>"电源","@magic/task-switcher"=>"窗口切换",_=>"系统面板"};
        JsonElement Provider(string name) => state.Providers.GetValueOrDefault(name);
        void Setting(string id, string label, string uri) => panel.Add(id, label, command: Local("settings-uri", new { uri }));
        var audio = Provider("audio");
        void Audio()
        {
            string device = Text(audio, "defaultDeviceId");
            if (Flag(audio, "available"))
            {
                panel.Add("volume:" + device, "音量", Text(audio, "defaultDeviceName"), Backend("audio-action", new { action = "set-volume", deviceId = device }, "value"), "slider", value: Number(audio, "volume"));
                bool muted = Flag(audio, "muted");
                panel.Add("mute:" + device, muted ? "取消静音" : "静音", command: Backend("audio-action", new { action = "set-mute", deviceId = device }, "value", true), control: "toggle", active: muted);
                foreach (var item in Array(audio, "devices")) panel.Add("default:" + Text(item, "id"), Text(item, "name"), Text(item, "id") == device ? "当前输出设备" : "", Flag(audio, "canSelectDefault") ? Backend("audio-default-device", new { deviceId = Text(item, "id") }) : null, "radio", Text(item, "id") == device);
            }
            else panel.Add("audio-unavailable", "音频设备暂不可用");
        }
        void Brightness()
        {
            var brightness=Provider("brightness");var displays=Array(brightness,"displays").OrderByDescending(d=>Flag(d,"primary")).ThenBy(d=>Text(d,"monitorId"),StringComparer.Ordinal).ToArray();
            int secondary=0,secondaryCount=displays.Count(d=>!Flag(d,"primary"));
            foreach(var display in displays){
                string id=Text(display,"id");if(id.Length==0)continue;
                bool primary=Flag(display,"primary")||!display.TryGetProperty("primary",out _)&&displays.Length==1;
                string name=primary?"亮度-主屏幕":"亮度-副屏"+(secondaryCount>1?(++secondary).ToString():"");
                double inches=Number(display,"diagonalInches");int w=(int)Number(display,"widthPx"),h=(int)Number(display,"heightPx");
                if(!primary)name+=inches is >0 and <=150?"（约"+inches.ToString("0.#",System.Globalization.CultureInfo.InvariantCulture)+" 英寸）":w>0&&h>0?$"（{w}×{h}）":"";
                double level=Number(display,"value",double.NaN);bool available=double.IsFinite(level)&&level>=0&&level<=1&&(display.TryGetProperty("available",out _)?Flag(display,"available"):Flag(brightness,"available"));
                // A full read can replace DDC handles and their command IDs.
                // Keep the last value on screen, but wait for a valid target.
                bool waiting = brightnessDiscovering && Text(display, "transport") != "wmi";
                panel.Add("brightness:" + id, name,
                    waiting ? "正在读取外接屏亮度…" : available ? "" : "此屏幕未提供可用硬件亮度接口",
                    available && !waiting ? Backend("brightness-action", new { displayId = id }, "value") : null,
                    "range", value: available ? level : 0);
            }
            if (displays.Length == 0)
            {
                if (brightnessDiscovering) panel.Add("brightness-unavailable", "正在读取显示器亮度…");
                else panel.Add("brightness-unavailable", "亮度调节暂不可用", "此显示器未提供受支持的亮度接口；可打开显示设置调整");
            }
        }
        switch (kind)
        {
            case "@magic/system-tray":
                panel.Commands.Add("@layout:tray-grid", Local("tray-view", new { list = false }));
                panel.Commands.Add("@layout:tray-list", Local("tray-view", new { list = true }));
                foreach (var icon in Array(Provider("tray"), "icons"))
                {
                    if (panel.Rows.Count >= 192) break;
                    string id = Text(icon, "id"), label = Text(icon, "tooltip");
                    if (string.IsNullOrWhiteSpace(label)) label = TrayApplicationName(icon);
                    panel.Add("tray:" + id, label, command: Local("tray", new { iconId = id, stableId = Text(icon, "stableId") }),
                        control: "tray", active: Flag(icon, "promoted"), image: "native-tray");
                    var row = panel.Rows.Last()!.AsObject();
                    row["imageVersion"] = Text(icon, "imageVersion");
                    row["lowerMenu"] = Flag(icon, "lowerMenu");
                    row["nativeTrayId"] = id;
                    row["nativeTrayVersion"] = Number(icon, "callbackVersion", -1);
                    row["ownerHwnd"] = ulong.TryParse(Text(icon, "ownerHwnd"), out var hwnd) ? hwnd : 0;
                }
                break;
            case "@magic/keyboard-selector":
                panel.Data.Remove("rows");
                var layouts = new JsonArray();
                foreach (var item in Array(Provider("input"), "layouts"))
                {
                    string id = Text(item, "id");
                    bool selectable = !item.TryGetProperty("selectable", out var enabled) || enabled.ValueKind != JsonValueKind.False;
                    string method = Text(item, "methodName", Text(item, "locale"));
                    layouts.Add(new JsonObject
                    {
                        ["id"] = id, ["handle"] = id, ["language"] = Text(item, "name"),
                        ["name"] = Flag(item, "desktopScope") ? method + " · 当前桌面" : method,
                        ["active"] = Flag(item, "selected"), ["selectable"] = selectable
                    });
                    if (selectable && id.Length > 0)
                        panel.Commands[id] = id.StartsWith("profile:", StringComparison.Ordinal)
                            ? Backend("input-profile-select", new { profileId = id["profile:".Length..], scope = "current-desktop" })
                            : Backend("input-select", new { layoutId = id });
                }
                panel.Data["layouts"] = layouts;
                break;
            case "@magic/calendar-popup": case "@magic/user-menu": panel.Data.Remove("rows"); break;
            case "@magic/bluetooth-popup":
                var bluetooth = Provider("bluetooth"); panel.Add("bluetooth", Flag(bluetooth,"radioAvailable")?"蓝牙":"蓝牙（状态未知）", command: Flag(bluetooth,"radioAvailable")?Backend("bluetooth-action", new { action = "radio" }, "value", true):null, control: "toggle", active: Flag(bluetooth, "radioOn"));
                if (!Flag(bluetooth, "radioAvailable")) panel.Add("bt-status", "蓝牙状态暂不可用", "点击刷新重新读取，当前不代表蓝牙已关闭");
                else if (Flag(bluetooth, "devicesIncomplete")) panel.Add("bt-status", "部分设备暂未响应", "蓝牙开关状态已更新，可刷新设备列表");
                foreach (var item in Array(bluetooth, "devices"))
                {
                    string id = Text(item, "id"); bool connected = Flag(item, "connected"), paired = Flag(item, "paired");
                    panel.Add("device:" + id, Text(item, "name"), connected ? "已连接" : paired ? "已配对" : "可用设备");
                    var deviceRow=panel.Rows.Last()!.AsObject();deviceRow["deviceIcon"]=Text(item,"deviceIcon","TbBluetooth");
                    double deviceBattery=Number(item,"batteryPercent",-1);if(deviceBattery>=0&&deviceBattery<=100)deviceRow["batteryPercent"]=deviceBattery;
                    if (paired) panel.Add("forget:" + id, "删除设备", command: Backend("bluetooth-unpair", new { deviceId = id }));
                    if (!paired) panel.Add("pair:" + id, "配对", command: Backend("bluetooth-action", new { action = "pair", deviceId = id }));
                    else if (connected) panel.Add("disconnect:" + id, "断开连接", command: Backend("bluetooth-action", new { action = "disconnect", deviceId = id }));
                    else if (Flag(item, "connectUsingWindows"))
                        panel.Add("connect:" + id, "在 Windows 中连接", command: Local("bluetooth-connect-windows"));
                    else panel.Add("connect:" + id, "连接", command: Backend("bluetooth-action", new { action = "connect", deviceId = id }));
                }
                panel.Add("bt-discover", "刷新设备", command: Local("bluetooth-refresh"));
                panel.Add("bt-find", "查找新设备", command: Backend("bluetooth-action", new { action = "discover" }));
                Setting("bt-settings", "蓝牙设置", BluetoothSettingsUri); break;
            case "@magic/network-popup":
                panel.Network(Provider("wifi"));
                Setting("network-settings", "网络设置", "ms-settings:network-wifi"); break;
            case "@magic/media-popup":
                foreach (var item in Array(Provider("media"), "sessions"))
                {
                    string id = Text(item, "id"); panel.Add("track:" + id, Text(item, "title"), Text(item, "artist"));
                    panel.Add("player:" + id + ":prev", "上一首", command: Flag(item, "canPrevious") ? Backend("media-action", new { sessionId = id, action = "previous" }) : null);
                    panel.Add("player:" + id + ":play", Number(item, "status") == 4 ? "暂停" : "播放", command: Backend("media-action", new { sessionId = id, action = "toggle" }), active: Number(item, "status") == 4);
                    panel.Add("player:" + id + ":next", "下一首", command: Flag(item, "canNext") ? Backend("media-action", new { sessionId = id, action = "next" }) : null);
                }
                Audio();
                var microphone = Provider("microphone"); if (Flag(microphone, "available")) { string input = Text(microphone, "defaultDeviceId"); panel.Add("volume:microphone", "麦克风音量", Text(microphone, "defaultDeviceName"), Backend("microphone-action", new { action = "set-volume", deviceId = input }, "value"), "slider", value: Number(microphone, "volume")); panel.Add("mute:microphone", "麦克风静音", command: Backend("microphone-action", new { action = "set-mute", deviceId = input }, "value", true), control: "toggle", active: Flag(microphone, "muted")); }
                var mixer = Provider("mixer"); foreach (var session in Array(mixer, "sessions")) { string id = Text(session, "id"), device = Text(mixer, "deviceId"); panel.Add("session:" + id, Text(session, "name"), command: Backend("mixer-action", new { action = "set-volume", deviceId = device, sessionId = id }, "value"), control: "slider", value: Number(session, "volume")); panel.Add("mute:session:" + id, "静音", command: Backend("mixer-action", new { action = "set-mute", deviceId = device, sessionId = id }, "value", true), control: "toggle", active: Flag(session, "muted")); }
                Setting("audio-settings", "声音设置", "ms-settings:sound"); break;
            case "@magic/quick-settings" when powerView:
                var power=Object(state.SystemSample,"power");double battery=Number(power,"batteryPercent",-1);
                panel.Data["nativePowerView"]=true;panel.Data["view"]="power";
                panel.Add("power-status",battery<0?"电源状态":battery.ToString("0")+"%",Number(power,"acLineStatus")==1?"已连接电源":"使用电池");
                var powerStatus=panel.Rows.Last()!.AsObject();powerStatus["batteryPercent"]=battery;powerStatus["acConnected"]=Number(power,"acLineStatus")==1;
                panel.Add("power-mode","Windows 电源模式",Text(power,"mode") switch{"efficiency"=>"更长续航","balanced"=>"平衡","performance"=>"最佳性能",_=>"暂不可用"},Local("settings-uri",new{uri="ms-settings:powersleep"}));
                string saver=power.ValueKind==JsonValueKind.Object&&power.TryGetProperty("powerSaver",out var saverValue)&&saverValue.ValueKind==JsonValueKind.Number&&saverValue.TryGetInt32(out int saverFlag)&&saverFlag is 0 or 1?(saverFlag==1?"已开启":"已关闭"):"暂不可用";
                panel.Add("saver","Windows 节电模式",saver,Local("settings-uri",new{uri="ms-settings:powersleep"}));
                if (honorServices) (honorMode ?? new HonorView()).AddTo(panel);
                foreach(var item in Array(power,"batteries")){
                    string name=Text(item,"name");double health=Number(item,"healthPercent",-1),cycles=Number(item,"cycleCount",-1);
                    panel.Add("battery:"+Text(item,"id"),name.Length>0?name:"电池信息",$"电池健康度 {(health>=0?health.ToString("0")+"%":"暂不可用")} · 循环次数 {(cycles>=0?cycles.ToString("0"):"暂不可用")}");
                    var healthRow=panel.Rows.Last()!.AsObject();healthRow["healthPercent"]=health;healthRow["cycleCount"]=cycles;
                }
                if(!Array(power,"batteries").Any()&&Number(power,"batteryPercent",-1)>=0)panel.Add("battery:unknown","电池信息","电池健康度 暂不可用 · 循环次数 暂不可用");
                if(honorServices && honorMode?.State?.Action != HonorPerformance.Recovery.Unavailable)
                    panel.Add("honor-manager","荣耀电脑管家","打开管家",Local("honor-power"));
                if (centerSubview)
                {
                    panel.Data["centerSubview"] = true;
                    panel.Add("center-back", "返回控制中心", command: Local("center-view", new { view = "home" }));
                }
                break;
            case "@magic/quick-settings":
                if(displayView){
                    panel.Data["nativeDisplayView"]=true;panel.Data["title"]="显示与亮度";
                    bool dark = pendingTheme ?? resolvedTheme ?? NativeAppearanceSettings.IsDark;
                    panel.Add("appearance-theme",dark?"深色模式":"浅色模式","与 Windows 及设置页同步",Local("appearance-theme",new{dark=!dark}),"toggle",dark);
                    // Keep full contrast, but there is no executable command while pending.
                    if (pendingTheme.HasValue) panel.Commands.Remove("appearance-theme");
                    Brightness();
                    Setting("night-settings","Windows 夜间模式设置","ms-settings:nightlight");
                    panel.Data["centerSubview"] = centerSubview;
                    panel.Add("display-back", "返回控制中心", command: centerSubview ? Local("center-view", new { view = "home" })
                        : Local("panel", new { kind = "@magic/quick-settings" }));
                    break;
                }
                var center = controlCenter ?? NativeControlCenter.Defaults();
                panel.AddControlCenter(center, Provider("wifi"), Provider("bluetooth"), notificationQuiet, stageEnabled, DockPinned(stageDisplays), mobileHotspot ?? new());
                if (!center.Editing) { Brightness(); Audio(); }
                panel.Add("quick-power", "电源", command: Local("panel", new { kind = "@magic/power-menu" }));
                Setting("quick-settings", "系统设置", "ms-settings:");
                break;
            case "@magic/power-menu":
                foreach(var action in new[]{("lock","锁定"),("sleep","睡眠"),("restart","重新启动"),("shutdown","关机"),("settings","设置"),("exit","退出社区版")})panel.Add(action.Item1,action.Item2,command:Local("power",new{action=action.Item1}));break;
            case "@magic/task-switcher":
                foreach (var item in Array(state.Snapshot, "windows")) panel.Add("window:" + Text(item, "hwnd"), Text(item, "title"), command: Backend("window-action", new { windowId = Text(item, "id"), action = "activate" }), image: Text(item, "executable")); break;
            default: throw new InvalidDataException("Unsupported independent panel.");
        }
        return panel;
    }
    private static NativeSystemPanel BuildDisplaySelector(JsonElement view, bool dockPin)
    {
        var panel = new NativeSystemPanel();
        panel.Data["title"] = dockPin ? "选择要固定 Dock 的屏幕" : "选择台前调度屏幕";
        var monitors = Array(view, "monitors");
        if (dockPin) monitors = NativeDockPin.Targets(monitors);
        for (int i = 0; i < monitors.Length; i++)
        {
            var monitor = monitors[i];
            var id = Text(monitor, "id");
            if (id.Length == 0) continue;
            var rect = Object(monitor, "rect");
            var size = $"{Number(rect, "right")-Number(rect, "left"):0} × {Number(rect, "bottom")-Number(rect, "top"):0}";
            var label = Flag(monitor, "primary") ? $"屏幕 {i+1} · 主屏幕" : $"屏幕 {i+1}";
            if (dockPin)
                panel.Add($"dock-pin-display:{i}", label, size,
                    Local("dock-pin-display", new { key = Text(monitor, "dockPinKey") }),
                    control: "toggle", active: Flag(monitor, "dockPinned"));
            else
                panel.Add($"stage-display:{i}", label, size, Local("stage-display", new { id }));
        }
        if (dockPin && monitors.Length > 1)
        {
            bool all = monitors.All(screen => Flag(screen, "dockPinned"));
            panel.Add("dock-pin-all", all ? "取消全部固定" : "启动全部", command: Local("dock-pin-display", new { key = "all" }));
        }
        return panel;
    }
}
