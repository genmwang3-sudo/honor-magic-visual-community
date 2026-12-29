# Optional signed sidecar. Independent of the existing mandatory Win32 inventory.
function Read-MagicExplorerManifest([string]$File){
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip=[IO.Compression.ZipFile]::OpenRead($File)
    try{
        $allow=@('AppxManifest.xml','AppxBlockMap.xml','[Content_Types].xml','AppxSignature.p7x','AppxMetadata/CodeIntegrity.cat')
        $seen=@{}
        foreach($entry in $zip.Entries){
            if($entry.FullName -cnotin $allow -or $seen.ContainsKey($entry.FullName)){throw 'Unexpected sparse package contents'}
            $seen[$entry.FullName]=$true
        }
        $item=$zip.GetEntry('AppxManifest.xml')
        if(!$item -or $item.Length -gt 65536 -or !$seen['AppxSignature.p7x']){throw 'Missing signed identity'}
        $inputStream=$item.Open()
        try{
            $xml=[xml]::new()
            $xml.XmlResolver=$null
            $reader=[Xml.XmlReader]::Create($inputStream,[Xml.XmlReaderSettings]::new())
            try{$xml.Load($reader)}finally{$reader.Dispose()}
            return $xml
        }finally{$inputStream.Dispose()}
    }finally{$zip.Dispose()}
}
function Assert-MagicExplorerManifest($Manifest,$Subject,$Version,$Source){
    $expected=New-MagicExplorerManifest $Source $Subject $Version
    if($Manifest.DocumentElement.OuterXml -cne $expected.DocumentElement.OuterXml){throw 'Explorer package manifest differs from this release'}
}
function New-MagicExplorerInput([string]$Source,[string]$Directory,[string]$Pin,[string]$Output){
    if(!$Directory -and !$Pin){return}
    if(!$Directory -or $Pin -cnotmatch '^[A-F0-9]{64}$'){throw 'Supply both the signed input directory and its approved receipt digest'}
    $dir=[IO.Path]::GetFullPath($Directory)
    Assert-ExplorerTree $dir
    $index=Join-Path $dir 'signed-input.json'
    Assert-ExplorerTree $index
    if((Get-Item -LiteralPath $index).Length -gt 16384 -or (Get-FileHash -LiteralPath $index).Hash -cne $Pin){throw 'Wrong release input'}
    $data=Get-Content -Raw -LiteralPath $index -Encoding UTF8|ConvertFrom-Json
    if($data.Protocol -cne 'Magic.Explorer/1' -or $data.Version -cnotmatch '^[1-9]\d{0,4}(\.\d{1,5}){3}$' -or
       ([version]$data.Version).ToString() -cne $data.Version -or $data.Publisher -cnotmatch '^CN=.+' -or
       $data.Signer -cnotmatch '^[A-F0-9]{64}$'){throw 'Malformed signed input'}
    $version=$data.Version
    if(@($version.Split('.')|Where-Object {[int]$_ -gt 65535}).Count){throw 'Invalid identity version'}
    $destination=Join-Path $Output 'Explorer'
    if(Test-Path -LiteralPath $destination){throw 'Use a fresh output directory'}
    [void][IO.Directory]::CreateDirectory($destination)
    $hashes=[ordered]@{}
    foreach($leaf in 'MagicInterconnect.msix','MagicInterconnectIdentity.exe','MagicInterconnectCommand.dll','MagicInterconnect.png'){
        $path=Join-Path $dir $leaf
        Assert-ExplorerTree $path
        if((Get-Item -LiteralPath $path).Length -gt 8MB){throw 'Unexpected component size'}
        $copy=Join-Path $destination $leaf
        [IO.File]::Copy($path,$copy)
        $hashes[$leaf]=(Get-FileHash -LiteralPath $copy).Hash
        if($hashes[$leaf] -cne $data.Files.$leaf){throw 'Signed input drift'}
        if($leaf -eq 'MagicInterconnect.png'){
            if($hashes[$leaf] -cne (Get-FileHash -LiteralPath "$Source/assets/community/update-app-icon.png").Hash){throw 'Unrecognized Explorer icon'}
        }else{Assert-ExplorerSigner $copy $data.Signer $data.Publisher}
    }
    $xml=Read-MagicExplorerManifest (Join-Path $destination 'MagicInterconnect.msix')
    Assert-MagicExplorerManifest $xml $data.Publisher $version $Source
    # Windows computes the publisher ID from the certificate subject, independently of the app name.
    $publisherId=(Get-MagicNativePackageFamily $data.Publisher).Split('_')[-1]
    $family="MagicCommunity.InterconnectExplorer_$publisherId"
    $policy=Join-Path $destination 'Win32Install.Explorer.ps1'
    [IO.File]::Copy((Join-Path $Source 'tools/distribution/Win32Install.Explorer.ps1'),$policy)
    $json=Join-Path $destination 'extension.json'
    [ordered]@{Protocol='Magic.Explorer/1';Version=$version;Family=$family;Publisher=$data.Publisher;Signer=$data.Signer;Files=$hashes}|
        ConvertTo-Json -Depth 4|Set-Content -LiteralPath $json -Encoding UTF8
    [pscustomobject]@{Version=$version;Family=$family;Receipt=$Pin;Files=$hashes;
        InventoryHash=(Get-FileHash -LiteralPath $json).Hash;PolicyHash=(Get-FileHash -LiteralPath $policy).Hash}
}
