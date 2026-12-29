using System.IO;
using System.Text.Json;
namespace MagicCommunity;
// Authenticated native Drop only. No command lines or virtual Shell items.
internal static class DockRecycleDrop
{
    internal static void RequireTarget(JsonElement view,string monitor,string key)
    {
        bool screen=view.GetProperty("monitors").EnumerateArray().Any(m=>Text(m,"id")==monitor&&m.TryGetProperty("dock",out var d)&&d.ValueKind==JsonValueKind.True);
        bool bin=new[]{"left","center","right"}.SelectMany(s=>view.GetProperty("dock").GetProperty(s).EnumerateArray())
            .Any(row=>Text(row,"nativeModule")=="magic.recycle"&&new[]{"key","id","commandId"}.Any(f=>Text(row,f)==key));
        if(!screen||!bin||string.IsNullOrEmpty(key))throw new InvalidDataException("回收站入口已变化，请重新拖入。");
    }
    internal static string[] Paths(IEnumerable<string> values)
    {
        var raw=values.Take(101).ToArray();if(raw.Length is <1 or >100)throw new InvalidDataException("一次最多拖入 100 个文件。");
        var paths=ShellDesktop.ValidateSelection(raw);
        foreach(string p in paths)
            if(p.StartsWith("::",StringComparison.Ordinal)||!Path.IsPathFullyQualified(p)||
               string.Equals(Path.TrimEndingDirectorySeparator(p),Path.TrimEndingDirectorySeparator(Path.GetPathRoot(p)!),StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("系统入口和磁盘根目录不能拖入回收站。");
        return paths;
    }
    private static string Text(JsonElement value,string key)=>value.TryGetProperty(key,out var x)&&x.ValueKind==JsonValueKind.String?x.GetString()??"":"";
}
