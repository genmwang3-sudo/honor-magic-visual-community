using System.IO;
using System.Text.Json;

namespace MagicCommunity;

internal sealed record NativeAiWebSite(string Id, string Label, string Glyph, Uri? Address = null);

internal sealed record NativeAiWebDestination(NativeAiWebSite Site, Uri Address)
{
    internal const int MaximumAddressLength = 2048;
    internal static IReadOnlyList<NativeAiWebSite> Sites { get; } =
    [
        new("deepseek", "DeepSeek", "message-square-text", new("https://chat.deepseek.com/")),
        new("qianwen", "千问", "layers", new("https://www.qianwen.com/chat")),
        new("doubao", "豆包", "app-window", new("https://www.doubao.com/chat/")),
        new("custom", "自定义网址", "link")
    ];

    internal static NativeAiWebDestination? Resolve(string? siteId, string? address)
    {
        var site = Sites.FirstOrDefault(s => s.Id == siteId);
        if (site is null) return null;
        if (site.Address is { } preset) return new(site, preset);
        var input = address?.Trim();
        return input is { Length: > 0 and <= MaximumAddressLength } &&
            input.StartsWith("https://", StringComparison.OrdinalIgnoreCase) &&
            !input.Any(ch => char.IsControl(ch) || ch == '\\') &&
            Uri.TryCreate(input, UriKind.Absolute, out var uri) && uri.Scheme == Uri.UriSchemeHttps &&
            uri.Host.Length > 0 && uri.UserInfo.Length == 0 && uri.AbsoluteUri.Length <= MaximumAddressLength
            ? new(site, uri) : null;
    }
}

internal readonly record struct NativeAiWebAnchor(nint Bar, string Entry, string Edge, int X, int Y)
{
    internal static NativeAiWebAnchor FromCommand(JsonElement command, string entry)
    {
        var edge = NativeSystemPanel.Text(command, "aiWebEdge");
        double bar = NativeSystemPanel.Number(command, "aiWebBar");
        double x = NativeSystemPanel.Number(command, "x", double.NaN);
        double y = NativeSystemPanel.Number(command, "y", double.NaN);
        if (edge is not ("Top" or "Bottom" or "Left" or "Right") || bar is <= 0 or > 0x1fffffffffffffL ||
            !double.IsFinite(x) || x is < int.MinValue or > int.MaxValue ||
            !double.IsFinite(y) || y is < int.MinValue or > int.MaxValue)
            throw new InvalidDataException("入口位置已变化，请重新点击。");
        return new((nint)(long)bar, entry, edge, (int)x, (int)y);
    }
}

