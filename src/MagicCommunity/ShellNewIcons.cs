using System.IO;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows.Interop;
using System.Windows.Media.Imaging;
using Microsoft.Win32;

namespace MagicCommunity;

// Explorer's out-of-process New provider can expose bitmap handles that are
// unusable here. Resolve the registered file type instead, only on submenu open.
public sealed partial class ShellNewIcons
{
    private readonly Dictionary<string,string> icons=new(StringComparer.OrdinalIgnoreCase);
    private bool loaded;
    // Owned-fixture seams; null for normal Shell queries.
    private Action<ShellNewIcons>? loadProvider;
    private Func<string,bool,(IntPtr Icon,string Type)>? queryProvider;
    private int lookups,hits,sourceQueries,encoded,smallEncoded;
    private double loadMs,sourceMs,encodeMs;
    internal void BeginRead(){lookups=hits=sourceQueries=encoded=smallEncoded=0;loadMs=sourceMs=encodeMs=0;}
    internal DesktopContextMenu.ArtworkMetrics Timing=>new(lookups,hits,sourceQueries,encoded,smallEncoded,loadMs,sourceMs,encodeMs);
    public string? Get(string label)
    {
        lookups++;
        if(!loaded){loaded=true;long started=Stopwatch.GetTimestamp();try{if(loadProvider is {} provider)provider(this);else Load();}finally{loadMs+=Stopwatch.GetElapsedTime(started).TotalMilliseconds;}}
        if(icons.TryGetValue(Clean(label),out string? icon)){hits++;return icon;}return null;
    }
    private static string Clean(string label)=>DesktopContextMenu.Normalize(label);
    private void Load()
    {
        var extensions=new HashSet<string>(StringComparer.OrdinalIgnoreCase){".bmp",".txt",".rtf"};
        using(var cache=Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\Discardable\PostSetup\ShellNew"))
            foreach(string value in cache?.GetValue("Classes") as string[]??[])if(value.StartsWith('.')&&value.Length<=80)extensions.Add(value);
        // Shell already supplies every New command. Its cached type list is
        // enough for optional fallback artwork; do not scan all HKCR or load
        // every newly registered application's icon on the interaction path.
        var types=extensions.Take(64).ToArray();
        // Only the first actual New artwork request may start a second STA.
        // Each lane owns and destroys its HICONs. Merge encoded pixels in the
        // original order so duplicate localized names retain the same winner.
        // Establish the process's Shell image list on the owning STA first.
        Add("folder",true);Add("file.lnk",false);
        int split=types.Length/2;
        ShellNewIcons? tail=null;
        Thread? loader=null;
        if(types.Length>=6&&Environment.ProcessorCount>1){
            var lane=new ShellNewIcons();
            loader=new Thread(()=>{
                try{
                    Marshal.ThrowExceptionForHR(OleInitialize(0));
                    try{lane.LoadTypes(types.AsSpan(split));tail=lane;}
                    finally{OleUninitialize();}
                }catch(Exception e)when(e is not OutOfMemoryException){Debug.WriteLine(e.GetType().Name);}
            }){IsBackground=true,Name="Menu type artwork"};
            try{loader.SetApartmentState(ApartmentState.STA);loader.Start();}
            catch(Exception e)when(e is ThreadStateException or ThreadStartException or InvalidOperationException){
                loader=null; // Keep the sequential path if the helper cannot start.
            }
        }
        try{
            LoadTypes(types.AsSpan(0,loader is null?types.Length:split));
        }finally{loader?.Join();}
        if(loader is null)return;
        if(tail is null){LoadTypes(types.AsSpan(split));return;}
        // A provider may have no image during concurrent lookup. Retry only
        // those types on the original STA, never a command or submenu.
        if(missing is {Count:>0} first)LoadTypes(first.ToArray(),false);
        if(tail.missing is {Count:>0} last)tail.LoadTypes(last.ToArray(),false);
        foreach(var item in tail.icons)icons.TryAdd(item.Key,item.Value);
        sourceQueries+=tail.sourceQueries;encoded+=tail.encoded;smallEncoded+=tail.smallEncoded;
        // These are accumulated service times across both lanes, not elapsed time.
        sourceMs+=tail.sourceMs;encodeMs+=tail.encodeMs;
    }
    [DllImport("ole32.dll")]private static extern int OleInitialize(nint reserved);
    [DllImport("ole32.dll")]private static extern void OleUninitialize();
    private List<string>? missing;
    private void LoadTypes(ReadOnlySpan<string> extensions,bool track=true)
    {
        foreach(string extension in extensions)
        {
            string? icon=Add("file"+extension,false);
            if(icon is null){if(track)(missing??=[]).Add(extension);continue;}
            if(extension.Equals(".bmp",StringComparison.OrdinalIgnoreCase)){icons.TryAdd("BMP 图像",icon);icons.TryAdd("Bitmap image",icon);}
            using var ext=Registry.ClassesRoot.OpenSubKey(extension);using var shell=ext?.OpenSubKey("ShellNew");
            if(shell?.GetValue("ItemName") is string name)
            {
                var value=new StringBuilder(512);if(name.StartsWith('@')&&SHLoadIndirectString(name,value,(uint)value.Capacity,IntPtr.Zero)>=0)name=value.ToString();
                icons.TryAdd(Clean(name),icon);
            }
        }
    }
    private string? Add(string path,bool folder)
    {
        var info=new FileInfo();long started=Stopwatch.GetTimestamp();sourceQueries++;
        try{if(queryProvider is {} provider){var item=provider(path,folder);info.Icon=item.Icon;info.Type=item.Type;}
            else SHGetFileInfo(path,folder?0x10u:0x80u,ref info,(uint)Marshal.SizeOf<FileInfo>(),0x100|0x400|0x10|0x1);}
        finally{sourceMs+=Stopwatch.GetElapsedTime(started).TotalMilliseconds;}
        if(info.Icon==IntPtr.Zero)return null;
        try
        {
            started=Stopwatch.GetTimestamp();string? result;
            try{result=NativeMenuIcon.TryEncodeSmall(info.Icon);if(result is not null)smallEncoded++;else result=EncodeWpf(info.Icon);encoded++;}
            finally{encodeMs+=Stopwatch.GetElapsedTime(started).TotalMilliseconds;}
            icons.TryAdd(Clean(info.Type),result);return result;
        }
        finally{DestroyIcon(info.Icon);}
    }
    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    internal static string EncodeWpf(IntPtr icon)
    {
        var bitmap=Imaging.CreateBitmapSourceFromHIcon(icon,System.Windows.Int32Rect.Empty,BitmapSizeOptions.FromEmptyOptions());
        var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(bitmap));using var stream=new MemoryStream();encoder.Save(stream);
        return "data:image/png;base64,"+Convert.ToBase64String(stream.ToArray());
    }
    [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)]private struct FileInfo{public IntPtr Icon;public int Index;public uint Attributes;[MarshalAs(UnmanagedType.ByValTStr,SizeConst=260)]public string Name;[MarshalAs(UnmanagedType.ByValTStr,SizeConst=80)]public string Type;}
    [DllImport("shell32.dll",CharSet=CharSet.Unicode)]private static extern IntPtr SHGetFileInfo(string path,uint attributes,ref FileInfo info,uint size,uint flags);
    [DllImport("shlwapi.dll",CharSet=CharSet.Unicode)]private static extern int SHLoadIndirectString(string source,StringBuilder destination,uint size,IntPtr reserved);
    [DllImport("user32.dll")]private static extern bool DestroyIcon(IntPtr icon);
}
