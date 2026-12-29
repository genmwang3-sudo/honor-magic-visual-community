# Dot-sourcing has no system effects. The caller already validated the install
# target and holds its normal maintenance lease. No service is created here.
function Initialize-MagicEarlyStartupStore {
    if(-not ('MagicCommunity.EarlyStartup.WindowsStore' -as [type])){
        Add-Type -Path @((Join-Path $PSScriptRoot 'EarlyStartup.Policy.cs'),(Join-Path $PSScriptRoot 'EarlyStartup.Windows.cs')) -ReferencedAssemblies System.dll,System.Core.dll,System.Xml.dll,System.Xml.Linq.dll,System.Security.dll,Microsoft.CSharp.dll
    }
}

# Stop acquires Setup\early-startup.lock. Restore its parent only on the
# validated registered upgrade path, and only for an owned service. Never
# replace an existing entry or trust code from the damaged installation.
function Restore-MagicEarlyStartupLeaseDirectory([string]$CodeRoot) {
    $path=Join-Path $CodeRoot 'Setup'
    $item=Get-MagicInstallPathItem $path
    if($item){
        if(!$item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)){throw '安装维护目录存在冲突，未覆盖。'}
        return
    }
    if((Get-MagicRegisteredRoot) -ine $CodeRoot){return}
    Initialize-MagicEarlyStartupStore
    $store=[MagicCommunity.EarlyStartup.WindowsStore]::new($CodeRoot)
    if(!$store.ReadService().Exists){return}
    Initialize-MagicInstallNative
    [MagicCommunity.Setup.InstallNative]::CreateProtectedDirectory($path,(New-MagicInstallAcl).GetSecurityDescriptorBinaryForm())
}
function Invoke-MagicEarlyStartupMaintenance([string]$CodeRoot,[ValidateSet('Stop','Verify','Remove')][string]$Action) {
    Initialize-MagicEarlyStartupStore
    [MagicCommunity.EarlyStartup.WindowsStore]::Maintenance($CodeRoot,$Action)
}
