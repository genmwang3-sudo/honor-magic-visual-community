function Get-MagicInstallerSources([string]$Root) {
    # Keep the historical build receipt, including the non-installed .iss.
    # Check the list against the actual files copied to the Setup directory.
    $dist=Join-Path $Root 'tools/distribution'
    $expected=@('MagicCommunity.iss','Win32Install.ps1','Win32Install.Core.ps1','Win32Install.Native.cs','Win32Install.Cleanup.ps1','Win32ProfileCleanup.cs','Win32Install.EarlyStartup.ps1','EarlyStartup.ps1','EarlyStartup.Policy.cs','EarlyStartup.Windows.cs')
    $iss=[IO.File]::ReadAllText((Join-Path $dist 'MagicCommunity.iss'))
    $copied=@([regex]::Matches($iss,'(?im)^Source:\s*"([^"]+)";\s*DestDir:\s*"\{app\}\\Setup";') | ForEach-Object {$_.Groups[1].Value})
    if(!$copied.Count -or (Compare-Object $expected (@('MagicCommunity.iss')+$copied))){
        throw 'Setup file list differs from the installer inventory.'
    }
    foreach($file in $expected){
        @{path='tools/distribution/'+$file;sha256=(Get-FileHash -LiteralPath (Join-Path $dist $file)).Hash}
    }
}
# Cross-check installed-desktop.json and composition-renderer.json against the
# exact inventory that Setup will write and verify on disk. This enforces the
# same invariants as InstalledDesktop.VerifyFiles before an installer can be built.
function Assert-MagicStageManifestIntegrity {
    param([Parameter(Mandatory)][string]$StageDirectory,
          [Parameter(Mandatory)][hashtable]$Entries)
    $manifestPath=Join-Path $StageDirectory 'installed-desktop.json'
    if(!(Test-Path -LiteralPath $manifestPath -PathType Leaf)){
        throw 'Missing stage manifest: installed-desktop.json'
    }
    $manifest=Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
    if($manifest.protocol -cne 'Magic.Install/1'){
        throw ('Invalid installed-desktop.json protocol: '+$manifest.protocol)
    }
    $declared=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $tapCount=0
    foreach($prop in $manifest.files.PSObject.Properties){
        $name=$prop.Name
        if($name -cne [IO.Path]::GetFileName($name) -or $name.Contains(':') -or $declared.Count -ge 128 -or -not $declared.Add($name)){
            throw ('Invalid or duplicate installed-desktop.json entry: '+$name)
        }
        $expected=[string]$prop.Value
        if($expected -notmatch '^[0-9A-Fa-f]{64}$'){
            throw ('Invalid SHA-256 digest in installed-desktop.json: '+$name)
        }
        if(-not $Entries.ContainsKey($name)){
            throw ('installed-desktop.json entry missing from payload inventory: '+$name)
        }
        $actual=[string]$Entries[$name]
        if($actual -ine $expected){
            throw ('installed-desktop.json digest mismatch for '+$name+': manifest='+$expected+', payload='+$actual)
        }
        if($name.StartsWith('MagicWindowsStartStyleTap',[StringComparison]::OrdinalIgnoreCase)){
            $tapCount++
        }
    }
    if($tapCount -gt 1){
        throw ('installed-desktop.json contains multiple MagicWindowsStartStyleTap modules: '+$tapCount)
    }
    $requiredCore=@(
        'MagicWindowAction.exe','MagicTrayCapture.dll','MagicSystemNative.exe','MagicTaskbarGuard.exe',
        'MagicDesktopComposition.exe','MagicCommunity.dll','MagicCommunity.exe','MagicDesktopGuard.exe','MagicNativeEntry.exe',
        'msvcp140.dll','msvcp140_atomic_wait.dll','vcruntime140.dll','vcruntime140_1.dll'
    )
    foreach($req in $requiredCore){
        if(-not $declared.Contains($req)){
            throw ('installed-desktop.json missing required binary: '+$req)
        }
    }
    foreach($key in $Entries.Keys){
        if($key -match '^[^/]+\.(exe|dll)$' -and -not $declared.Contains($key)){
            throw ('Top-level binary not declared in installed-desktop.json: '+$key)
        }
    }
    $rendererPath=Join-Path $StageDirectory 'composition-renderer.json'
    if(Test-Path -LiteralPath $rendererPath -PathType Leaf){
        $renderer=Get-Content -LiteralPath $rendererPath -Raw -Encoding UTF8 | ConvertFrom-Json
        if($renderer.desktopTransition -cne 'black-v1'){
            throw ('Invalid composition-renderer.json desktopTransition: '+$renderer.desktopTransition)
        }
        $compHash=[string]$Entries['MagicDesktopComposition.exe']
        if(-not $compHash -or [string]$renderer.sha256 -ine $compHash){
            throw ('composition-renderer.json digest mismatch for MagicDesktopComposition.exe: manifest='+$renderer.sha256+', payload='+$compHash)
        }
    }
}
# Only relative names and SHA-256 digests are shipped. The installer embeds
# the hash separately so a truncated list cannot silently pass verification.
function Write-MagicInstallInventory {
    param([Parameter(Mandatory)]$Files,[Parameter(Mandatory)]$InstallerSources,
          [Parameter(Mandatory)][string]$OutputDirectory,[string]$StageDirectory)
    $entries=@{}
    $setup=foreach($item in $InstallerSources){
        if($item.path -ceq 'tools/distribution/MagicCommunity.iss'){continue}
        if($item.path -cnotmatch '^tools/distribution/[^\\/]+$'){throw 'Invalid installer source path.'}
        @{path='Setup/'+[IO.Path]::GetFileName($item.path);sha256=$item.sha256}
    }
    foreach($item in @($Files)+@($setup)){
        $name=$item.path.Replace('\','/')
        if($name -match '(^|/)(?:\.{0,2})(/|$)|[\x00-\x1f:*?"<>|]|[ .](/|$)' -or
           $entries.ContainsKey($name) -or $item.sha256 -notmatch '^[0-9a-f]{64}$'){
            throw ('Invalid or duplicate install inventory entry: '+$name)
        }
        $entries.Add($name,$item.sha256)
    }
    foreach($required in @('installed-desktop.json','MagicCommunity.dll','MagicEarlyStartupService.exe','Setup/Win32Install.ps1')){
        if(!$entries.ContainsKey($required)){throw ('Missing distribution input: '+$required)}
    }
    if($StageDirectory){
        Assert-MagicStageManifestIntegrity -StageDirectory $StageDirectory -Entries $entries
    }
    $lines=foreach($key in $entries.Keys|Sort-Object){$entries[$key]+'  '+$key}
    $path=Join-Path $OutputDirectory 'install-files.sha256'
    [IO.File]::WriteAllLines($path,[string[]]$lines,[Text.UTF8Encoding]::new($false))
    [pscustomobject]@{count=$entries.Count;sha256=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash}
}
