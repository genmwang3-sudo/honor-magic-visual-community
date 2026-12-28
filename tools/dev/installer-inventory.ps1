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
# Only relative names and SHA-256 digests are shipped. The installer embeds
# the hash separately so a truncated list cannot silently pass verification.
function Write-MagicInstallInventory {
    param([Parameter(Mandatory)]$Files,[Parameter(Mandatory)]$InstallerSources,
          [Parameter(Mandatory)][string]$OutputDirectory)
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
    $lines=foreach($key in $entries.Keys|Sort-Object){$entries[$key]+'  '+$key}
    $path=Join-Path $OutputDirectory 'install-files.sha256'
    [IO.File]::WriteAllLines($path,[string[]]$lines,[Text.UTF8Encoding]::new($false))
    [pscustomobject]@{count=$entries.Count;sha256=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash}
}
