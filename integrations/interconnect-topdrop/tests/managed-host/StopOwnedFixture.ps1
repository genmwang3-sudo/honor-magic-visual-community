param([Parameter(Mandatory)][string]$Batch,[Parameter(Mandatory)][int]$ReceiverId)
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot '../../../../tools/distribution/Win32Install.Core.ps1')
Initialize-MagicInstallNative
$expected=[IO.Path]::GetFullPath((Join-Path $Batch 'isolated-install/companions/interconnect/runtime/node.exe'))
$session=[IO.Path]::GetFullPath((Join-Path $Batch 'owned-data/interconnect/phone'))
$identity=[MagicCommunity.Setup.InstallNative]::ReadProcess($ReceiverId)
if(!$identity -or $identity.Path -ine $expected -or $identity.Sid -cne [Security.Principal.WindowsIdentity]::GetCurrent().User.Value -or $identity.Session -ne [Diagnostics.Process]::GetCurrentProcess().SessionId){throw 'Unexpected fixture process identity'}
Request-MagicReceiverExit $identity $session
