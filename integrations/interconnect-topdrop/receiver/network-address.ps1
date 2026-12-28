# Address discovery is read-only. Never change routes, VPNs or adapters.
function Test-LanIPv4([string]$Address) {
    $parsed=$null
    if($Address -notmatch '^\d{1,3}(\.\d{1,3}){3}$' -or ![Net.IPAddress]::TryParse($Address,[ref]$parsed)){return $false}
    $b=$parsed.GetAddressBytes()
    return $b.Length -eq 4 -and ($b[0] -eq 10 -or ($b[0] -eq 192 -and $b[1] -eq 168) -or ($b[0] -eq 172 -and $b[1] -ge 16 -and $b[1] -le 31))
}
function Get-LanAddressCandidates {
    foreach($adapter in [Net.NetworkInformation.NetworkInterface]::GetAllNetworkInterfaces()){
        if($adapter.OperationalStatus -ne 'Up'){continue}
        $properties=$adapter.GetIPProperties()
        $type=$adapter.NetworkInterfaceType.ToString()
        $physicalType=$type -in @('Wireless80211','Ethernet','GigabitEthernet','FastEthernetFx','FastEthernetT')
        $virtual=($adapter.Name+' '+$adapter.Description) -match '(?i)wintun|wireguard|tailscale|zerotier|vpn|virtualbox|vmware|hyper-v|vethernet|loopback|tap-|tap windows'
        foreach($unicast in $properties.UnicastAddresses){
            $address=$unicast.Address.ToString()
            if(!(Test-LanIPv4 $address) -or $unicast.DuplicateAddressDetectionState -ne 'Preferred'){continue}
            [pscustomobject]@{
                Address=$address; Name=$adapter.Name; Description=$adapter.Description
                Kind=$(if($type -eq 'Wireless80211'){'Wi-Fi'}elseif($physicalType){'以太网 / USB'}else{'虚拟网络'})
                Automatic=($physicalType -and !$virtual)
                HasGateway=(@($properties.GatewayAddresses | Where-Object {Test-LanIPv4 $_.Address.ToString()}).Count -gt 0)
            }
        }
    }
}
function Select-LanAddress {
    param([object[]]$Candidates,[string]$HostAddress,[string]$PreviousAddress,[switch]$ChooseNetwork,[switch]$NonInteractive)
    $all=@($Candidates | Sort-Object -Property Address -Unique)
    if($HostAddress){
        if(!(Test-LanIPv4 $HostAddress)){throw '请输入标准格式的局域网 IPv4 地址。'}
        if(!($all | Where-Object {$_.Address -eq $HostAddress})){throw "地址 $HostAddress 未分配给当前已连接的网卡。请重新选择网络。"}
        return ($all | Where-Object {$_.Address -eq $HostAddress} | Select-Object -First 1)
    }
    $usable=@($all | Where-Object Automatic | Sort-Object @{Expression={if($_.Kind -eq 'Wi-Fi'){0}else{1}}},Name,Address)
    if(!$usable.Count){throw '未找到可用的局域网 IPv4。请让电脑连接手机热点、同一 Wi-Fi、有线局域网或 USB 网络后重试。虚拟 VPN 地址不会被自动选中。'}
    if(!$ChooseNetwork){
        $previous=@($usable | Where-Object {$_.Address -eq $PreviousAddress})
        if($previous.Count -eq 1){return $previous[0]}
        $wifi=@($usable | Where-Object {$_.Kind -eq 'Wi-Fi'})
        if($wifi.Count -eq 1){return $wifi[0]}
        if(!$wifi.Count -and $usable.Count -eq 1){return $usable[0]}
    }
    if($NonInteractive){throw ('存在多个局域网地址，请用 -HostAddress 指定，或双击“选择网络并启动”。候选为 '+(($usable | ForEach-Object {$_.Name+' '+$_.Address}) -join '、'))}
    Write-Host '请选择与手机相连的网络'
    for($i=0;$i -lt $usable.Count;$i++){Write-Host ("  {0}. {1}  {2}  {3}" -f ($i+1),$usable[$i].Name,$usable[$i].Kind,$usable[$i].Address)}
    while($true){
        $answer=Read-Host '输入序号，直接回车取消'
        if([string]::IsNullOrWhiteSpace($answer)){throw '已取消启动，未修改网络设置。'}
        $index=0
        if([int]::TryParse($answer,[ref]$index) -and $index -ge 1 -and $index -le $usable.Count){return $usable[$index-1]}
        Write-Host '请输入列表中的序号。'
    }
}
