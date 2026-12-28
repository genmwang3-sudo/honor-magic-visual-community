using MagicCommunity;
using System.Text.Json;
using System.Text.Json.Nodes;
internal static class CenterActionChecks
{
    internal static void Report(string output)
    {
        var empty = JsonSerializer.SerializeToElement(new { });
        var audio = JsonSerializer.SerializeToElement(new { available = true, defaultDeviceId = "device", volume = .65 });
        var state = new NativeSystemPresentationSession.Published(empty, empty, new Dictionary<string, JsonElement> { ["audio"] = audio });
        var checks = new Dictionary<string, bool>();
        Run(checks, state);
        File.WriteAllText(output, JsonSerializer.Serialize(new { allPass = checks.Values.All(x => x), count = checks.Count, checks }));
    }

    internal static void Run(Dictionary<string,bool> checks, NativeSystemPresentationSession.Published state)
    {
        void Check(string name,bool ok){checks[name]=ok;if(!ok)throw new InvalidOperationException(name);}
        JsonElement Json(string text)=>JsonSerializer.Deserialize<JsonElement>(text);
        JsonObject Row(NativeSystemPanel panel,string id)=>panel.Data["rows"]!.AsArray().First(x=>x!["id"]!.GetValue<string>()==id)!.AsObject();
        LayoutChecks(state, Check);
        var unordered = Json("""
            {"notifications":[{"id":"old","createdFileTime":"134375328000000001"},
                {"id":"unknown"},{"id":"new","createdFileTime":"134375328000000002"}]}
            """);
        var notifications = NativeSystemPanel.Build("@magic/notifications", state with {
            Providers = new Dictionary<string, JsonElement> { ["notifications"] = unordered }
        });
        var noticeOrder = notifications.Data["rows"]!.AsArray().Select(row => row!["id"]!.GetValue<string>())
            .Where(id => id.StartsWith("notification:", StringComparison.Ordinal));
        Check("notifications-show-newest-first-and-missing-timestamps-last",
            noticeOrder.SequenceEqual(new[] { "notification:new", "notification:old", "notification:unknown" }));
        foreach(bool on in new[]{false,true})
        {
            var providers=new Dictionary<string,JsonElement>(state.Providers){
                ["wifi"]=JsonSerializer.SerializeToElement(new{interfaces=new[]{new{id="wifi",radioOn=on}}}),
                ["bluetooth"]=JsonSerializer.SerializeToElement(new{available=true,radioAvailable=true,radioOn=on}),
                ["brightness"]=Json("""{"available":true,"displays":[{"id":"display","value":0.43}]}""")};
            var panel=NativeSystemPanel.Build("@magic/quick-settings",state with{Providers=providers});
            Check("quick-radio-state-from-provider-"+on,Row(panel,"quick-network")["active"]!.GetValue<bool>()==on&&Row(panel,"quick-bluetooth")["active"]!.GetValue<bool>()==on);
            Check("quick-radio-tiles-retain-navigation-"+on,panel.Commands["quick-network"].Local=="panel"&&panel.Commands["quick-bluetooth"].Local=="panel");
            Check("quick-brightness-offers-real-display-and-range-"+on,Row(panel,"brightness:display")["control"]!.GetValue<string>()=="range"&&Row(panel,"brightness:display")["value"]!.GetValue<double>()==.43&&panel.Commands["brightness:display"].Operation=="brightness-action"&&panel.Commands["brightness:display"].Arguments["displayId"]!.GetValue<string>()=="display");
            Check("quick-volume-offers-real-endpoint-and-range-"+on,Row(panel,"volume:device")["control"]!.GetValue<string>()=="range"&&panel.Commands["volume:device"].Arguments["deviceId"]!.GetValue<string>()=="device");
        }
        var bluetoothDevices = Json("""
            {"devices":[
                {"id":"speaker","name":"Speaker","paired":true,"connected":false,"connectUsingWindows":true},
                {"id":"headphones","name":"Headphones","paired":true,"connected":true,"connectUsingWindows":true},
                {"id":"mouse","name":"Mouse","paired":true,"connected":false},
                {"id":"new","name":"New device","paired":false,"connected":false,"connectUsingWindows":true}
            ]}
            """);
        var bluetoothPanel = NativeSystemPanel.Build("@magic/bluetooth-popup", state with
        {
            Providers = new Dictionary<string, JsonElement>(state.Providers) { ["bluetooth"] = bluetoothDevices }
        });
        var audioConnect = bluetoothPanel.Commands["connect:speaker"];
        Check("bluetooth-audio-reconnect-opens-windows-settings",
            audioConnect.Local == "bluetooth-connect-windows" && audioConnect.Operation.Length == 0 &&
            Row(bluetoothPanel, "connect:speaker")["label"]!.GetValue<string>() == "在 Windows 中连接");
        var mouseConnect = bluetoothPanel.Commands["connect:mouse"];
        Check("bluetooth-other-devices-retain-direct-connection",
            mouseConnect.Operation == "bluetooth-action" && mouseConnect.Local.Length == 0 &&
            mouseConnect.Arguments["deviceId"]!.GetValue<string>() == "mouse");
        Check("bluetooth-audio-pairing-and-disconnect-still-follow-state",
            bluetoothPanel.Commands.ContainsKey("pair:new") && !bluetoothPanel.Commands.ContainsKey("connect:new") &&
            bluetoothPanel.Commands.ContainsKey("disconnect:headphones") && !bluetoothPanel.Commands.ContainsKey("connect:headphones"));
        var absent=NativeSystemPanel.Build("@magic/quick-settings",state with{Providers=new Dictionary<string,JsonElement>()});
        Check("quick-no-phantom-brightness",!absent.Commands.Keys.Any(x=>x.StartsWith("brightness:"))&&!Row(absent,"brightness-unavailable")["enabled"]!.GetValue<bool>());
        Check("quick-unknown-radios-are-not-on",!Row(absent,"quick-network")["active"]!.GetValue<bool>()&&!Row(absent,"quick-bluetooth")["active"]!.GetValue<bool>()&&Row(absent,"quick-network")["label"]!.GetValue<string>().Contains("未知"));
        foreach(string notification in new[]{"""{"available":false,"canClearAll":true,"access":"allowed"}""","""{"available":true,"canClearAll":true,"access":"denied"}""","""{"available":true,"canClearAll":false,"access":"allowed"}"""})
            Check("clear-denied-"+notification,!NativeSystemPanel.Build("@magic/notifications",state with{Providers=new Dictionary<string,JsonElement>{{"notifications",Json(notification)}}}).Commands.ContainsKey("clear"));
        var displays=Json("""{"available":true,"displays":[{"id":"secondary","monitorId":"2","primary":false,"available":true,"value":0.7,"diagonalInches":27},{"id":"primary","monitorId":"1","primary":true,"available":true,"value":0.4},{"id":"unsupported","monitorId":"3","primary":false,"available":false,"value":0,"widthPx":2560,"heightPx":1440}]}""");
        var perScreen=NativeSystemPanel.Build("@magic/quick-settings",state with{Providers=new Dictionary<string,JsonElement>{{"brightness",displays}}});
        var rangeRows=perScreen.Data["rows"]!.AsArray().Where(r=>r!["id"]!.GetValue<string>().StartsWith("brightness:")).ToArray();
        Check("per-screen-primary-first",rangeRows.Length==3&&rangeRows[0]!["id"]!.GetValue<string>()=="brightness:primary"&&rangeRows[0]!["label"]!.GetValue<string>()=="亮度-主屏幕");
        Check("per-screen-secondary-size",Row(perScreen,"brightness:secondary")["label"]!.GetValue<string>().Contains("27 英寸"));
        Check("per-screen-unknown-size-resolution",Row(perScreen,"brightness:unsupported")["label"]!.GetValue<string>().Contains("2560×1440"));
        Check("unsupported-screen-retained-disabled",Row(perScreen,"brightness:unsupported")["control"]!.GetValue<string>()=="range"&&!Row(perScreen,"brightness:unsupported")["enabled"]!.GetValue<bool>()&&!perScreen.Commands.ContainsKey("brightness:unsupported"));
        Check("screen-actions-do-not-cross-targets",perScreen.Commands["brightness:primary"].Arguments["displayId"]!.GetValue<string>()=="primary"&&perScreen.Commands["brightness:secondary"].Arguments["displayId"]!.GetValue<string>()=="secondary");
        var cached=Json("""{"available":true,"displays":[{"id":"internal","transport":"wmi","primary":true,"available":true,"value":0.45},{"id":"ddc:10:screen","transport":"ddc","available":true,"value":0.62}]}""");
        var openingState=state with{Providers=new Dictionary<string,JsonElement>(state.Providers){["brightness"]=cached}};
        foreach (bool displayView in new[] { false,true })
        {
            var opening=NativeSystemPanel.Build("@magic/quick-settings",openingState,displayView:displayView,brightnessDiscovering:true);
            Check("discovery-keeps-internal-brightness-"+displayView,opening.Commands.ContainsKey("brightness:internal"));
            var external=Row(opening,"brightness:ddc:10:screen");
            Check("discovery-keeps-external-value-but-withholds-obsolete-target-"+displayView,
                !opening.Commands.ContainsKey("brightness:ddc:10:screen")&&!external["enabled"]!.GetValue<bool>()&&external["value"]!.GetValue<double>()==.62);
            if(!displayView) Check("discovery-does-not-disable-volume",opening.Commands.ContainsKey("volume:device"));
            var refreshed=Json("""{"available":true,"displays":[{"id":"ddc:11:screen","transport":"ddc","available":true,"value":0.63}]}""");
            var ready=NativeSystemPanel.Build("@magic/quick-settings",openingState with{Providers=new Dictionary<string,JsonElement>(openingState.Providers){["brightness"]=refreshed}},displayView:displayView);
            Check("completed-discovery-exposes-only-current-hardware-target-"+displayView,!ready.Commands.ContainsKey("brightness:ddc:10:screen")&&ready.Commands["brightness:ddc:11:screen"].Arguments["displayId"]!.GetValue<string>()=="ddc:11:screen");
        }
        Check("control-center-notification-navigation",perScreen.Commands["focus-settings"].Local=="panel"&&perScreen.Commands["focus-settings"].Arguments["kind"]!.GetValue<string>()=="@magic/notifications");
        foreach(bool quiet in new[]{false,true}){
            var notices=NativeSystemPanel.Build("@magic/notifications",state,notificationQuiet:quiet);var row=Row(notices,"focus");
            Check("magic-quiet-label-and-blue-state-"+quiet,row["active"]!.GetValue<bool>()==quiet&&row["label"]!.GetValue<string>()=="免打扰");
            Check("magic-quiet-offered-local-only-"+quiet,notices.Commands["focus"].Local=="notification-quiet"&&notices.Commands["focus"].Operation==""&&notices.Commands["focus"].Arguments["enabled"]!.GetValue<bool>()==!quiet);
        }
    }

