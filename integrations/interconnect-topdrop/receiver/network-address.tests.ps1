$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'network-address.ps1')
$count=0
function Check($condition,$label){if(!$condition){throw $label};$script:count++;Write-Output ("PASS "+$label)}
function Candidate($ip,$kind='Wi-Fi',$automatic=$true){[pscustomobject]@{Address=$ip;Name=$kind;Kind=$kind;Automatic=$automatic}}
$wifi=Candidate '192.168.45.20'
$usb=Candidate '10.20.30.4' '以太网 / USB'
$vpn=Candidate '172.31.1.2' '虚拟网络' $false
Check ((Select-LanAddress -Candidates @($wifi,$usb,$vpn) -NonInteractive).Address -eq $wifi.Address) 'Wi-Fi wins over USB and VPN'
Check ((Select-LanAddress -Candidates @($usb,$vpn) -NonInteractive).Address -eq $usb.Address) 'USB works without Wi-Fi'
Check ((Select-LanAddress -Candidates @($wifi,$wifi) -NonInteractive).Address -eq $wifi.Address) 'Duplicate address is deduplicated'
Check ((Select-LanAddress -Candidates @($wifi,$usb) -PreviousAddress $usb.Address -NonInteractive).Address -eq $usb.Address) 'Explicit previous live network is retained'
Check ((Select-LanAddress -Candidates @($wifi,$usb) -PreviousAddress '10.99.99.9' -NonInteractive).Address -eq $wifi.Address) 'Stale previous address is ignored'
$rejected=$false;try{Select-LanAddress -Candidates @($wifi,$usb) -HostAddress '10.99.99.9' -NonInteractive|Out-Null}catch{$rejected=$true}
Check $rejected 'An unassigned explicit address is rejected'
$rejected=$false;try{Select-LanAddress -Candidates @($vpn) -NonInteractive|Out-Null}catch{$rejected=$true}
Check $rejected 'VPN-only network is not silently chosen'
$rejected=$false;try{Select-LanAddress -Candidates @($wifi,(Candidate '192.168.46.20')) -NonInteractive|Out-Null}catch{$rejected=$true}
Check $rejected 'Two Wi-Fi networks require selection'
Check (!(Test-LanIPv4 '127.0.0.1') -and !(Test-LanIPv4 '169.254.2.3') -and !(Test-LanIPv4 '8.8.8.8') -and (Test-LanIPv4 '172.16.5.4')) 'Only private IPv4 is eligible'
function Read-Host {param($Prompt) '2'}
Check ((Select-LanAddress -Candidates @($wifi,$usb) -ChooseNetwork).Address -eq $usb.Address) 'Numbered picker selects USB'
Write-Output ("Passed "+$count+" network checks")
