param(
    [Parameter(Mandatory)][string]$StageDirectory,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [Parameter(Mandatory)][string]$Compiler,
    [Parameter(Mandatory)][ValidatePattern('^\d+\.\d+\.\d+(\.\d+)?$')][string]$ReleaseVersion,
    [Parameter(Mandatory)][string]$ProductDisplayVersion,
    [switch]$SyncReleaseBinaries,
    [switch]$PruneStaleTaps,
    [string]$InfoBeforeFile
)
$ErrorActionPreference='Stop'
$root=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$stage=[IO.Path]::GetFullPath($StageDirectory)
$out=[IO.Path]::GetFullPath($OutputDirectory)
. (Join-Path $root 'tools/dev/owned-build-path.ps1')
if(-not (Test-MagicOwnedBuildPath -SourceRoot $root -Path $stage)){
    throw ('StageDirectory must remain in the real owned artifact area: '+$stage)
}
if(-not (Test-MagicOwnedBuildPath -SourceRoot $root -Path $out)){
    throw ('OutputDirectory must remain in the real owned artifact area: '+$out)
}
if(Test-Path -LiteralPath $out){
    throw ('Use a new output directory: '+$out)
}
if(-not (Test-Path -LiteralPath $stage -PathType Container)){
    throw ('StageDirectory not found: '+$stage)
}
if(-not (Test-Path -LiteralPath $Compiler -PathType Leaf)){
    throw ('Inno Setup compiler not found: '+$Compiler)
}
[void][IO.Directory]::CreateDirectory($out)

# 1. Optionally sync freshly built Release binaries and version tag into stage.
if($SyncReleaseBinaries){
    $binDir=Join-Path $root 'src/MagicCommunity/bin/Release/net10.0-windows'
    foreach($name in @('MagicCommunity.exe','MagicCommunity.dll','MagicCommunity.deps.json','MagicCommunity.pdb')){
        $src=Join-Path $binDir $name
        if(-not (Test-Path -LiteralPath $src -PathType Leaf)){
            throw ('Missing Release build output: '+$src)
        }
        Copy-Item -LiteralPath $src -Destination (Join-Path $stage $name) -Force
    }
    $versionJs='globalThis.MagicCommunityBuildVersion = "'+$ProductDisplayVersion+'"'
    [IO.File]::WriteAllText((Join-Path $stage 'community-version.js'),$versionJs,[Text.UTF8Encoding]::new($false))
}

# 2. Enforce at most one MagicWindowsStartStyleTap-*.dll in stage.
$taps=@(Get-ChildItem -LiteralPath $stage -File -Filter 'MagicWindowsStartStyleTap-*.dll' | Sort-Object LastWriteTimeUtc -Descending)
if($taps.Count -gt 1){
    if(-not $PruneStaleTaps){
        throw ('Multiple MagicWindowsStartStyleTap modules found in stage: '+($taps.Name -join ', '))
    }
    foreach($stale in ($taps | Select-Object -Skip 1)){
        Remove-Item -LiteralPath $stale.FullName -Force
        Write-Host ('Removed stale tap module: '+$stale.Name)
    }
}

# 3. Deterministically rebuild installed-desktop.json from every top-level .exe/.dll.
$installedFiles=[ordered]@{}
Get-ChildItem -LiteralPath $stage -File | Where-Object { $_.Extension -in @('.exe','.dll') } | Sort-Object Name | ForEach-Object {
    $installedFiles[$_.Name]=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
}
$installedManifestJson=@{protocol='Magic.Install/1';files=$installedFiles} | ConvertTo-Json -Depth 5
[IO.File]::WriteAllText((Join-Path $stage 'installed-desktop.json'),$installedManifestJson,[Text.UTF8Encoding]::new($false))

# 4. Sync composition-renderer.json digest if present.
$rendererPath=Join-Path $stage 'composition-renderer.json'
if(Test-Path -LiteralPath $rendererPath -PathType Leaf){
    $renderer=Get-Content -LiteralPath $rendererPath -Raw -Encoding UTF8 | ConvertFrom-Json
    if($renderer.desktopTransition -cne 'black-v1'){
        throw ('Invalid composition-renderer.json desktopTransition: '+$renderer.desktopTransition)
    }
    $compExe=Join-Path $stage 'MagicDesktopComposition.exe'
    if(-not (Test-Path -LiteralPath $compExe -PathType Leaf)){
        throw 'Missing MagicDesktopComposition.exe in stage.'
    }
    $compHash=(Get-FileHash -LiteralPath $compExe -Algorithm SHA256).Hash
    if([string]$renderer.sha256 -ine $compHash){
        $renderer.sha256=$compHash
        [IO.File]::WriteAllText($rendererPath,($renderer | ConvertTo-Json -Depth 5),[Text.UTF8Encoding]::new($false))
        Write-Host ('Updated composition-renderer.json sha256: '+$compHash)
    }
}

