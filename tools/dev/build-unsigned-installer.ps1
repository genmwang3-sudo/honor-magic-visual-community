param([Parameter(Mandatory)][string]$BundleDirectory,[Parameter(Mandatory)][string]$Compiler,[Parameter(Mandatory)][string]$OutputDirectory,[ValidatePattern('^r[1-9][0-9]*$')][string]$InstallerRevision,[string]$ProductDisplayVersion,[string]$ExplorerSignedDirectory,[string]$ExplorerInputSha256)
$ErrorActionPreference='Stop'
$root=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
. (Join-Path $PSScriptRoot 'installer-size-budget.ps1')
$bundle=[IO.Path]::GetFullPath($BundleDirectory);$out=[IO.Path]::GetFullPath($OutputDirectory)
. (Join-Path $root 'tools/dev/owned-build-path.ps1')
foreach($path in @($bundle,$out)){if(-not(Test-MagicOwnedBuildPath -SourceRoot $root -Path $path)){throw 'Build paths must remain in the real owned artifact area.'}}
if(Test-Path -LiteralPath $out){throw 'Use a new output directory.'}
$manifestPath=Join-Path $bundle 'setup-bundle.json'
$manifest=Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8|ConvertFrom-Json
if($manifest.installKind -cne 'win32' -or $manifest.signingMode -cne 'unsigned' -or $manifest.signed -or $manifest.packageFamily -cne 'MagicCommunity.Unpackaged'){throw 'Expected an unpackaged unsigned distribution.'}
$stage=Join-Path $bundle 'payload'
if(Test-Path -LiteralPath (Join-Path $stage 'AppxManifest.xml')){throw 'An MSIX manifest is not an unsigned EXE distribution.'}
$release=[version]$manifest.version
$version=if($release.Revision -gt 0){$release.ToString(4)}else{$release.ToString(3)}
if (!$ProductDisplayVersion) { $ProductDisplayVersion = $version }
if ($ProductDisplayVersion -cne $version) {
    if ($ProductDisplayVersion -cnotmatch '^([0-9]+\.[0-9]+\.[0-9]+)-r([1-9][0-9]*)$' -or ($Matches[1]+'.'+$Matches[2]) -cne $version) {
        throw 'Product display revision differs from the numeric package version.'
    }
}
& (Join-Path $root 'tools/review/check-unpackaged-bundle.ps1') -BundleDirectory $bundle -OutputDirectory (Join-Path $out 'payload-check') | Out-Null
[void][IO.Directory]::CreateDirectory($out)
$windowsPowerShell=Join-Path ([Environment]::GetFolderPath('Windows')) 'System32/WindowsPowerShell/v1.0/powershell.exe'
& $windowsPowerShell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'check-installer-source.ps1') -Report (Join-Path $out 'installer-source-check.json') *> (Join-Path $out 'installer-source-check.log')
if($LASTEXITCODE -ne 0){throw ('Windows PowerShell source preflight failed; see '+(Join-Path $out 'installer-source-check.log'))}
# Packaging must exercise upgrade from a still-running *previous* receiver.
# A working new receiver alone does not cover r6's offline shutdown failure.
$receiverCheck=$null
if(Test-Path -LiteralPath (Join-Path $stage 'companions/interconnect')){
    $node=Join-Path $stage 'companions/interconnect/runtime/node.exe'
    $exitCheck=Join-Path $out 'receiver-exit-check'
    & $windowsPowerShell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $root 'tools/review/check-installer-interconnect-exit.ps1') -OutputDirectory $exitCheck -NodePath $node *> (Join-Path $out 'receiver-exit-check.log')
    if($LASTEXITCODE -ne 0){throw ('Installer receiver exit check failed. See '+(Join-Path $out 'receiver-exit-check.log'))}
    $receiverCheck=Get-Content -LiteralPath (Join-Path $exitCheck 'report.json') -Raw -Encoding UTF8|ConvertFrom-Json
    if(!$receiverCheck.allPass -or !$receiverCheck.offlineRecovery -or $receiverCheck.coreSha256 -cne (Get-FileHash -LiteralPath (Join-Path $root 'tools/distribution/Win32Install.Core.ps1')).Hash){throw 'Installer offline receiver exit evidence is missing or stale.'}
}
# Reuse the validated bundle hashes for directory builds. Never take the
# reference from the user's installation or a subsequent rescan of that tree.
. (Join-Path $PSScriptRoot 'installer-inventory.ps1')
$files=if($manifest.payloadFormat -ceq 'directory'){$manifest.payloadFiles}else{
    Get-ChildItem -LiteralPath $stage -File -Recurse|ForEach-Object {@{path=$_.FullName.Substring($stage.Length+1).Replace('\','/');bytes=$_.Length;sha256=(Get-FileHash -LiteralPath $_.FullName).Hash}}
}
$installerSources=@(Get-MagicInstallerSources $root)
$inventory=Write-MagicInstallInventory -Files $files -InstallerSources $installerSources -OutputDirectory $out -StageDirectory $stage
# This add-on is intentionally separate from the required desktop inventory.
# Reject unreviewed input even if a caller pre-populated the base payload.
if(Test-Path -LiteralPath (Join-Path $stage 'MagicExplorer')){throw 'Explorer is a reserved versioned add-on path'}
$explorerFlags=@()
if($ExplorerSignedDirectory -or $ExplorerInputSha256){
    . "$PSScriptRoot/../distribution/Win32Install.Explorer.ps1"
    . "$PSScriptRoot/../system-runtime/native-package-family.ps1"
    . "$PSScriptRoot/explorer-manifest.ps1"
    . "$PSScriptRoot/installer-explorer.ps1"
    $extension=New-MagicExplorerInput $root $ExplorerSignedDirectory $ExplorerInputSha256 $out
    $explorerFlags=@('/DMagicExplorerVersion='+$extension.Version;'/DMagicExplorerInventory='+$extension.InventoryHash;'/DMagicExplorerPolicy='+$extension.PolicyHash)
}
$signature=Get-AuthenticodeSignature -LiteralPath $Compiler
if($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch 'Pyrsys'){throw 'Inno Setup compiler signature is not trusted.'}
$suffix=if($InstallerRevision){'-'+$InstallerRevision}else{''}
# Fixed new-candidate profile. Inno ultra uses a 32768 KiB dictionary by default.
$compressionArgument='/DMagicReleaseUltra32'
& $Compiler $compressionArgument @explorerFlags ('/DInstallFilesHash='+$inventory.sha256) ('/DPayload='+$stage) ('/DOutput='+$out) ('/DReleaseVersion='+$version) ('/DProductDisplayVersion='+$ProductDisplayVersion) ('/DInstallerSuffix='+$suffix) (Join-Path $root 'tools/distribution/MagicCommunity.iss') *> (Join-Path $out 'compile.log')
if($LASTEXITCODE -ne 0){Get-Content -LiteralPath (Join-Path $out 'compile.log') -Tail 20|Out-Host;throw 'Unsigned installer compile failed.'}
$exe=Join-Path $out ('MagicCommunity-Setup-'+$ProductDisplayVersion+'-x64-unsigned'+$suffix+'.exe')
$sizeBudget=Assert-MagicInstallerByteBudget -InstallerPath $exe -ReportPath (Join-Path $out 'installer-size-check.json') -ReleaseVersion $version
if((Get-AuthenticodeSignature -LiteralPath $exe).Status -ne 'NotSigned'){throw 'The installer must not depend on a local signing identity.'}
$info=(Get-Item -LiteralPath $exe).VersionInfo
$fileVersion=[version]::new($info.FileMajorPart,$info.FileMinorPart,$info.FileBuildPart,$info.FilePrivatePart)
if($fileVersion -ne $release){throw 'Installer file version differs from the bundle.'}
$report=[ordered]@{allPass=$sizeBudget.allPass;buildSucceeded=$true;sizeReviewRequired=$sizeBudget.reviewRequired;compression=@{method='lzma2/ultra';dictionaryKiB=32768;dictionaryBasis='Inno ultra default';solid=$true;isppArgument=$compressionArgument;legacyDefault='lzma2/fast'};sizeBudget=$sizeBudget;sizeBudgetPolicySha256=(Get-FileHash -LiteralPath (Join-Path $PSScriptRoot 'installer-size-budget.ps1')).Hash;version=$version;displayVersion=$ProductDisplayVersion;installerRevision=$InstallerRevision;sourceCommit=(& git -C $root rev-parse HEAD).Trim();payloadSourceCommit=$manifest.sourceCommit;installKind='win32';signingMode='unsigned';certificateStoreModified=$false;msixRequired=$false;entry=$exe;sha256=$sizeBudget.sha256;bytes=$sizeBudget.bytes;compilerSha256=(Get-FileHash -LiteralPath $Compiler).Hash;compilerVersion=(Get-Item -LiteralPath $Compiler).VersionInfo.FileVersion;payloadSha256=$manifest.sha256;files=$files;installerSources=$installerSources;installedFilesCheck=$inventory;receiverExitCheck=$receiverCheck;installed=$false;desktopActivated=$false}
if($manifest.payloadFormat -ceq 'directory'){$report.payloadManifestSha256=(Get-FileHash -LiteralPath $manifestPath).Hash}
if($explorerFlags.Count){$report.explorer=$extension}
$report|ConvertTo-Json -Depth 6|Set-Content -LiteralPath (Join-Path $out 'installer-build.json') -Encoding UTF8
[pscustomobject]$report|Select-Object version,sourceCommit,entry,sha256,bytes,installKind,signingMode,installed|ConvertTo-Json
