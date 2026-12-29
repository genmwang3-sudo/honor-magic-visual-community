using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace MagicCommunity;

// The Shell New handler reports the exact created PIDL through this service.
// Attach only for New commands; other extensions keep their original site.
[ComVisible(true),ClassInterface(ClassInterfaceType.None)]
public sealed class ShellNewItemSite:ShellNewItemSite.INewMenuClient,ShellNewItemSite.IServiceProvider,IDisposable
{
    public sealed record CreatedItem(string Path,FileIdentity Identity);
    private sealed record HeldItem(SafeFileHandle Handle,FileIdentity Identity);
    private readonly object gate=new();
    private readonly List<HeldItem> held=[];
    private IServiceProvider? fallback;
    private bool reported,failed,disposed;
    public bool Reported=>Volatile.Read(ref reported);
    public string? CreatedPath{get;private set;}
    // A share-delete attribute handle follows the exact object through a
    // wizard rename without moving it or blocking the provider's write.
    public static CreatedItem Capture(string path){
        using var handle=Open(path);return new(System.IO.Path.GetFullPath(path),Identity(handle));
    }
    public CreatedItem[] Snapshot(string? directory=null){
        lock(gate){
            if(failed)throw new LayoutEditException("Windows 未提供可核对的新建项目身份，文件保留原处。");
            var result=new List<CreatedItem>();
            foreach(var item in held){
                if(!GetFileInformationByHandle(item.Handle,out var info))throw new Win32Exception(Marshal.GetLastWin32Error());
                if(info.Links==0)continue; // A cancelled wizard can remove its placeholder.
                string path=Name(item.Handle,0);
                if(path.StartsWith(@"\\?\UNC\",StringComparison.OrdinalIgnoreCase))path=@"\\"+path[8..];
                else if(path.StartsWith(@"\\?\",StringComparison.Ordinal))path=path[4..];
                if(directory is not null&&!WindowsFolderExpansion.Direct(directory,path))throw new LayoutEditException("Windows 新建结果不在捕获的目录中，未更改集合。");
                if(Capture(path).Identity!=item.Identity)throw new LayoutEditException("Windows 新建结果身份已变化，未更改集合。");
                result.Add(new(path,item.Identity));
            }
            return result.DistinctBy(item=>item.Path,StringComparer.OrdinalIgnoreCase).ToArray();
        }
    }
    public void Dispose(){lock(gate){disposed=true;foreach(var item in held)item.Handle.Dispose();held.Clear();fallback=null;}}
    private static SafeFileHandle Open(string path){
        var handle=CreateFile(path,0x80,7,IntPtr.Zero,3,0x02000000|0x00200000,IntPtr.Zero);
        if(handle.IsInvalid){int error=Marshal.GetLastWin32Error();handle.Dispose();throw new Win32Exception(error);}
        if(!GetFileInformationByHandle(handle,out var info)||(info.Attributes&0x400)!=0){handle.Dispose();throw new IOException("新建结果不是普通本地项目。");}
        return handle;
    }
    private static FileIdentity Identity(SafeFileHandle handle){
        if(!GetFileInformationByHandle(handle,out var info))throw new Win32Exception(Marshal.GetLastWin32Error());
        string volume=Name(handle,1);int end=volume.IndexOf('}');
        if(end<0||!volume.StartsWith(@"\\?\Volume{",StringComparison.OrdinalIgnoreCase))throw new IOException("无法核对新建项目的磁盘身份。");
        return new(volume[..(end+1)].ToUpperInvariant(),info.Serial,((ulong)info.High<<32)|info.Low);
    }
    private static string Name(SafeFileHandle handle,uint flags){
        var value=new StringBuilder(32768);uint count=GetFinalPathNameByHandle(handle,value,(uint)value.Capacity,flags);
        if(count==0||count>=value.Capacity)throw new Win32Exception(Marshal.GetLastWin32Error());
        return value.ToString();
    }
    public static ShellNewItemSite? Attach(object menu)
    {
        if(menu is not IObjectWithSite site)return null;
        var result=new ShellNewItemSite();IntPtr pointer=IntPtr.Zero;
        try
        {
            var iid=typeof(IServiceProvider).GUID;
            if(site.GetSite(ref iid,out pointer)>=0&&pointer!=IntPtr.Zero)result.fallback=(IServiceProvider)Marshal.GetObjectForIUnknown(pointer);
            return site.SetSite(result)>=0?result:null;
        }
        finally{if(pointer!=IntPtr.Zero)Marshal.Release(pointer);}
    }
    public int QueryService(ref Guid service,ref Guid iid,out IntPtr value)
    {
        DesktopContextMenu.Trace?.Invoke($"new-service {service} {iid}");
        value=IntPtr.Zero;
        if(service==typeof(INewMenuClient).GUID&&iid==typeof(INewMenuClient).GUID){value=Marshal.GetComInterfaceForObject(this,typeof(INewMenuClient));return 0;}
        return fallback?.QueryService(ref service,ref iid,out value)??unchecked((int)0x80004002);
    }
    public int IncludeItems(out uint flags){DesktopContextMenu.Trace?.Invoke("new-include");flags=3;return 0;}
    public int SelectAndEditItem(IntPtr pidl,uint flags)
    {
        DesktopContextMenu.Trace?.Invoke("new-result");
        IntPtr value=IntPtr.Zero;
        try{
            if(SHGetNameFromIDList(pidl,0x80058000,out value)<0)throw new IOException("Windows 未返回新建路径。");
            CreatedPath=Marshal.PtrToStringUni(value)??throw new IOException("Windows 未返回新建路径。");
            var handle=Open(CreatedPath);
            try{
                var identity=Identity(handle);
                lock(gate){
                    if(disposed||held.Any(item=>item.Identity==identity))return 0;
                    if(held.Count>=16){failed=true;return 0;}
                    held.Add(new(handle,identity));handle=null!;
                }
            }finally{handle?.Dispose();}
        }catch(Exception error)when(error is IOException or UnauthorizedAccessException or Win32Exception or ArgumentException){lock(gate)failed=true;}
        finally{if(value!=IntPtr.Zero)Marshal.FreeCoTaskMem(value);Volatile.Write(ref reported,true);}
        return 0;
    }
    [StructLayout(LayoutKind.Sequential)]private struct FileInfoNative{public uint Attributes;public FILETIME Creation,Access,Write;public uint Serial,SizeHigh,SizeLow,Links,High,Low;}
    [DllImport("kernel32.dll",EntryPoint="CreateFileW",CharSet=CharSet.Unicode,SetLastError=true)]private static extern SafeFileHandle CreateFile(string path,uint access,uint share,IntPtr security,uint creation,uint flags,IntPtr template);
    [DllImport("kernel32.dll",SetLastError=true)]private static extern bool GetFileInformationByHandle(SafeFileHandle handle,out FileInfoNative info);
    [DllImport("kernel32.dll",EntryPoint="GetFinalPathNameByHandleW",CharSet=CharSet.Unicode,SetLastError=true)]private static extern uint GetFinalPathNameByHandle(SafeFileHandle handle,StringBuilder path,uint size,uint flags);
    [DllImport("shell32.dll")]private static extern int SHGetNameFromIDList(IntPtr pidl,uint name,out IntPtr path);
    [ComImport,Guid("FC4801A3-2BA9-11CF-A229-00AA003D7352"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    internal interface IObjectWithSite
    {
        [PreserveSig]int SetSite([MarshalAs(UnmanagedType.IUnknown)]object site);
        [PreserveSig]int GetSite(ref Guid iid,out IntPtr value);
    }
    [ComVisible(true),Guid("6D5140C1-7436-11CE-8034-00AA006009FA"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    public interface IServiceProvider{[PreserveSig]int QueryService(ref Guid service,ref Guid iid,out IntPtr value);}
    [ComVisible(true),Guid("dcb07fdc-3bb5-451c-90be-966644fed7b0"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    public interface INewMenuClient
    {
        [PreserveSig]int IncludeItems(out uint flags);
        [PreserveSig]int SelectAndEditItem(IntPtr pidl,uint flags);
    }
}