    private static void LayoutChecks(NativeSystemPresentationSession.Published state, Action<string, bool> check)
    {
        var folder = Path.Combine(Path.GetTempPath(), "Magic-ControlCenter-" + Guid.NewGuid().ToString("N"));
        NativeControlCenter NewStore() => new(folder, (path, json, _) => File.WriteAllText(path, json));
        var store = NewStore();
        var raw = new JsonObject { ["toolbarModules"] = NativeSystemPresentation.ToolbarModuleCatalog() };
        JsonElement Projection() => JsonSerializer.SerializeToElement(raw);
        NativeControlCenter.View View(bool editor = true) => store.Snapshot(Projection(), editor);
        bool Apply(string verb, string id, string dest = "", bool after = false, bool editing = true) =>
            store.Apply(Projection(), new(verb, id, dest, after), editing);
        var defaults = View(false);
        check("control-center-default-nine-in-approved-order", defaults.Placed.Select(row => row.Id).SequenceEqual(new[]
        {
            "magic.network", "magic.bluetooth", NativeControlCenter.MobileHotspot, NativeControlCenter.Display, NativeControlCenter.Focus, "magic.keyboard",
            "magic.battery", "magic.power-menu", NativeControlCenter.Stage
        }));
        var normal = NativeSystemPanel.Build("@magic/quick-settings", state, windowsQuiet: true, controlCenter: defaults);
        var normalRows = normal.Data["rows"]!.AsArray();
        const string stageTile = "center:tile:" + NativeControlCenter.Stage;
        var stageEnabled = NativeSystemPanel.Build("@magic/quick-settings", state, controlCenter: defaults, stageEnabled: true);
        check("control-center-reflects-magic-quiet-and-stage-state",
            normalRows.Count(row => row!["control"]!.GetValue<string>() == "center-tile") == 9 &&
            !normalRows.Single(row => row!["id"]!.GetValue<string>() == "focus-settings")!["active"]!.GetValue<bool>() &&
            !normalRows.Single(row => row!["id"]!.GetValue<string>() == stageTile)!["active"]!.GetValue<bool>() &&
            normal.Commands[stageTile].Local == "stage-toggle" &&
            stageEnabled.Data["rows"]!.AsArray().Single(row => row!["id"]!.GetValue<string>() == stageTile)!["active"]!.GetValue<bool>() &&
            normal.Commands["center:tile:magic.battery"].Arguments["view"]!.GetValue<string>() == "power");
        check("control-center-offered-subviews-return-in-place",
            NativeSystemPanel.Build("@magic/quick-settings", state, powerView: true, centerSubview: true).Commands["center-back"].Local == "center-view" &&
            NativeSystemPanel.Build("@magic/quick-settings", state, displayView: true, centerSubview: true).Commands["display-back"].Local == "center-view");
        var editor = NativeSystemPanel.Build("@magic/quick-settings", state, controlCenter: View());
        check("control-center-editor-keeps-edit-and-controls-catalog",
            editor.Data["centerEditing"]!.GetValue<bool>() &&
            editor.Commands[NativeControlCenter.Edit].Arguments["editing"]!.GetValue<bool>() == false &&
            !editor.Commands.Keys.Any(key => key.StartsWith("volume:", StringComparison.Ordinal)) &&
            editor.Commands.ContainsKey("center:add:magic.tray"));

        var firstTwo = View().Available.Take(2).Select(row => row.Id).ToArray();
        check("control-center-no-forged-moves", !Apply("move-placed", "magic.network", "not:offered") &&
            !Apply("add", firstTwo[0], editing: false));
        check("control-center-catalog-order-independent",
            Apply("move-catalog", firstTwo[1], firstTwo[0]) && View().Available.First().Id == firstTwo[1] &&
            View().Placed.Select(row => row.Id).SequenceEqual(defaults.Placed.Select(row => row.Id)));
        store = NewStore();
        check("control-center-catalog-order-survives-restart", View().Available.First().Id == firstTwo[1]);
        check("control-center-placed-move-and-remove",
            Apply("move-placed", "magic.network", "magic.battery", after: true) &&
            View().Placed[6].Id == "magic.network" && Apply("remove", "magic.network", editing: false) &&
            View().Available.Any(row => row.Id == "magic.network") && View().Placed.Length == 8);

        var modules = raw["toolbarModules"]!.AsArray();
        var plugin = new JsonObject
        {
            ["id"] = "extension:fixture", ["label"] = "测试扩展 · 外部扩展", ["icon"] = "CgExtensionAdd",
            ["extensionId"] = "fixture", ["centerAction"] = true
        };
        modules.Add(plugin);
        check("control-center-new-plugin-follows-toolbar-catalog",
            View().Available.Last().Id == "extension:fixture" && Apply("add", "extension:fixture"));
        check("control-center-registered-extension-has-host-action",
            NativeSystemPanel.Build("@magic/quick-settings", state, controlCenter: View(false))
                .Commands["center:tile:extension:fixture"].Arguments["extension"]!.GetValue<string>() == "fixture");
        modules.Remove(plugin);
        var withoutPlugin = View().Placed.Length;
        plugin["label"] = "已改名 · 外部扩展";
        modules.Add(plugin);
        store = NewStore();
        check("control-center-hidden-plugin-restored-in-same-slot",
            View().Placed.Length == withoutPlugin + 1 && View().Placed.Last().Label == "已改名");
        for(int index = 0; index < 64; index++)
            modules.Add(new JsonObject { ["id"] = $"extension:owned-{index}", ["label"] = $"扩展 {index}",
                ["icon"] = "CgExtensionAdd", ["extensionId"] = $"owned-{index}" });
        foreach (var candidate in View().Available)
            check("control-center-may-add-" + candidate.Id, Apply("add", candidate.Id));
        var all = View();
        var crowded = NativeSystemPanel.Build("@magic/quick-settings", state, controlCenter: all);
        var music = NativeSystemPanel.Build("@magic/quick-settings", state, controlCenter: View(false))
            .Commands["center:tile:magic.music"];
        check("control-center-music-opens-existing-music-panel", music.Local == "panel" &&
            music.Arguments["kind"]!.GetValue<string>() == "@magic/media-popup" &&
            music.Arguments["nativeMusicView"]!.GetValue<bool>());
        check("control-center-offers-all-bar-modules-without-eight-item-limit", all.Placed.Length > 80 &&
            all.Available.Length == 0 && crowded.Data["rows"]!.AsArray().Count(row => row!["control"]!.GetValue<string>() == "center-tile") == all.Placed.Length);
    }

}
