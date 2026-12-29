using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

internal sealed class NativeAiWebPanel(NativeAiWebDestination? destination, bool pinned)
{
    internal NativeAiWebDestination? Destination = destination;
    internal bool Pinned = pinned;
    internal bool Editing = destination is null;
    internal string Selected = destination?.Site.Id ?? "";
    internal string CustomAddress = destination?.Site.Id == "custom" ? destination.Address.AbsoluteUri : "";
    internal string Error = "";

    internal NativeSystemPanel Build()
    {
        var panel = new NativeSystemPanel();
        panel.Data["title"] = "AI 网页跳转";
        panel.Data["hostPid"] = Environment.ProcessId;
        panel.Data["aiWebPinned"] = Pinned;
        panel.Data["aiWebEditing"] = Editing;
        panel.Data["aiWebCustom"] = Editing && Selected == "custom";
        panel.Data["aiWebAddress"] = CustomAddress;
        panel.Add("ai-address", Destination?.Address.AbsoluteUri ?? "尚未设置网址", control: "label");
        if (!Editing) panel.Add("ai-edit", "更改默认网页", "sliders-horizontal", Local("ai"));
        panel.Add("ai-pin", Pinned ? "取消固定" : "固定面板", "pin", Local("ai"), active: Pinned);
        if (Destination is not null) panel.Add("ai-launch", "在浏览器中打开", "external-link", Local("ai"));
        if (Editing)
        {
            panel.Add("ai-title", Destination is null ? "选择默认网页" : "更改默认网页", control: "label");
            foreach (var site in NativeAiWebDestination.Sites)
            {
                string id = "ai-site:" + site.Id;
                panel.Add(id, site.Label, site.Address?.Host ?? "HTTPS 网页", Local("ai", new { site = site.Id }),
                    active: site.Id == Selected);
                panel.Data["rows"]!.AsArray().Last()!.AsObject()["glyph"] = site.Glyph;
            }
            if (Selected == "custom") panel.Add("ai-custom-address", "HTTPS 网页地址", command: Local("ai"), control: "text");
            if (Destination is not null) panel.Add("ai-cancel", "取消", command: Local("ai"));
            panel.Add("ai-save", "设为默认", command: Selected.Length == 0 ? null : Local("ai"));
        }
        if (Error.Length != 0) panel.Add("ai-error", Error, control: "label");
        return panel;
    }
}
