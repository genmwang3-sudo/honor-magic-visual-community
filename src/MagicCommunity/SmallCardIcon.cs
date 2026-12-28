using System.IO;
using System.Runtime.InteropServices;

namespace MagicCommunity;

// Only request icons for fixed local media. Ordinary files use an extension
// association, so listing a result never loads a thumbnail or hydrates its data.
internal static class SmallCardIcon
{
    [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)]
    private struct Info
    {
        public nint Icon;
        public int Index;
        public uint Attributes;
        [MarshalAs(UnmanagedType.ByValTStr,SizeConst=260)] public string? Display;
        [MarshalAs(UnmanagedType.ByValTStr,SizeConst=80)] public string? Type;
    }
    [DllImport("shell32.dll",CharSet=CharSet.Unicode)]
    private static extern nint SHGetFileInfoW(string path,uint attrs,out Info info,uint size,uint flags);
    [DllImport("user32.dll")] private static extern bool DestroyIcon(nint icon);
    internal static string? Read(string path, bool directory = false)
    {
        if (!OperatingSystem.IsWindows() || string.IsNullOrEmpty(path)) return null;
        Info info=default;
        try
        {
            var extension=Path.GetExtension(path);
            bool specific=!directory && (extension.Equals(".exe",StringComparison.OrdinalIgnoreCase) ||
                extension.Equals(".lnk",StringComparison.OrdinalIgnoreCase)) &&
                Path.IsPathFullyQualified(path) && path.Length>=3 && path[1]==':' &&
                new DriveInfo(path[..3]).DriveType==DriveType.Fixed && File.Exists(path) &&
                (File.GetAttributes(path)&(FileAttributes.Offline|FileAttributes.ReparsePoint))==0;
            if (SHGetFileInfoW(specific ? path : directory ? "folder" : "file"+extension,
                directory?16u:128u,out info,(uint)Marshal.SizeOf<Info>(),specific?0x100u:0x110u)==0) return null;
            return NativeMenuIcon.TryEncodeSmall(info.Icon)?[22..];
        }
        catch (Exception ex) when (ex is not OutOfMemoryException) { return null; }
        finally { if(info.Icon!=0)DestroyIcon(info.Icon); }
    }
}