internal sealed class NativeAiWebLauncher(
    string directory, CompositionPopupSession popups, Action<Uri> openBrowser, Action grantForeground,
    Action<string, object> log, CancellationToken stop)
{
    internal const string PopupId = "@magic/ai-web";
    private const int PreferenceLimit = 16384;
    private readonly string path = Path.Combine(directory, "ai-web-preferences.json");
    private readonly SemaphoreSlim gate = new(1, 1);
    private sealed record Surface(string Token, NativeAiWebAnchor Anchor, NativeAiWebPanel Panel);
    private Surface? active;
    private bool pinned;

    internal async Task Toggle(NativeAiWebAnchor anchor)
    {
        await gate.WaitAsync(stop);
        try
        {
            if (active is { } shown)
            {
                bool sameEntry = shown.Anchor.Bar == anchor.Bar && shown.Anchor.Entry == anchor.Entry;
                if (!sameEntry && shown.Panel.Pinned)
                {
                    grantForeground();
                    await popups.Activate(shown.Token);
                    return;
                }
                await popups.Close(stop);
                active = null;
                if (sameEntry) return;
            }

            var model = new NativeAiWebPanel(Read(), pinned);
            string alignY = anchor.Edge == "Bottom" ? "End" : anchor.Edge == "Top" ? "Start" : "Center";
            string alignX = anchor.Edge == "Left" ? "Start" : anchor.Edge == "Right" ? "End" : "Center";
            grantForeground();
            var opened = JsonSerializer.SerializeToElement(await popups.Open(JsonSerializer.SerializeToElement(new
            {
                widgetId = PopupId,
                payload = new { desiredPosition = new { x = anchor.X, y = anchor.Y }, alignX, alignY },
                data = model.Build().Data
            }), stop));
            if (!NativeSystemPanel.Flag(opened, "accepted")) throw new InvalidOperationException("无法显示 AI 网页面板。");
            var surface = new Surface(NativeSystemPanel.Text(opened, "token"), anchor, model);
            active = surface;
            _ = Wait(surface);
        }
        finally { gate.Release(); }
    }

    private async Task Wait(Surface surface)
    {
        var model = surface.Panel;
        try
        {
            var message = JsonSerializer.SerializeToElement(new { token = surface.Token });
            while (!stop.IsCancellationRequested)
            {
                var received = JsonSerializer.SerializeToElement(await popups.Wait(message, stop));
                if (!NativeSystemPanel.Flag(received, "keepOpen")) break;
                var result = NativeSystemPanel.Object(received, "result");
                await gate.WaitAsync(stop);
                try
                {
                    if (active != surface) return;
                    string id = NativeSystemPanel.Text(result, "id");
                    var commands = model.Build().Commands;
                    if (id == "ai-escape")
                    {
                        if (model.Editing && model.Destination is not null) model.Editing = false;
                        else
                        {
                            pinned = false;
                            await popups.Close(stop);
                            return;
                        }
                    }
                    else if (commands.TryGetValue(id, out var command)) Apply(model, id, command, result);
                    else continue;
                    await popups.Update(JsonSerializer.SerializeToElement(new { token = surface.Token, data = model.Build().Data }), stop);
                }
                finally { gate.Release(); }
            }
        }
        catch (OperationCanceledException) when (stop.IsCancellationRequested) { }
        catch (Exception error) when (error is not OutOfMemoryException)
        { if (!stop.IsCancellationRequested) log("ai_web_popup_failed", new { type = error.GetType().Name }); }
        finally
        {
            await gate.WaitAsync();
            try { if (active == surface) active = null; }
            finally { gate.Release(); }
        }
    }

    private void Apply(NativeAiWebPanel panel, string id, NativeSystemPanel.Command command, JsonElement result)
    {
        var fields = NativeSystemPanel.Object(result, "fields");
        if (fields.ValueKind == JsonValueKind.Object && fields.TryGetProperty("ai-custom-address", out var address))
            panel.CustomAddress = address.GetString() ?? "";
        panel.Error = "";
        switch (id)
        {
            case "ai-edit":
                panel.Editing = true;
                panel.Selected = panel.Destination?.Site.Id ?? "";
                panel.CustomAddress = panel.Selected == "custom" ? panel.Destination!.Address.AbsoluteUri : "";
                break;
            case "ai-cancel":
                panel.Editing = false;
                break;
            case "ai-pin":
                pinned = panel.Pinned = !panel.Pinned;
                break;
            case "ai-save":
                var selected = NativeAiWebDestination.Resolve(panel.Selected, panel.CustomAddress);
                if (selected is null) panel.Error = "请输入完整的 HTTPS 网页链接。";
                else if (!Save(selected)) panel.Error = "无法保存默认网址。";
                else { panel.Destination = selected; panel.Editing = false; }
                break;
            case "ai-launch" when panel.Destination is { } destination:
                try { openBrowser(destination.Address); }
                catch (Exception error) when (error is System.ComponentModel.Win32Exception or InvalidOperationException)
                { panel.Error = "无法打开默认浏览器，请检查 Windows 的默认应用设置。"; }
                break;
            case var choice when choice.StartsWith("ai-site:", StringComparison.Ordinal):
                panel.Selected = NativeSystemPanel.Text(JsonSerializer.SerializeToElement(command.Arguments), "site");
                break;
        }
    }

    internal NativeAiWebDestination? Read()
    {
        try
        {
            if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0) return null;
            using var file = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
            if (file.Length > PreferenceLimit) return null;
            using var document = JsonDocument.Parse(file, new JsonDocumentOptions { MaxDepth = 4 });
            var data = document.RootElement;
            if (NativeSystemPanel.Number(data, "schema") != 1) return null;
            return NativeAiWebDestination.Resolve(NativeSystemPanel.Text(data, "site"), NativeSystemPanel.Text(data, "address"));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        {
            return null;
        }
    }

    private bool Save(NativeAiWebDestination selection)
    {
        try
        {
            if (File.Exists(path) && (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0) return false;
            StateStore.AtomicWrite(path, JsonSerializer.Serialize(new
            {
                schema = 1, site = selection.Site.Id,
                address = selection.Site.Address is null ? selection.Address.AbsoluteUri : null
            }), null);
            return true;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return false;
        }
    }
}
