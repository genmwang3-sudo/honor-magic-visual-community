function Resolve-InterconnectPackageRoot([string]$Directory){
    if(!('InterconnectPackagePath' -as [type])){
        Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
public static class InterconnectPackagePath {
 [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)]
 public static extern uint GetFinalPathNameByHandle(SafeFileHandle handle,StringBuilder path,uint length,uint flags);
}
'@
    }
    $taskFile=[IO.File]::OpenRead((Join-Path $Directory 'app\MagicCommunity.dll'))
    try{$taskBuffer=[Text.StringBuilder]::new(32768);$taskLength=[InterconnectPackagePath]::GetFinalPathNameByHandle($taskFile.SafeFileHandle,$taskBuffer,32768,0);if(!$taskLength -or $taskLength -ge 32768){throw 'Cannot resolve package path'};$taskPhysical=$taskBuffer.ToString()}
    finally{$taskFile.Dispose()}
    if($taskPhysical.StartsWith('\\?\UNC\')){$taskPhysical='\\'+$taskPhysical.Substring(8)}elseif($taskPhysical.StartsWith('\\?\')){$taskPhysical=$taskPhysical.Substring(4)}
    return [IO.Path]::GetDirectoryName([IO.Path]::GetDirectoryName($taskPhysical))
}
