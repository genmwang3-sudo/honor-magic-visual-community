using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
namespace MagicCommunity;
// Explicit user fallback only: real Explorer selects the authenticated Shell
// objects. No simulated clicks, keys, extension registry edits or file commands.
internal static class ShellExplorerSelection
{
    internal static object Open(string[] values)
    {
        if(values.Length==0)
        {
            string desktop=Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);
            if(!Directory.Exists(desktop))throw new DirectoryNotFoundException("找不到 Windows 桌面文件夹。");
            Process.Start(new ProcessStartInfo(desktop){UseShellExecute=true,Verb="open"})?.Dispose();
            return new{ok=true,locations=1,selectedCount=0};
        }

        return VisitSelections(values,static (parent,children)=>
            Marshal.ThrowExceptionForHR(SHOpenFolderAndSelectItems(parent,(uint)children.Length,children,0)));
    }

    // The folder and child PIDLs are valid for the duration of each visit.
    internal static object VisitSelections(string[] values,Action<IntPtr,IntPtr[]> visit)
    {
        var paths=ShellDesktop.ValidateSelection(values);
        var entries=new List<(IntPtr Absolute,IntPtr Parent)>(paths.Length);
        try
        {
            foreach(string path in paths)
            {
                Marshal.ThrowExceptionForHR(SHParseDisplayName(path,IntPtr.Zero,out var pidl,0,out _));
                try{entries.Add((pidl,ShellDesktop.CloneParentIdList(pidl)));}
                catch{Marshal.FreeCoTaskMem(pidl);throw;}
            }

            var groups=new List<List<(IntPtr Absolute,IntPtr Parent)>>();
            foreach(var entry in entries)
            {
                var group=groups.FirstOrDefault(g=>ILIsEqual(g[0].Parent,entry.Parent));
                if(group is null)groups.Add(group=[]);
                group.Add(entry);
            }
            if(groups.Count>8)throw new InvalidDataException("所选项目跨越过多位置，请分组定位。");

            foreach(var group in groups)
                visit(group[0].Parent,group.Select(entry=>ILFindLastID(entry.Absolute)).ToArray());
            return new{ok=true,locations=groups.Count,selectedCount=paths.Length};
        }
        finally
        {
            foreach(var entry in entries)
            {
                Marshal.FreeCoTaskMem(entry.Absolute);
                Marshal.FreeCoTaskMem(entry.Parent);
            }
        }
    }

    [DllImport("shell32.dll",CharSet=CharSet.Unicode,ExactSpelling=true)]private static extern int SHParseDisplayName(string path,IntPtr bind,out IntPtr pidl,uint mask,out uint attributes);
    [DllImport("shell32.dll")][return:MarshalAs(UnmanagedType.Bool)]private static extern bool ILIsEqual(IntPtr a,IntPtr b);
    [DllImport("shell32.dll")]private static extern IntPtr ILFindLastID(IntPtr pidl);
    [DllImport("shell32.dll")]private static extern int SHOpenFolderAndSelectItems(IntPtr folder,uint count,[MarshalAs(UnmanagedType.LPArray,SizeParamIndex=1)]IntPtr[] children,uint flags);
}
