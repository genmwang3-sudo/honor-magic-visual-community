using System.Collections.Concurrent;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;
using static MagicCommunity.NativeSystemPanel;

namespace MagicCommunity;

// Only a real, non-gallery settings object's HWND registers this role. The
// executable alone cannot distinguish settings from editors in the same process.
internal sealed class CommunitySettingsDock
{
    private const string RolePrefix="MagicCommunity.Settings.";
    private static readonly ConcurrentDictionary<nint,string> owned=new();
    private readonly string root,executable,created;
    private readonly string[] arguments;
    internal string AppId {get;}
    internal const string Label="社区版设置";
    internal CommunitySettingsDock(string root,bool installed)
    {
        this.root=Path.GetFullPath(root).TrimEnd('\\');
        executable=Environment.ProcessPath??throw new InvalidOperationException("应用入口不可用。");
        using var process=Process.GetCurrentProcess();created=process.StartTime.ToUniversalTime().ToFileTimeUtc().ToString(CultureInfo.InvariantCulture);
        AppId=RolePrefix+Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(this.root.ToUpperInvariant())))[..24];
        var prefix=Path.GetFileNameWithoutExtension(executable).Equals("dotnet",StringComparison.OrdinalIgnoreCase)?new[]{Assembly.GetEntryAssembly()!.Location}:[];
        arguments=prefix.Concat(installed?new[]{"--installed-desktop","--settings"}:new[]{"--root",this.root,"--settings"}).ToArray();
    }
    internal static void Register(nint hwnd,string root)=>owned[hwnd]=Path.GetFullPath(root).TrimEnd('\\');
    internal static void Forget(nint hwnd)=>owned.TryRemove(hwnd,out _);
    private static bool Same(string left,string right){
        try{return Path.IsPathFullyQualified(left)&&Path.GetFullPath(left).TrimEnd('\\').Equals(Path.GetFullPath(right).TrimEnd('\\'),StringComparison.OrdinalIgnoreCase);}
        catch(Exception e)when(e is ArgumentException or NotSupportedException or PathTooLongException){return false;}
    }
    internal bool Owns(JsonElement window)
    {
        if(Number(window,"pid")!=Environment.ProcessId||Text(window,"processCreated")!=created||!Same(Text(window,"executable"),executable)||
            !long.TryParse(Text(window,"hwnd"),NumberStyles.None,CultureInfo.InvariantCulture,out long value)||value<=0)return false;
        nint hwnd=new(value);string id=Text(window,"id"),prefix=value+":"+Environment.ProcessId+":"+created;
        if(id.Length>128||id!=prefix&&(!id.StartsWith(prefix+":",StringComparison.Ordinal)||id.Length<=prefix.Length+1||!id[(prefix.Length+1)..].All(char.IsAsciiDigit)))return false;
        return owned.TryGetValue(hwnd,out var source)&&Same(source,root)&&IsWindow(hwnd)&&
            GetProp(hwnd,"MagicCommunity.SettingsWindow")==1&&GetWindowThreadProcessId(hwnd,out uint pid)!=0&&pid==Environment.ProcessId;
    }
    internal JsonElement ProjectWindow(JsonElement window)
    {
        if(!Owns(window))return window;
        var result=JsonNode.Parse(window.GetRawText())!.AsObject();result["aumid"]=AppId;
        return JsonSerializer.SerializeToElement(result);
    }
    private static JsonElement Launch(JsonElement item)=>Object(item,"nativeLaunch").ValueKind==JsonValueKind.Object?Object(item,"nativeLaunch"):Object(item,"launch");
    private static string[]? ReadArguments(JsonElement launch)
    {
        if(!launch.TryGetProperty("arguments",out var value))return [];
        if(value.ValueKind==JsonValueKind.Array){var values=value.EnumerateArray().Take(17).ToArray();return values.Length<=16&&values.All(v=>v.ValueKind==JsonValueKind.String)?values.Select(v=>v.GetString()!).ToArray():null;}
        if(value.ValueKind!=JsonValueKind.String||value.GetString() is not {} text||text.Length>8192)return null;
        nint argv=CommandLineToArgv("owned.exe "+text,out int count);if(argv==0)return null;
        try{return count is >0 and <=17?Enumerable.Range(1,count-1).Select(i=>Marshal.PtrToStringUni(Marshal.ReadIntPtr(argv,i*IntPtr.Size))!).ToArray():null;}
        finally{LocalFree(argv);}
    }
    internal bool IsPin(JsonElement item)
    {
        var launch=Launch(item);if(launch.ValueKind!=JsonValueKind.Object||!Same(Text(launch,"executable"),executable))return false;
        string target=Text(item,"path",Text(item,"target"));if(target.Length>0&&!Same(target,executable))return false;
        var args=ReadArguments(launch);if(args is null||args.Length!=arguments.Length)return false;
        bool Matches(IEnumerable<string> expected)=>args.Zip(expected).All(pair=>string.Equals(pair.First,pair.Second,pair.Second.StartsWith("--",StringComparison.Ordinal)?StringComparison.Ordinal:StringComparison.OrdinalIgnoreCase));
        if(Matches(arguments))return true;
        // Preserve the older command-line-string form without admitting another command or root.
        int offset=arguments.Length-(arguments.Contains("--installed-desktop")?2:3);
        return Matches(arguments.Take(offset).Concat(new[]{"--settings"}).Concat(arguments.Skip(offset).Where(a=>a!="--settings")));
    }
    internal bool ClaimsSettings(JsonElement item)=>Text(item,"umid",Text(item,"aumid")).StartsWith(RolePrefix,StringComparison.Ordinal);
    internal bool LegacyMatch(JsonElement item,JsonElement window)
    {
        if(!Owns(window)||Text(item,"id")!="native-running:"+Text(window,"id"))return false;
        string target=Text(item,"target",Text(item,"path"));if(!Same(target,executable))return false;
        if(Text(item,"aumid",Text(item,"umid")).Length>0)return false;
        var launch=Launch(item);
        return launch.ValueKind!=JsonValueKind.Object||
            (Text(launch,"executable").Length==0||Same(Text(launch,"executable"),executable))&&ReadArguments(launch) is {Length:0};
    }
    internal bool CanAssociate(JsonElement item,JsonElement window,bool settingsPin)=>Owns(window)?settingsPin||LegacyMatch(item,window):!settingsPin;
    internal void Decorate(JsonObject row)
    {
        var launch=row["nativeLaunch"] as JsonObject??new JsonObject();launch["executable"]=executable;
        launch["arguments"]=new JsonArray(arguments.Select(a=>(JsonNode?)JsonValue.Create(a)).ToArray());
        row["nativeLaunch"]=launch;row["umid"]=AppId;row["path"]=executable;row["iconExecutable"]=executable;
    }
    private void Upgrade(JsonObject pin)
    {
        var row=new JsonObject();Decorate(row);pin["aumid"]=AppId;
        var launch=pin["launch"] as JsonObject??new JsonObject();
        launch["executable"]=executable;launch["arguments"]=row["nativeLaunch"]!["arguments"]!.DeepClone();pin["launch"]=launch;
    }
    internal JsonObject? UpgradeLegacy(JsonElement configuration,JsonElement snapshot)
    {
        var windows=Array(snapshot,"windows").Where(Owns).ToArray();if(windows.Length==0)return null;
        JsonObject? next=null;
        foreach(string section in new[]{"left","center","right"}){
            var rows=Array(Object(Object(configuration,"dock"),"sections"),section);
            for(int i=0;i<rows.Length;i++)if(Text(rows[i],"kind")=="application"&&Flag(rows[i],"pinned")&&windows.Any(w=>LegacyMatch(rows[i],w))){
                next??=JsonNode.Parse(configuration.GetRawText())!.AsObject();Upgrade(next["dock"]!["sections"]![section]![i]!.AsObject());
            }
        }
        return next;
    }
    internal void UpgradePinnedRow(JsonObject pin,JsonElement offered){if(IsPin(offered))Upgrade(pin);}
    [DllImport("user32.dll")]private static extern bool IsWindow(nint hwnd);
    [DllImport("user32.dll",EntryPoint="GetPropW",CharSet=CharSet.Unicode)]private static extern nint GetProp(nint hwnd,string name);
    [DllImport("user32.dll")]private static extern uint GetWindowThreadProcessId(nint hwnd,out uint pid);
    [DllImport("shell32.dll",EntryPoint="CommandLineToArgvW",CharSet=CharSet.Unicode)]private static extern nint CommandLineToArgv(string command,out int count);
    [DllImport("kernel32.dll")]private static extern nint LocalFree(nint pointer);
}