# 5. Preflight installer PowerShell sources with Windows PowerShell 5.1.
$windowsPowerShell=Join-Path ([Environment]::GetFolderPath('Windows')) 'System32/WindowsPowerShell/v1.0/powershell.exe'
& $windowsPowerShell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'check-installer-source.ps1') -Report (Join-Path $out 'installer-source-check.json') *> (Join-Path $out 'installer-source-check.log')
if($LASTEXITCODE -ne 0){
    throw ('Windows PowerShell source preflight failed; see '+(Join-Path $out 'installer-source-check.log'))
}

# 6. Build install-files.sha256 and run mandatory cross-manifest integrity gate.
. (Join-Path $PSScriptRoot 'installer-inventory.ps1')
$files=@(Get-ChildItem -LiteralPath $stage -File -Recurse | ForEach-Object {
    @{
        path=$_.FullName.Substring($stage.Length+1).Replace('\','/')
        bytes=$_.Length
        sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    }
})
$installerSources=@(Get-MagicInstallerSources $root | ForEach-Object {
    @{path=$_.path; sha256=$_.sha256.ToLowerInvariant()}
})
$inventory=Write-MagicInstallInventory -Files $files -InstallerSources $installerSources -OutputDirectory $out -StageDirectory $stage
Write-Host ('INVENTORY_COUNT='+$inventory.count+' INVENTORY_HASH='+$inventory.sha256)

# 7. Generate local Inno Setup script in OutputDirectory (keeps repo .iss untouched).
$issPath=Join-Path $root 'tools/distribution/MagicCommunity.iss'
$issText=[IO.File]::ReadAllText($issPath,[Text.UTF8Encoding]::new($false))
$issText=$issText.Replace('SetupArchitecture=x64',('SourceDir='+(Join-Path $root 'tools\distribution')))
$issText=$issText.Replace('compiler:Languages\ChineseSimplified.isl','compiler:Default.isl')
$issText=$issText.Replace('NativeUInt','THandle')
$localIss=Join-Path $out 'MagicCommunity-local.iss'
[IO.File]::WriteAllText($localIss,$issText,[Text.UTF8Encoding]::new($false))

# 8. Compile headless with Inno Setup.
$compileLog=Join-Path $out 'compile.log'
$isccArgs=@('/DMagicReleaseUltra32',('/DInstallFilesHash='+$inventory.sha256),('/DPayload='+$stage),('/DOutput='+$out),('/DReleaseVersion='+$ReleaseVersion),('/DProductDisplayVersion='+$ProductDisplayVersion),'/DInstallerSuffix=')
if($InfoBeforeFile){
    $infoPath=[IO.Path]::GetFullPath($InfoBeforeFile)
    if(-not (Test-Path -LiteralPath $infoPath -PathType Leaf)){
        throw ('InfoBeforeFile not found: '+$infoPath)
    }
    $isccArgs+=('/DInstallerInfoBefore='+$infoPath)
}
$isccArgs+=$localIss
& $Compiler @isccArgs *> $compileLog
if($LASTEXITCODE -ne 0){
    Get-Content -LiteralPath $compileLog -Tail 30 | Out-Host
    throw ('ISCC failed with exit code '+$LASTEXITCODE)
}

$exe=Join-Path $out ('MagicCommunity-Setup-'+$ProductDisplayVersion+'-x64-unsigned.exe')
if(-not (Test-Path -LiteralPath $exe -PathType Leaf)){
    throw ('Expected installer output missing: '+$exe)
}
$info=(Get-Item -LiteralPath $exe).VersionInfo
$actualFileVersion=[version]::new($info.FileMajorPart,$info.FileMinorPart,$info.FileBuildPart,$info.FilePrivatePart)
$expectedFileVersion=[version]$ReleaseVersion
if($actualFileVersion -ne $expectedFileVersion){
    throw ('Installer FileVersion mismatch: expected='+$expectedFileVersion+', actual='+$actualFileVersion)
}
$exeItem=Get-Item -LiteralPath $exe
$exeHash=(Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash
$receipt=[ordered]@{
    allPass=$true
    displayVersion=$ProductDisplayVersion
    releaseVersion=$ReleaseVersion
    entry=$exe
    bytes=$exeItem.Length
    sha256=$exeHash
    inventoryCount=$inventory.count
    inventorySha256=$inventory.sha256
    installedDesktopCount=$installedFiles.Count
    sourceCommit=(& git -C $root rev-parse HEAD).Trim()
    compiler=(Get-Item -LiteralPath $Compiler).VersionInfo.FileVersion
    installed=$false
}
$receipt | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $out 'custom-installer-build.json') -Encoding UTF8
Write-Host ('INSTALLER='+$exe)
Write-Host ('BYTES='+$exeItem.Length)
Write-Host ('SHA256='+$exeHash)
Write-Host ('FILE_VERSION='+$actualFileVersion)
