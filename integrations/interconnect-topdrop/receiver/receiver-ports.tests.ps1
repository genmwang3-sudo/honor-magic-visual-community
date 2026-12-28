$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'receiver-ports.ps1')
$checks=0
function Check($pass,$name){if(!$pass){throw $name};$script:checks++;Write-Output "PASS $name"}
$address=[Net.IPAddress]::Loopback
$occupied=[Net.Sockets.TcpListener]::new($address,0);$occupied.ExclusiveAddressUse=$true;$occupied.Start()
try{
    $busy=$occupied.LocalEndpoint.Port
    $reserved=[Collections.Generic.HashSet[int]]::new()
    $chosen=Resolve-InterconnectPort -Address $address -Preferred $busy -Previous $busy -Reserved $reserved
    Check ($chosen-ne$busy-and$chosen-ge1024) 'Occupied defaults select an available port'
    $other=Resolve-InterconnectPort -Address $address -Preferred $chosen -Previous $chosen -Reserved $reserved
    Check ($other-ne$chosen-and$other-ne$busy) 'The four listeners cannot select the same port'
    $reserved=[Collections.Generic.HashSet[int]]::new()
    $retained=Resolve-InterconnectPort -Address $address -Preferred $busy -Previous $chosen -Reserved $reserved
    Check ($retained-eq$chosen) 'A previously selected available port is retained across restart'
    $rejected=$false
    try{Resolve-InterconnectPort -Address $address -Preferred $busy -Fixed -Reserved ([Collections.Generic.HashSet[int]]::new())|Out-Null}catch{$rejected=$_.Exception.Message.Contains('INTERCONNECT_PORT_BUSY')}
    Check $rejected 'An explicit occupied port returns an actionable failure'
    Check ($occupied.LocalEndpoint.Port-eq$busy) 'The process holding the original port is left running'
    $probe=[Net.Sockets.TcpListener]::new($address,$chosen);$probe.ExclusiveAddressUse=$true
    try{$probe.Start();Check $true 'Probing does not keep an extra listener open'}finally{$probe.Stop()}
    $preferred=Resolve-InterconnectPort -Address $address -Preferred $chosen -Reserved ([Collections.Generic.HashSet[int]]::new())
    Check ($preferred-eq$chosen) 'A fresh session uses its available default before choosing an ephemeral port'
    $fixed=Resolve-InterconnectPort -Address $address -Preferred $chosen -Previous $other -Fixed -Reserved ([Collections.Generic.HashSet[int]]::new())
    Check ($fixed-eq$chosen) 'An explicit available port takes priority over remembered values'
    $compatible=Resolve-InterconnectPort -Address $address -Preferred $busy -Allowed @($busy,$chosen) -Reserved ([Collections.Generic.HashSet[int]]::new())
    Check ($compatible-eq$chosen) 'Phone endpoint fallback stays within the mobile-compatible port set'
    $rejected=$false
    try{Resolve-InterconnectPort -Address $address -Preferred $busy -Allowed @($busy) -Reserved ([Collections.Generic.HashSet[int]]::new())|Out-Null}catch{$rejected=$_.Exception.Message.Contains('INTERCONNECT_PORT_BUSY')}
    Check $rejected 'An exhausted phone port set reports failure instead of selecting an incompatible port'
    $mobile=[IO.File]::ReadAllText((Join-Path $PSScriptRoot '../phone/android/PinnedClient.java'))
    $mobilePorts=@([regex]::Matches($mobile,'url\.getPort\(\)!=([0-9]+)')|ForEach-Object {[int]$_.Groups[1].Value})
    Check (($mobilePorts-join',')-eq($InterconnectPhonePorts-join',')) 'Receiver phone ports match the existing Android endpoint validator'
}finally{$occupied.Stop()}
Write-Output "Passed $checks receiver port checks"
