param([Parameter(Mandatory=$true)][string]$Prepared,[switch]$Restore)
$ErrorActionPreference='Stop'
$projectRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$directory=[IO.Path]::GetFullPath($Prepared)
if(-not $directory.StartsWith((Join-Path $projectRoot 'evidence\wallpaper\'),[StringComparison]::OrdinalIgnoreCase)){throw 'Wallpaper preparation is outside this project.'}
$manifest=Get-Content -LiteralPath (Join-Path $directory 'manifest.json') -Raw -Encoding UTF8 | ConvertFrom-Json
$package=Get-AppxPackage -Name 'Seelen.SeelenUI'
if(-not $package -or $package.PackageFullName -ne $manifest.package -or $manifest.owner -ne $projectRoot){throw 'Fixed package/project identity changed.'}
$python=(Get-Command python.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
$manager=Join-Path $PSScriptRoot 'review/manage_native_wallpaper.py'
$layoutHash=(Get-FileHash -LiteralPath (Join-Path $projectRoot 'data/layout.json')).Hash
$stopAttempted=$false;$changed=$false
try {
    $stopAttempted=$true
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'stop-desktop.ps1')
    if($LASTEXITCODE -ne 0){throw 'Desktop stop did not complete; settings have not been replaced.'}
    $mode=if($Restore){'restore'}else{'apply'}
    & $python $manager $mode --prepared $directory
    if($LASTEXITCODE -ne 0){throw 'Wallpaper setting replacement failed.'}
    $changed=$true
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'start-desktop.ps1')
    if($LASTEXITCODE -ne 0){throw 'Desktop re-entry failed.'}
    $settings=Get-Content -LiteralPath $manifest.target -Raw -Encoding UTF8 | ConvertFrom-Json
    $expected=[bool]$Restore
    if($settings.byWidget.'@seelen/wallpaper-manager'.enabled -ne $expected){throw 'Wallpaper setting was not retained after startup.'}
    $receipt=[ordered]@{at=[DateTimeOffset]::Now.ToOffset([TimeSpan]::FromHours(8)).ToString('o');restored=[bool]$Restore;wallpaperManagerEnabled=$expected;layoutUnchanged=($layoutHash -eq (Get-FileHash -LiteralPath (Join-Path $projectRoot 'data/layout.json')).Hash);preparedSettingChange='only wallpaper enabled flag';startupNormalization='Seelen may remove duplicate active theme IDs; compare separately';windowsWallpaperWritten=$false;manualAcceptance='pending'}
    $name=if($Restore){'restore-receipt.json'}else{'apply-receipt.json'}
    $receipt | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $directory $name) -Encoding UTF8
    $receipt | ConvertTo-Json
} catch {
    $failure=$_.Exception.Message
    if($changed){
        & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'stop-desktop.ps1')
        if($LASTEXITCODE -eq 0){
            $inverse=if($Restore){'apply'}else{'restore'}
            & $python $manager $inverse --prepared $directory
            if($LASTEXITCODE -ne 0){Write-Warning 'Settings changed concurrently; rollback refused rather than overwrite them.'}
        }else{Write-Warning 'Could not verify stopped GUI for rollback; retained settings and backup.'}
    }
    if($stopAttempted){
        & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'start-desktop.ps1')
        if($LASTEXITCODE -ne 0){Write-Warning 'Fixed entry recovery also failed; inspect startup records.'}
    }
    throw $failure
}
