param([string]$HostAddress,[string]$SessionRoot,[switch]$OpenPanel,[switch]$NoBrowser,[switch]$ChooseNetwork,[switch]$CheckNetwork)
$ErrorActionPreference='Stop'
& (Join-Path $PSScriptRoot 'start-lab-v2.ps1') -HostAddress $HostAddress -SessionRoot $SessionRoot -ChooseNetwork:$ChooseNetwork -CheckNetwork:$CheckNetwork
if($? -and $OpenPanel -and !$NoBrowser -and !$CheckNetwork){Start-Process 'http://127.0.0.1:18455/'}
