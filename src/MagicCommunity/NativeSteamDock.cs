using System.Diagnostics;
using System.IO;
using System.Security;
using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.Win32;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;
// Only implicit pins of the registered Steam UI component need a client entry
// point. This is resolved on launch; stored pins and visible-window actions stay
// authoritative. A name/title alone never redirects another executable.
internal static class NativeSteamDock
{
    internal sealed record Binary(string Product,string Company);
    internal static JsonElement Normalize(JsonElement item)=>Normalize(item,RegisteredClient,Inspect);
    internal static bool ComponentCandidate(JsonElement item)
    {
        var launch=Object(item,"nativeLaunch");
        string target=Text(launch,"executable",Text(item,"path",Text(item,"target")));
        var arguments=launch.ValueKind==JsonValueKind.Object&&launch.TryGetProperty("arguments",out var args)?args:default;
        return NativeNotificationWindows.ResidentDockLaunch(target,arguments)&&LocalExecutable(target)&&
            Path.GetFileName(target).Equals("steamwebhelper.exe",StringComparison.OrdinalIgnoreCase);
    }
    internal static JsonElement Normalize(JsonElement item,Func<string?> registeredClient,Func<string,Binary?> inspect)
    {
        if(!ComponentCandidate(item))return item;
        var launch=Object(item,"nativeLaunch");
        string target=Text(launch,"executable",Text(item,"path",Text(item,"target")));
        try
        {
            string? registered=registeredClient();
            if(registered is null||!LocalExecutable(registered)||
                !Path.GetFileName(registered).Equals("steam.exe",StringComparison.OrdinalIgnoreCase))return item;
            string client=Path.GetFullPath(registered.Replace('/','\\')),component=Path.GetFullPath(target);
            string root=Path.GetDirectoryName(client)!;
            if(!new[]{"cef.win64","cef.win7x64"}.Any(platform=>StringComparer.OrdinalIgnoreCase.Equals(
                component,Path.Combine(root,"bin","cef",platform,"steamwebhelper.exe"))))return item;
            if(inspect(client) is not {Product:"Steam",Company:"Valve Corporation"}||
                inspect(component) is not {Product:"Steam Client WebHelper",Company:"Valve Corporation"})return item;
            var copy=JsonNode.Parse(item.GetRawText())!.AsObject();
            var entry=copy["nativeLaunch"] as JsonObject??new JsonObject();
            entry["executable"]=client;
            entry["arguments"]=new JsonArray();
            if(string.IsNullOrWhiteSpace(entry["workingDirectory"]?.GetValue<string>()))entry["workingDirectory"]=root;
            copy["nativeLaunch"]=entry;
            return JsonSerializer.SerializeToElement(copy);
        }
        catch(Exception error)when(error is IOException or UnauthorizedAccessException or SecurityException or ArgumentException or NotSupportedException or System.ComponentModel.Win32Exception)
        {return item;}
    }
    private static bool LocalExecutable(string path)=>Path.IsPathFullyQualified(path)&&!path.StartsWith(@"\\",StringComparison.Ordinal)&&
        Path.GetExtension(path).Equals(".exe",StringComparison.OrdinalIgnoreCase);
    private static string? RegisteredClient()
    {
        using var key=Registry.CurrentUser.OpenSubKey(@"Software\Valve\Steam",writable:false);
        return key?.GetValue("SteamExe") is string path?path:
            key?.GetValue("SteamPath") is string root?Path.Combine(root,"steam.exe"):null;
    }
    private static Binary? Inspect(string path)
    {
        var file=new FileInfo(path);
        if(!file.Exists||(file.Attributes&(FileAttributes.Directory|FileAttributes.Offline|FileAttributes.ReparsePoint))!=0)return null;
        var version=FileVersionInfo.GetVersionInfo(path);return new(version.ProductName??"",version.CompanyName??"");
    }
}
