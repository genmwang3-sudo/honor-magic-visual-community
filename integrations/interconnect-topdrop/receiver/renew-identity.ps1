param([Parameter(Mandatory)][string]$Directory,[Parameter(Mandatory)][string]$HostAddress)
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'receiver-identity.ps1')
Update-InterconnectCertificate -Directory $Directory -HostAddress $HostAddress | ConvertTo-Json -Compress
