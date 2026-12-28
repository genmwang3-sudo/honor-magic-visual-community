using System.Text.Json;
using System.Text.Json.Nodes;

namespace MagicCommunity;

internal sealed partial class NativeSystemPanel
{
    internal static bool DockPinned(JsonElement view) =>
        Flag(Object(view, "dockSettings"), NativeSystemBarDefaults.DockPinnedPreference) ||
        Array(view, "monitors").Any(monitor => Flag(monitor, NativeSystemBarDefaults.DockPinnedPreference));

    private void AddControlCenter(NativeControlCenter.View view, JsonElement wifi, JsonElement bluetooth, bool quiet,
        bool stageEnabled, bool dockPinned, NativeMobileHotspotState mobileHotspot)
    {
        Data["title"] = "控制中心";
        Data["nativeControlCenter"] = true;
        Data["centerEditing"] = view.Editing;
        Commands.Add(NativeControlCenter.Layout, Local("center-layout"));
        Add(NativeControlCenter.Edit, view.Editing ? "完成" : "编辑",
            command: Local("center-edit", new { editing = !view.Editing }), control: "center-edit");

        if (view.Editing)
            Add("center:added", "已添加", view.Placed.Length.ToString(System.Globalization.CultureInfo.CurrentCulture));
        if (view.Placed.Length == 0)
            Add("center:empty", "暂无快捷功能", command: view.Editing ? null : Local("center-edit", new { editing = true }));

        var adapters = Array(wifi, "interfaces");
        var connection=NativeNetworkConnection.Read(wifi);
        foreach (var module in view.Placed)
        {
            string id = module.Id switch
            {
                "magic.network" => "quick-network",
                "magic.bluetooth" => "quick-bluetooth",
                NativeControlCenter.Display => "display-settings",
                NativeControlCenter.Focus => "focus-settings",
                _ => "center:tile:" + module.Id
            };
            Command? action = module.Id switch
            {
                "magic.network" => Local("panel", new { kind = "@magic/network-popup" }),
                "magic.bluetooth" => Local("panel", new { kind = "@magic/bluetooth-popup" }),
                NativeControlCenter.Focus => Local("panel", new { kind = "@magic/notifications" }),
                NativeControlCenter.Display => Local("center-view", new { view = "display" }),
                "magic.battery" => Local("center-view", new { view = "power" }),
                "magic.music" => Local("panel", new { kind = "@magic/media-popup", nativeMusicView = true }),
                NativeControlCenter.MobileHotspot => mobileHotspot.Busy || mobileHotspot.Confirming ? null : Local("hotspot-action"),
                NativeControlCenter.Stage => Local("stage-toggle"),
                NativeControlCenter.Screenshot => Local("center-screenshot"),
                NativeSystemBarDefaults.DockPinModule when module.Enabled => Local("dock-pin-toggle"),
                _ when module.Enabled => Local("center-module", new { module = module.Id, extension = module.Extension }),
                _ => null
            };
            var active = module.Id switch
            {
                "magic.network" => connection.Medium=="ethernet"?connection.Connected:adapters.Any(row => Flag(row, "radioOn")),
                "magic.bluetooth" => Flag(bluetooth, "radioAvailable") && Flag(bluetooth, "radioOn"),
                NativeControlCenter.Focus => quiet,
                NativeControlCenter.MobileHotspot => mobileHotspot.Active,
                NativeControlCenter.Stage => stageEnabled,
                NativeSystemBarDefaults.DockPinModule => dockPinned,
                "magic.quick-settings" => true,
                _ => false
            };
            var tile = module.Id switch
            {
                "magic.network" => module with { Icon=connection.Icon,Label=connection.Online?module.Label:connection.Label },
                "magic.bluetooth" when !Flag(bluetooth, "radioAvailable") => module with { Label = "蓝牙（状态未知）" },
                _ => module
            };
            Tile(id, tile, view.Editing ? null : action, "center-tile",
                detail:module.Id==NativeControlCenter.MobileHotspot?mobileHotspot.Status:"",active:active);
            if(module.Id==NativeControlCenter.MobileHotspot)
            {
                var row=Rows.Last()!.AsObject();
                row["hotspotReading"]=mobileHotspot.Reading;
                row["hotspotCanDisable"]=mobileHotspot.Active&&mobileHotspot.CanDisable&&!mobileHotspot.Busy&&!mobileHotspot.Confirming;
            }
        }

        if (view.Editing)
        {
            Add("center:available", "可添加功能");
            if (view.Available.Length == 0) Add("center:full", "所有可用功能均已添加");
            foreach (var module in view.Available)
                Tile("center:add:" + module.Id, module, Local("center-add", new { module = module.Id }), "center-catalog");
        }
    }

    private void Tile(string id, NativeControlCenter.Module module, Command? action, string control,
        string detail = "", bool active = false)
    {
        // Both lists partition the same module catalog, including extensions
        // discovered by the Bar. Keep this row below other provider row limits.
        Add(id, module.Label, detail, action, control, active);
        var row = Rows.Last()!.AsObject();
        if (row["id"]!.GetValue<string>() != id) return;
        row["centerModule"] = module.Id;
        row["centerIcon"] = module.Icon;
    }
}
