using System.Globalization;
using System.IO;

namespace MagicCommunity;

// UI thread only. A single context menu owns its one-shot commands. The
// renderer sees labels and random action ids, never device credentials or paths.
internal sealed class DesktopDeviceMenu
{
    internal const string Prefix = "send-device:";
    internal sealed record Destination(string? Channel, HiSharePeer? Peer);
    internal sealed record Choice(Destination Target,string Label);
    internal static List<Choice> Choices(int count,(string Channel,string Label)? phone,HiSharePeer[] nearby)
    {
        List<Choice> choices=[];
        if(count is >0 and <=16 && phone is {} paired)
            choices.Add(new(new(paired.Channel,null), Name(paired.Label) + " · 已配对"));
        if(count==1)
            foreach(var peer in nearby.Where(p=>p.Accepts))
                choices.Add(new(new(null,peer), Name(peer.Name) + " · 华为分享 · " + peer.Endpoint));
        return choices;
    }
    private sealed record Offer(string Request, string Board, string? Folder, long Revision, string[] Ids,
        string[] Paths, Dictionary<string,Destination> Commands, long Created);
    private Offer? current;

    private static string Name(string value)
    {
        var text = new string(value.Where(c => !char.IsControl(c) &&
            char.GetUnicodeCategory(c) is not (UnicodeCategory.Format or UnicodeCategory.LineSeparator or UnicodeCategory.ParagraphSeparator)).ToArray()).Trim();
        if (text.Length > 48) text = text[..(char.IsHighSurrogate(text[47]) ? 47 : 48)] + "…";
        return string.IsNullOrEmpty(text) ? "未命名设备" : text;
    }

    internal static bool Local(string path) => path.Length > 3 && char.IsAsciiLetter(path[0]) &&
        path[1] == ':' && path[2] == '\\' && !path.AsSpan(2).Contains(':') && !path.Any(char.IsControl);

    internal object? Open(string request, string board, string? folder, long revision, string[] ids, string[] paths,
        (string Channel, string Label)? phone, HiSharePeer[] nearby)
    {
        current = null;
        if (paths.Length == 0 || ids.Length != paths.Length || paths.Any(p => !Local(p)) ||
            paths.Distinct(StringComparer.OrdinalIgnoreCase).Count() != paths.Length) return null;
        var commands = new Dictionary<string,Destination>(StringComparer.Ordinal);
        var children = new List<object>();
        void Add(Destination target,string label)
        {
            string id = Prefix + Guid.NewGuid().ToString("N");
            commands.Add(id,target);
            children.Add(new { id, label, detail="smartphone", control="", enabled=true });
        }
        foreach(var choice in Choices(paths.Length,phone,nearby))Add(choice.Target,choice.Label);

        if (commands.Count != 0)
            current = new(request,board,folder,revision,ids,paths,commands,Environment.TickCount64);
        if (commands.Count == 1)
            return new { id=commands.Keys.Single(), label="发送到设备", detail="smartphone", control="", enabled=true };
        if (commands.Count == 0)
        {
            var label = paths.Length > 16 ? "一次最多发送 16 个文件" :
                paths.Length > 1 && nearby.Any(p => p.Accepts) ? "华为分享每次仅支持一个文件" : "暂无可接收文件的设备";
            children.Add(new { id="device-unavailable", label, detail="", enabled=false, control="header" });
            children.Add(new { id="interconnect-settings", label="打开互联设置", detail="settings", control="", enabled=true });
        }
        return new { id="device-options", label="发送到设备", detail="smartphone", control="submenu", enabled=true, children };
    }

    internal void Dismiss(string request)
    {
        if (current?.Request == request) current = null;
    }

    internal Destination Take(string request,string board,string? folder,long revision,string[] ids,string[] paths,string action)
    {
        var offer = current;
        Dismiss(request);
        if (offer == null || offer.Request != request || offer.Board != board || offer.Folder != folder ||
            offer.Revision != revision || Environment.TickCount64 - offer.Created > 90000 ||
            !offer.Ids.SequenceEqual(ids) || !offer.Paths.SequenceEqual(paths,StringComparer.OrdinalIgnoreCase) ||
            !offer.Commands.TryGetValue(action,out var target))
            throw new InvalidOperationException("菜单或所选文件已变化，请重新右键选择。");
        return target;
    }
}
