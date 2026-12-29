param([string]$HostAddress,[string]$SessionRoot,[string]$NodePath,[string]$SessionName='topdrop-isolated',[string]$JavaHome='D:\Program Files\Android\Android Studio\jbr',[switch]$FilesV1Only,[switch]$ChooseNetwork,[switch]$CheckNetwork,[string]$InterfaceId,[string]$InterfaceName,[string]$ExpectedPeerId,[string]$StartupLease,[ValidateRange(1024,65535)][int]$Port=18451,[ValidateRange(1024,65535)][int]$DownloadPort=18088,[ValidateRange(1024,65535)][int]$PanelPort=18455,[ValidateRange(1024,65535)][int]$NativePort=18456)
$ErrorActionPreference='Stop'
$root=$PSScriptRoot
if($SessionName -notmatch '^[a-zA-Z0-9-]{1,64}$'){throw 'Invalid session name'}
$directory=if($SessionRoot){Join-Path ([IO.Path]::GetFullPath($SessionRoot)) $SessionName}else{Join-Path $root ('live-private\'+$SessionName)}
. (Join-Path $root 'network-address.ps1')
. (Join-Path $root 'receiver-ports.ps1')
$configPath=Join-Path $directory 'config.json'
$old=if(Test-Path -LiteralPath $configPath){Get-Content -LiteralPath $configPath -Raw | ConvertFrom-Json}else{$null}
$selected=Select-LanAddress -Candidates @(Get-LanAddressCandidates) -HostAddress $HostAddress -PreviousAddress $old.host -ChooseNetwork:$ChooseNetwork -NonInteractive:$CheckNetwork
$HostAddress=$selected.Address
Write-Host ("已选择网络  {0}  {1}  {2}" -f $selected.Name,$selected.Kind,$HostAddress)
if($CheckNetwork){return}
$ip=[Net.IPAddress]::Parse($HostAddress);$octets=$ip.GetAddressBytes()
if($octets.Length -ne 4 -or !($octets[0] -eq 10 -or ($octets[0] -eq 192 -and $octets[1] -eq 168) -or ($octets[0] -eq 172 -and $octets[1] -ge 16 -and $octets[1] -le 31))){throw 'Only private IPv4 is supported'}
if(!(Test-Path -LiteralPath (Join-Path $root 'dist\hulian-topdrop-test.apk'))){throw 'Top-drop source only: build the matching test APK after build authorization, then copy it into receiver/dist.'}
[IO.Directory]::CreateDirectory($directory) | Out-Null
# Restrict only this newly scoped experiment directory, never the parent profile or workspace.
$directoryInfo=[IO.DirectoryInfo]::new($directory)
$acl=[IO.FileSystemAclExtensions]::GetAccessControl($directoryInfo,[Security.AccessControl.AccessControlSections]::Access)
$acl.SetAccessRuleProtection($true,$false)
foreach($rule in $acl.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier])){$acl.RemoveAccessRuleAll($rule)}
$userSid=[Security.Principal.WindowsIdentity]::GetCurrent().User
$systemSid=[Security.Principal.SecurityIdentifier]::new('S-1-5-18')
foreach($sid in @($userSid,$systemSid)){$acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new($sid,'FullControl','ContainerInherit,ObjectInherit','None','Allow'))}
[IO.FileSystemAclExtensions]::SetAccessControl($directoryInfo,$acl)
$pidFile=Join-Path $directory 'receiver.pid'
if(Test-Path -LiteralPath $pidFile){
    $receiverId=[int](Get-Content -LiteralPath $pidFile)
    $previous=Get-CimInstance Win32_Process -Filter "ProcessId = $receiverId" -ErrorAction SilentlyContinue
    $scriptPath=Join-Path $root 'receiver-cli.mjs'
    if($previous.Name -eq 'node.exe' -and $previous.CommandLine -and
        $previous.CommandLine.IndexOf($scriptPath,[StringComparison]::OrdinalIgnoreCase) -ge 0 -and
        $previous.CommandLine.IndexOf($directory,[StringComparison]::OrdinalIgnoreCase) -ge 0){
        throw "Receiver $receiverId still serves this session. Use manage-lab Stop first."
    }
}
$reserved=[Collections.Generic.HashSet[int]]::new()
$Port=Resolve-InterconnectPort -Address $ip -Preferred $Port -Previous $old.port -Allowed $InterconnectPhonePorts -Fixed:($PSBoundParameters.ContainsKey('Port')) -Reserved $reserved
$DownloadPort=Resolve-InterconnectPort -Address $ip -Preferred $DownloadPort -Previous $old.downloadPort -Fixed:($PSBoundParameters.ContainsKey('DownloadPort')) -Reserved $reserved
$PanelPort=Resolve-InterconnectPort -Address ([Net.IPAddress]::Loopback) -Preferred $PanelPort -Previous $old.panelPort -Fixed:($PSBoundParameters.ContainsKey('PanelPort')) -Reserved $reserved
$NativePort=Resolve-InterconnectPort -Address ([Net.IPAddress]::Loopback) -Preferred $NativePort -Previous $old.nativePort -Fixed:($PSBoundParameters.ContainsKey('NativePort')) -Reserved $reserved
. (Join-Path $root 'receiver-identity.ps1')
if($ExpectedPeerId -and $old.host -cne $HostAddress){throw 'Legacy receiver address changed before startup.'}
$null=Update-InterconnectCertificate -Directory $directory -HostAddress $HostAddress -ExpectedPeerId $ExpectedPeerId
if($ExpectedPeerId){
    # Preserve an existing binding; only the authenticated /network/update may create one.
    $InterfaceId=$old.interfaceId
    $InterfaceName=$old.interfaceName
}
$pwshPath=Join-Path $PSHOME 'pwsh.exe'
[IO.File]::WriteAllText($configPath,(@{host=$HostAddress;interfaceId=$InterfaceId;interfaceName=$InterfaceName;javaHome=$JavaHome;pwshPath=$pwshPath;port=$Port;downloadPort=$DownloadPort;panelPort=$PanelPort;nativePort=$NativePort;filesV1Only=[bool]$FilesV1Only;downloadTarget='downloads';deviceName=[Environment]::MachineName}|ConvertTo-Json -Compress))
$bundledNode=Join-Path $root '..\runtime\node.exe'
$node=if($NodePath){(Resolve-Path -LiteralPath $NodePath).Path}elseif(Test-Path -LiteralPath $bundledNode){[IO.Path]::GetFullPath($bundledNode)}else{(Get-Command node).Source}
$script=Join-Path $root 'receiver-cli.mjs'
$startupNonce=if($StartupLease){. (Join-Path $root 'startup-lease.ps1');Get-InterconnectStartupNonce -Directory $directory -Lease $StartupLease}else{$null}
$process=Start-Process -FilePath $node -ArgumentList @(('"'+$script+'"'),('"'+$directory+'"')) -WorkingDirectory $root -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $directory 'receiver.log') -RedirectStandardError (Join-Path $directory 'receiver-error.log')
$adopted=-not [bool]$StartupLease
try{
# Retain the exact kernel process object until adoption/cleanup; never reacquire
# a later process by a potentially reused PID during cancellation.
$receiverHandle=$process.SafeHandle
$deadline=[DateTime]::UtcNow.AddSeconds(20)
do {
    $process.Refresh()
    if($process.HasExited){Get-Content -LiteralPath (Join-Path $directory 'receiver-error.log');throw 'Receiver failed to start'}
    if((Test-Path -LiteralPath $pidFile) -and [int](Get-Content -LiteralPath $pidFile) -eq $process.Id){break}
    Start-Sleep -Milliseconds 250
} while([DateTime]::UtcNow -lt $deadline)
if(!(Test-Path -LiteralPath $pidFile) -or [int](Get-Content -LiteralPath $pidFile) -ne $process.Id){throw 'Receiver warm-up did not finish. Check the receiver log.'}
if($StartupLease){
    $temporary=$StartupLease+'.ready-pending';[IO.File]::WriteAllText($temporary,$startupNonce);[IO.File]::Move($temporary,$StartupLease+'.ready')
    Wait-InterconnectStartupAdoption -Lease $StartupLease -Nonce $startupNonce -Receiver $process
    $adopted=$true
}
Write-Output "Receiver PID: $($process.Id)"
Write-Output "Phone: http://${HostAddress}:${DownloadPort}/"
Write-Output "PC: http://127.0.0.1:$PanelPort/"
}finally{if($StartupLease){Stop-InterconnectUnadoptedReceiver -Receiver $process -Adopted $adopted};$process.Dispose()}
