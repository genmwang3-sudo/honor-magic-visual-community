using System.Diagnostics;
using System.IO;
using System.Text.Json;

namespace MagicCommunity;

// Destinations are application-owned constants, never renderer-provided paths or arguments.
internal static class NativeWindowsQuickLinks
{
    internal sealed record Action(string Kind, string Target = "", string[]? Arguments = null, bool Elevated = false, string WorkingDirectory = "");
    internal static bool OfferedBy(JsonElement item) => item.ValueKind == JsonValueKind.Object &&
        item.TryGetProperty("nativeModule", out var module) && module.ValueKind == JsonValueKind.String && module.GetString() == "magic.start" &&
        item.TryGetProperty("nativeSurface", out var surface) && surface.ValueKind == JsonValueKind.String && surface.GetString() == "dock" &&
        item.TryGetProperty("type", out var type) && type.ValueKind == JsonValueKind.String && type.GetString() == "Plugin";
    internal static Action Resolve(string destination) => destination switch
    {
        "installed-apps" => new("uri", "ms-settings:appsfeatures"),
        "mobility" => SystemProgram("mblctr.exe"),
        "power-options" => new("uri", "ms-settings:powersleep"),
        "event-viewer" => Console("eventvwr.msc"),
        "system" => new("uri", "ms-settings:about"),
        "device-manager" => Console("devmgmt.msc"),
        "network" => new("uri", "ms-settings:network-status"),
        "disk-management" => Console("diskmgmt.msc"),
        "computer-management" => Console("compmgmt.msc"),
        "powershell" => PowerShell(false),
        "powershell-admin" => PowerShell(true),
        "task-manager" => SystemProgram("Taskmgr.exe"),
        "settings" => new("uri", "ms-settings:"),
        "explorer" => new("process", Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe")),
        "search" => new("uri", "ms-search:"),
        "run" => new("run"),
        "sign-out" => SystemProgram("shutdown.exe", "/l"),
        "sleep" or "restart" or "shutdown" => new("power", destination),
        "desktop" => new("desktop"),
        _ => throw new InvalidDataException("此 Windows 快捷入口已不可用，请重新打开菜单。")
    };
    private static Action SystemProgram(string name, params string[] arguments) => new("process", Path.Combine(Environment.SystemDirectory, name), arguments);
    private static Action Console(string name) => SystemProgram("mmc.exe", Path.Combine(Environment.SystemDirectory, name));
    private static Action PowerShell(bool elevated)
    {
        string directory = elevated ? Environment.SystemDirectory : Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        if (!Directory.Exists(directory)) directory = Environment.SystemDirectory;
        return new("process", Path.Combine(Environment.SystemDirectory, @"WindowsPowerShell\v1.0\powershell.exe"), [], elevated, directory);
    }
    internal static ProcessStartInfo StartInfo(Action action)
    {
        if (action.Kind is not ("uri" or "process")) throw new InvalidDataException("此快捷入口不是程序启动操作。");
        var start = new ProcessStartInfo(action.Target) { UseShellExecute = true };
        if (action.WorkingDirectory.Length > 0) start.WorkingDirectory = action.WorkingDirectory;
        if (action.Elevated) start.Verb = "runas";
        foreach (string argument in action.Arguments ?? []) start.ArgumentList.Add(argument);
        return start;
    }
}
