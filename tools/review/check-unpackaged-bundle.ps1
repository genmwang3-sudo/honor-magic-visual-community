param([Parameter(Mandatory)][string]$BundleDirectory,[Parameter(Mandatory)][string]$OutputDirectory)
$ErrorActionPreference='Stop'
$root=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'));$out=[IO.Path]::GetFullPath($OutputDirectory)
. (Join-Path $root 'tools/dev/owned-build-path.ps1')
if(-not(Test-MagicOwnedBuildPath -SourceRoot $root -Path $out)){throw 'Evidence must stay in its real owned artifact area.'}
[void][IO.Directory]::CreateDirectory($out)
$manifestPath=Join-Path $BundleDirectory 'setup-bundle.json'
$bundle=Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8|ConvertFrom-Json
$stage=[IO.Path]::GetFullPath((Join-Path $BundleDirectory 'payload'))
. (Join-Path $root 'integrations/interconnect-topdrop/tools/ManagedPayload.ps1')
Assert-MagicManagedPayload $stage $root (Join-Path $BundleDirectory 'interconnect-host-build.json')
$checks=[Collections.Generic.List[object]]::new()
function Check($Name,$Pass){$checks.Add([ordered]@{name=$Name;pass=[bool]$Pass});if(-not $Pass){throw $Name}}
Check 'Unsigned Win32 contract, no MSIX identity' ($bundle.installKind -ceq 'win32' -and $bundle.signingMode -ceq 'unsigned' -and -not $bundle.signed -and $bundle.packageFamily -ceq 'MagicCommunity.Unpackaged')
$parts=@{}
function Add-Part([string]$Path,[string]$Digest,[long]$Bytes){
    if(-not $Path -or $parts.ContainsKey($Path) -or $Path -match '(^/|(^|/)\.\.(/|$)|:|^(data|logs|runtime|feedback|cache|evidence|\.git)/|\.(pfx|p12|key|cer)$|^AppxManifest\.xml$)'){
        throw ('Unexpected payload path: '+$Path)
    }
    $parts[$Path]=[pscustomobject]@{sha256=$Digest;bytes=$Bytes}
}
$directoryOnly=$bundle.payloadFormat -ceq 'directory'
if($directoryOnly){
    foreach($entry in $bundle.payloadFiles){Add-Part $entry.path $entry.sha256 $entry.bytes}
}else{
    $package=Join-Path $BundleDirectory $bundle.packageFile
    Check 'Archive digest' ((Get-FileHash -LiteralPath $package).Hash -ceq $bundle.sha256)
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip=[IO.Compression.ZipFile]::OpenRead($package)
    try{
        foreach($entry in $zip.Entries){
            if(-not $entry.Name){continue}
            $stream=$entry.Open();$hash=[Security.Cryptography.SHA256]::Create()
            try{$digest=[BitConverter]::ToString($hash.ComputeHash($stream)).Replace('-','')}finally{$stream.Dispose();$hash.Dispose()}
            Add-Part ($entry.FullName.Replace('\','/')) $digest $entry.Length
        }
    }finally{$zip.Dispose()}
}
$stagedFiles=@(Get-ChildItem -LiteralPath $stage -File -Recurse)
Check 'Staging file count matches inventory' ($stagedFiles.Count -eq $parts.Count)
$total=0L
foreach($file in $stagedFiles){
    $path=$file.FullName.Substring($stage.Length+1).Replace('\','/')
    $part=$parts[$path]
    if(-not $part -or $part.bytes -ne $file.Length -or $part.sha256 -cne (Get-FileHash -LiteralPath $file.FullName).Hash){
        throw ('Payload inventory/staging mismatch: '+$path)
    }
    $total+=$file.Length
}
Check 'All staged file digests match' $true
function Json($name){Get-Content -LiteralPath (Join-Path $stage $name) -Raw -Encoding UTF8|ConvertFrom-Json}
foreach($name in @('MagicCommunity.exe','MagicCommunity.dll','MagicNativeEntry.exe','MagicDesktopComposition.exe','MagicDesktopGuard.exe','MagicSystemNative.exe','MagicWindowAction.exe','MagicTaskbarGuard.exe','MagicTrayCapture.dll','MagicNotificationPermission.exe','MagicEarlyStartupService.exe','composition-renderer.json','Assets/MagicCommunity.ico','desktop-widget/card-catalog.json','fonts/HONORSansCN-Regular.ttf','fonts/HONORSansCN-Medium.ttf','fonts/HONORSansCN-Light.ttf','dotnet/dotnet.exe','dotnet/shared/Microsoft.NETCore.App/10.0.13/System.Private.CoreLib.dll','dotnet/shared/Microsoft.WindowsDesktop.App/10.0.13/PresentationFramework.dll','msvcp140.dll','msvcp140_atomic_wait.dll','vcruntime140.dll','vcruntime140_1.dll','THIRD-PARTY-NOTICES.md')){Check ('Required payload: '+$name) ($parts.ContainsKey($name) -and $parts[$name].bytes -gt 0)}
$launch=Json 'native-launch.json';Check 'No developer path in launch configuration' ($launch.schemaVersion -eq 2 -and $launch.dataRootMode -ceq 'per-user' -and -not $launch.root)
$installed=Json 'installed-desktop.json';Check 'Installed manifest protocol' ($installed.protocol -ceq 'Magic.Install/1')
foreach($name in $parts.Keys | Where-Object {$_ -match '^[^/]+\.(exe|dll)$'}){
    Check ('Desktop binary listed: '+$name) ($installed.files.$name -ceq $parts[$name].sha256)
}
foreach($file in $installed.files.PSObject.Properties){Check ('Runtime digest: '+$file.Name) ($parts[$file.Name].sha256 -ceq $file.Value)}
$renderer=Json 'composition-renderer.json'
Check 'Media-free desktop transition renderer matches payload' ($renderer.desktopTransition -ceq 'black-v1' -and $renderer.sha256 -ceq $parts['MagicDesktopComposition.exe'].sha256)
Check 'No legacy entrance assets in payload' (@($parts.Keys|Where-Object {$_.StartsWith('transitions/',[StringComparison]::OrdinalIgnoreCase)}).Count -eq 0)
$icons=Json 'honor-icons/manifest.json';$verified=0
foreach($file in $icons.files){$key='honor-icons/'+$file.path;if($parts.ContainsKey($key)){if($parts[$key].sha256 -ine $file.sha256){throw ('Icon differs: '+$key)};$verified++}}
$catalog=Json 'honor-icons/catalog.json'
foreach($app in $catalog.apps){foreach($path in @($app.white,$app.translucent)){if($path -and -not $parts.ContainsKey('honor-icons/'+$path)){throw ('Missing icon reference: '+$path)}}}
Check 'Both icon sets resolve with original Unicode names' ($verified -gt 0)
$fonts=Json 'fonts/manifest.json';foreach($file in $fonts.files){Check ('Private font digest: '+$file.name) ($parts['fonts/'+$file.name].sha256 -ieq $file.sha256)}
Check 'No developer backend receipt' (-not $parts.ContainsKey('native-backend-build.json'))
Check 'No withdrawn project LICENSE draft' (-not $parts.ContainsKey('LICENSE'))
$scope=if($directoryOnly){'Unsigned installer staging directory and all payload hashes and resources.'}else{'Actual unsigned payload archive, all staging hashes and resources; no installation, consent or desktop activation.'}
$report=[ordered]@{allPass=$true;checks=$checks;files=$parts.Count;bytes=$total;sha256=$bundle.sha256;sourceCommit=$bundle.sourceCommit;installKind='win32';signed=$false;scope=$scope}
if($directoryOnly){$report.payloadManifestSha256=(Get-FileHash -LiteralPath $manifestPath).Hash}
$report|ConvertTo-Json -Depth 6|Set-Content -LiteralPath (Join-Path $out 'report.json') -Encoding UTF8
[pscustomobject]$report|Select-Object allPass,files,bytes,installKind,scope|ConvertTo-Json
