param([Parameter(Mandatory)][ValidateSet('Enable','Disable')][string]$Mode,
      [Parameter(Mandatory)][ValidateRange(1,2147483647)][int]$CallerPid,
      [Parameter(Mandatory)][long]$CallerCreated)
$ErrorActionPreference='Stop'
# Invoked only by the installed settings UI via the fixed Windows system host.
# No user data path, command, SID, script, plugin or arbitrary service is accepted.
try {
    Add-Type -Path @((Join-Path $PSScriptRoot 'EarlyStartup.Policy.cs'),(Join-Path $PSScriptRoot 'EarlyStartup.Windows.cs')) -ReferencedAssemblies System.dll,System.Core.dll,System.Xml.dll,System.Xml.Linq.dll,System.Security.dll,Microsoft.CSharp.dll
    $root=[IO.Path]::GetDirectoryName($PSScriptRoot)
    [MagicCommunity.EarlyStartup.WindowsStore]::Configure($root,$CallerPid,$CallerCreated,($Mode -eq 'Enable'))
    exit 0
}catch{
    $failure=$_.Exception.GetBaseException()
    [Console]::Error.WriteLine($failure.Message)
    if($failure -is [AggregateException]){exit 36}
    if($failure -is [IO.InvalidDataException] -or $failure -is [UnauthorizedAccessException]){
        $stage=$failure.Data['MagicEarlyStartupStage']
        if($stage -is [int] -and $stage -ge 41 -and $stage -le 52){exit $stage}
        exit 33
    }
    if($failure -is [Runtime.InteropServices.COMException]){exit 34}
    if($failure -is [IO.IOException]){exit 35}
    exit 32
}
