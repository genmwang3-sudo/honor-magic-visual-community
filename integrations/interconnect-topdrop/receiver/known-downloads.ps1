param([switch]$Open)
$ErrorActionPreference='Stop'
# Resolve the current user's redirected Downloads known folder, never a machine-specific path.
if(!('MagicInterconnect.KnownFolders' -as [type])){
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
namespace MagicInterconnect {
    public static class KnownFolders {
        [DllImport("shell32.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
        private static extern int SHGetKnownFolderPath(ref Guid id, uint flags, IntPtr token, out IntPtr path);
        public static string Downloads() {
            var id=new Guid("374DE290-123F-4565-9164-39C4925E467B");
            IntPtr path=IntPtr.Zero;
            try {
                // KF_FLAG_CREATE creates only the registered folder when it does not yet exist.
                Marshal.ThrowExceptionForHR(SHGetKnownFolderPath(ref id, 0x8000, IntPtr.Zero, out path));
                return Marshal.PtrToStringUni(path);
            } finally { if(path!=IntPtr.Zero) Marshal.FreeCoTaskMem(path); }
        }
    }
}
'@
}
$downloads=[MagicInterconnect.KnownFolders]::Downloads()
if(!$downloads -or ![IO.Path]::IsPathFullyQualified($downloads)){throw '无法定位系统“下载”文件夹。请检查 Windows 文件夹设置。'}
if($Open){Start-Process -FilePath explorer.exe -ArgumentList @('"'+$downloads+'"')}
else{Write-Output $downloads}
