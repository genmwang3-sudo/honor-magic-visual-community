using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Text;
namespace MagicCommunity;

// Read-only identity extraction on DesktopIcons' existing STA. No Resolve(),
// shortcut writes, recursive installation scans, window-title guesses or timers.
internal static class ApplicationIconIdentity
{
    internal sealed record ShortcutData(string Path,string Arguments,string Directory);
    internal static ShortcutData ReadShortcut(string path){
        object? value=null;IntPtr directory=IntPtr.Zero;
        try{
            value=Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("00021401-0000-0000-C000-000000000046"),true)!);
            ((IPersistFile)value!).Load(path,0);var link=(IShellLink)value;
            var target=new StringBuilder(32768);Marshal.ThrowExceptionForHR(link.GetPath(target,target.Capacity,IntPtr.Zero,4));
            var args=new StringBuilder(32768);Marshal.ThrowExceptionForHR(link.GetArguments(args,args.Capacity));
            directory=Marshal.AllocHGlobal(65536);Marshal.WriteInt16(directory,0);link.GetWorkingDirectory(directory,32768);
            return new(target.ToString(),args.ToString(),Marshal.PtrToStringUni(directory)??"");
        }finally{if(directory!=IntPtr.Zero)Marshal.FreeHGlobal(directory);if(value is not null&&Marshal.IsComObject(value))Marshal.FinalReleaseComObject(value);}
    }
    internal const string ThisPc = "::{20D04FE0-3AEA-1069-A2D8-08002B30309D}";
    internal const string SettingsApp = "windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel";

    internal static string AppIdentity(string appId) =>
        appId.Length is > 0 and <= 512 && !string.IsNullOrWhiteSpace(appId) ? "aumid:" + appId : "";

    internal static bool KnownShellApp(string appId) =>
        appId.Equals(SettingsApp, StringComparison.OrdinalIgnoreCase) ||
        appId.Equals("Microsoft.Windows.Explorer", StringComparison.OrdinalIgnoreCase) ||
        appId.Equals("OpenAI.Codex_2p2nqsd0c76g0!App", StringComparison.OrdinalIgnoreCase) ||
        appId.Equals(ThisPc, StringComparison.OrdinalIgnoreCase);

    internal static string Resolve(string path,string umid="") => Resolve(path, umid, out _);

    internal static string Resolve(string path,string umid,out bool customShortcut)
    {
        customShortcut = false;
        if (path.Equals(ThisPc, StringComparison.OrdinalIgnoreCase)) return AppIdentity(ThisPc);
        string app = AppIdentity(umid);
        if (KnownShellApp(umid)) app = AppIdentity(umid.ToLowerInvariant());
        if (!Local(path) || !File.Exists(path)) return app;
        string extension = Path.GetExtension(path).ToLowerInvariant();
        if (extension == ".exe")
        {
            if (KnownShellApp(umid) || DedicatedBrowserApp(path, umid)) return app;
            return IsLauncher(path) ? app : path;
        }
        if(extension==".url"){
            if(new FileInfo(path).Length>32768)return "";
            foreach(string line in File.ReadLines(path))if(line.StartsWith("URL=",StringComparison.OrdinalIgnoreCase))return Steam(line[4..].Trim());
            return "";
        }
        if(extension!=".lnk")return app;
        if(new FileInfo(path).Length>1048576)return "";
        object? value=null;
        try{
            value=Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("00021401-0000-0000-C000-000000000046"),true)!);
            ((IPersistFile)value!).Load(path,0);var link=(IShellLink)value;
            var target=new StringBuilder(32768);Marshal.ThrowExceptionForHR(link.GetPath(target,target.Capacity,IntPtr.Zero,4));
            var args=new StringBuilder(32768);Marshal.ThrowExceptionForHR(link.GetArguments(args,args.Capacity));
            var icon=new StringBuilder(32768);Marshal.ThrowExceptionForHR(link.GetIconLocation(icon,icon.Capacity,out _));
            // An explicit custom shortcut image remains authoritative.
            customShortcut = Path.GetExtension(icon.ToString()).ToLowerInvariant() is ".ico" or ".png" or ".jpg" or ".jpeg" or ".bmp";
            if(customShortcut)return "";

            string linkId = ReadAppId(value);
            if (linkId.Length == 0) linkId = umid;
            if (KnownShellApp(linkId)) return AppIdentity(linkId.ToLowerInvariant());
            string executable = Target(Environment.ExpandEnvironmentVariables(target.ToString()), args.ToString());
            return executable.Length != 0 ? executable : AppIdentity(linkId);
        }finally{if(value is not null&&Marshal.IsComObject(value))Marshal.FinalReleaseComObject(value);}
    }
    internal static string Target(string path,string arguments)
    {
        if(!Local(path)||!File.Exists(path)||!Path.GetExtension(path).Equals(".exe",StringComparison.OrdinalIgnoreCase))return "";
        string name=Path.GetFileNameWithoutExtension(path).ToLowerInvariant();
        if(name=="steam"&&arguments.TrimStart().StartsWith("-applaunch ",StringComparison.OrdinalIgnoreCase))return Steam("steam://rungameid/"+arguments.Trim()[11..].Split(' ')[0]);
        if(UsesLaunchArguments(path, arguments) || IsLauncher(path))return "";
        return path;
    }
    internal static bool UsesLaunchArguments(string path, string arguments) =>
        arguments.Length != 0 && (Path.GetFileNameWithoutExtension(path).ToLowerInvariant() is "explorer" or "steam" or "applicationframehost" ||
            arguments.Contains("--app-", StringComparison.OrdinalIgnoreCase) ||
            arguments.Split(' ', StringSplitOptions.RemoveEmptyEntries).Any(arg => arg.Equals("--app", StringComparison.OrdinalIgnoreCase) || arg.StartsWith("--app=", StringComparison.OrdinalIgnoreCase)));

    internal static bool DedicatedBrowserApp(string path, string appId)
    {
        string name = Path.GetFileNameWithoutExtension(path).ToLowerInvariant();
        return (name is "msedge" or "chrome" or "msedge_proxy" or "chrome_proxy") &&
            (appId.Contains('!') || appId.Contains("_crx_", StringComparison.OrdinalIgnoreCase));
    }
    internal static bool BrowserExecutable(string path) => Path.GetFileName(path).ToLowerInvariant() is
        "msedge.exe" or "chrome.exe" or "firefox.exe" or "brave.exe" or "vivaldi.exe" or "opera.exe";

    internal static bool ExecutablePath(string path) =>
        Path.IsPathFullyQualified(path) && Path.GetExtension(path).Equals(".exe", StringComparison.OrdinalIgnoreCase) &&
        !IsLauncher(path);

    internal static string ThemeIdentity(string executable, string appId, bool requiresAppId = false)
    {
        if (requiresAppId || KnownShellApp(appId) || DedicatedBrowserApp(executable, appId))
            return AppIdentity(appId);
        return ExecutablePath(executable) ? executable : AppIdentity(appId);
    }

    internal static bool IsLauncher(string path) => Path.GetFileNameWithoutExtension(path).ToLowerInvariant()
        is "setup" or "install" or "uninstall" or "launcher" or "applicationframehost" or "powershell" or "pwsh" or "cmd" or "rundll32";

    private static string ReadAppId(object? link)
    {
        if (link is not IPropertyStore store) return "";
        var key = new PropertyKey(new Guid("9F4C2855-9F79-4B39-A8D0-E1D42DE1D5F3"), 5);
        PropertyValue value = default;
        try
        {
            if (store.GetValue(ref key, out value) < 0 || value.Type != 31 || value.Pointer == IntPtr.Zero) return "";
            string id = Marshal.PtrToStringUni(value.Pointer) ?? "";
            return id.Length <= 512 ? id : "";
        }
        finally { PropVariantClear(ref value); }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct PropertyKey(Guid format, uint id) { public Guid Format = format; public uint Id = id; }

    [StructLayout(LayoutKind.Explicit, Size=24)]
    private struct PropertyValue
    {
        [FieldOffset(0)] public ushort Type;
        [FieldOffset(8)] public IntPtr Pointer;
    }

    [ComImport, Guid("886D8EEB-8CF2-4446-8D02-CDBA1DBDCF99"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IPropertyStore
    {
        [PreserveSig] int GetCount(out uint count);
        [PreserveSig] int GetAt(uint index, out PropertyKey key);
        [PreserveSig] int GetValue(ref PropertyKey key, out PropertyValue value);
    }

    [DllImport("ole32.dll")]
    private static extern int PropVariantClear(ref PropertyValue value);

    internal static string Steam(string uri)=>Uri.TryCreate(uri,UriKind.Absolute,out var value)&&value.Scheme=="steam"&&value.Host=="rungameid"&&ulong.TryParse(value.AbsolutePath.Trim('/'),out ulong id)&&id>0?"steam:"+id:"";
    private static bool Local(string path)=>Path.IsPathFullyQualified(path)&&!path.StartsWith(@"\\",StringComparison.Ordinal)&&!path.StartsWith(@"\\?",StringComparison.Ordinal)&&new DriveInfo(Path.GetPathRoot(path)!).DriveType==DriveType.Fixed;
    [ComImport,Guid("000214F9-0000-0000-C000-000000000046"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IShellLink
    {
        [PreserveSig]int GetPath([Out,MarshalAs(UnmanagedType.LPWStr)]StringBuilder path,int count,IntPtr data,uint flags);
        void GetIDList(out IntPtr pidl);void SetIDList(IntPtr pidl);void GetDescription(IntPtr text,int count);void SetDescription(IntPtr text);
        void GetWorkingDirectory(IntPtr text,int count);void SetWorkingDirectory(IntPtr text);
        [PreserveSig]int GetArguments([Out,MarshalAs(UnmanagedType.LPWStr)]StringBuilder text,int count);
        void SetArguments(IntPtr text);void GetHotkey(out short key);void SetHotkey(short key);void GetShowCmd(out int command);void SetShowCmd(int command);
        [PreserveSig]int GetIconLocation([Out,MarshalAs(UnmanagedType.LPWStr)]StringBuilder text,int count,out int index);
    }
}
