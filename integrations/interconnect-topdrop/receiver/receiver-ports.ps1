# Probe only the address on which this receiver will listen. Never stop the
# process using a port, and never silently change an explicitly requested port.
$InterconnectPhonePorts=@(18443,18444,18445,18449,18451,18453)
function Resolve-InterconnectPort {
    param(
        [Parameter(Mandatory)][Net.IPAddress]$Address,
        [Parameter(Mandatory)][ValidateRange(1024,65535)][int]$Preferred,
        [int]$Previous,
        [int[]]$Allowed=@(),
        [switch]$Fixed,
        [Parameter(Mandatory)][AllowEmptyCollection()][Collections.Generic.HashSet[int]]$Reserved
    )
    $choices=if($Fixed){@($Preferred)}elseif($Allowed.Count){@($Previous,$Preferred)+$Allowed|Where-Object {$_-in$Allowed}|Select-Object -Unique}elseif($Previous -ge 1024 -and $Previous -le 65535){@($Previous,$Preferred,0)|Select-Object -Unique}else{@($Preferred,0)}
    foreach($choice in $choices){
        if($Allowed.Count-and$choice-notin$Allowed){continue}
        if($choice -ne 0 -and ($choice -lt 1024 -or $choice -gt 65535 -or $Reserved.Contains($choice))){continue}
        if($choice -eq 0 -and $Fixed){continue}
        for($attempt=0;$attempt -lt 8;$attempt++){
            $listener=[Net.Sockets.TcpListener]::new($Address,$choice)
            $listener.ExclusiveAddressUse=$true
            try{
                $listener.Start()
                $selected=$listener.LocalEndpoint.Port
                if(!$Reserved.Contains($selected)){
                    [void]$Reserved.Add($selected)
                    return $selected
                }
            }catch [Net.Sockets.SocketException]{
                if($_.Exception.SocketErrorCode -notin @([Net.Sockets.SocketError]::AddressAlreadyInUse,[Net.Sockets.SocketError]::AccessDenied)){throw}
                break
            }finally{$listener.Stop()}
        }
    }
    throw [IO.IOException]::new("INTERCONNECT_PORT_BUSY: $Address`:$Preferred")
}
