param(
    [Parameter(Mandatory)][string]$CandidateDirectory,
    [Parameter(Mandatory)][string]$RebuildDirectory,
    [Parameter(Mandatory)][string]$LockedComponent,
    [Parameter(Mandatory)][string]$DeliveryDirectory,
    [Parameter(Mandatory)][string]$OutputDirectory
)
$ErrorActionPreference='Stop'
$repo=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
. (Join-Path $repo 'tools/workspace/Workspace.ps1')
. (Join-Path $PSScriptRoot 'ManagedPayload.ps1')
$ctx=Get-MagicWorkspaceContext $repo
$out=[IO.Path]::GetFullPath($OutputDirectory)
if((Test-Path -LiteralPath $out) -or !(Test-MagicWorkspaceOutput $repo $out)){throw 'Use a fresh directory in the interconnect build area'}
$null=Set-MagicWorkspaceEnvironment $ctx
$module=Join-Path $repo 'integrations/interconnect-topdrop'
$lock=Get-Content -Raw -LiteralPath (Join-Path $module 'stage-a.lock.json')|ConvertFrom-Json
$row=@($lock.files|Where-Object input -CEQ 'android')
if($row.Count -ne 1){throw 'Expected one published Android input'}
$android=$row[0]
$java=Join-Path $ctx.Tools 'jdk/bin/java.exe'
$tools=Join-Path $ctx.Tools 'android-sdk/build-tools/37.0.0'
$aapt=Join-Path $tools 'aapt2.exe'
$component=Join-Path $DeliveryDirectory 'isolated-install/companions/interconnect'
$managed=Join-Path $component 'host'
function Verify-Package([string]$File,[int]$Code) {
    $badging=@(& $aapt dump badging $File)
    if($LASTEXITCODE -or !($badging -like "package: name='$($lock.androidPackage)' versionCode='$Code' *")){throw 'APK package or version code differs'}
    $signed=@(& $java -jar (Join-Path $tools 'lib/apksigner.jar') verify --verbose --print-certs $File)
    $exit=$LASTEXITCODE
    $certs=@($signed|ForEach-Object{if($_ -match 'certificate SHA-256 digest:\s*([a-fA-F0-9]{64})\s*$'){$Matches[1].ToUpperInvariant()}})
    if($exit -or $certs.Count -ne 1 -or $certs[0] -cne $lock.androidSignerSha256 -or
        !($signed -match '^Verified using v2 scheme .*true$') -or !($signed -match '^Verified using v3 scheme .*true$')){throw 'Upgrade signer verification failed'}
    $zip=[IO.Compression.ZipFile]::OpenRead($File)
    try {
        $stream=$zip.GetEntry('classes.dex').Open();$memory=[IO.MemoryStream]::new()
        try {$stream.CopyTo($memory);$dex=$memory.ToArray()}finally{$stream.Dispose();$memory.Dispose()}
    } finally {$zip.Dispose()}
    $strings=[Text.Encoding]::Latin1.GetString($dex)
    foreach($marker in @('pair.bin','magic-calendar-lab-pair-v1','AES/GCM/NoPadding')){
        if(!$strings.Contains($marker)){throw ('Missing existing storage contract: '+$marker)}
    }
    [ordered]@{versionCode=$Code;apkSha256=(Get-FileHash -LiteralPath $File).Hash;signerSha256=$certs[0];
        dexSha256=[Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($dex));hasRestoreReceiver=$strings.Contains('Llab/magiccalendar/ReceiveRestoreReceiver;')}
}
$old=Join-Path $LockedComponent 'receiver/dist/hulian-topdrop-test.apk'
$oldInfo=Verify-Package $old 22
$records=@(foreach($directory in @($CandidateDirectory,$RebuildDirectory)){
    $receipt=Get-Content -LiteralPath (Join-Path $directory 'android-build.json') -Raw|ConvertFrom-Json
    $file=Join-Path $directory $receipt.apk
    if($receipt.sha256 -cne $android.sha256 -or (Get-FileHash -LiteralPath $file).Hash -cne $android.sha256 -or
       $receipt.previousSha256 -cne $oldInfo.apkSha256 -or $receipt.versionName -cne $lock.androidVersionName){throw 'Offline build record mismatch'}
    foreach($inputFile in $receipt.sourceFiles.psobject.Properties){
        if((Get-FileHash -LiteralPath (Join-Path $module ('phone/'+$inputFile.Name))).Hash -cne $inputFile.Value){throw ('Source drift: '+$inputFile.Name)}
    }
    $receipt
})
if($records.Count -ne 2 -or $records[0].sourceCommit -cne $records[1].sourceCommit){throw 'Different build sources'}
$apk=Join-Path $CandidateDirectory $records[0].apk
$newInfo=Verify-Package $apk $lock.androidVersionCode
if($oldInfo.dexSha256 -ceq $newInfo.dexSha256 -or $oldInfo.hasRestoreReceiver -or !$newInfo.hasRestoreReceiver){throw 'Expected newly compiled recovery code'}
$manifest=(& $aapt dump xmltree --file AndroidManifest.xml $apk) -join [Environment]::NewLine
if($LASTEXITCODE -or $manifest -notmatch 'allowBackup\([^)]*\)=false'){throw 'Expected backup policy'}
foreach($entry in @('.TopReceiveService','.ReceiveRestoreReceiver','android.intent.action.BOOT_COMPLETED','android.intent.action.MY_PACKAGE_REPLACED')){
    if(!$manifest.Contains('"'+$entry+'"')){throw ('Missing packaged Android entry: '+$entry)}
}
$oldRejected=$false
try {$null=Get-MagicInterconnectPlan $repo $LockedComponent $managed $old}
catch {if($_.Exception.Message -cne ('Offline input mismatch: '+$android.path)){throw};$oldRejected=$true}
if(!$oldRejected){throw 'Older APK was accepted as the newer component'}
foreach($plan in @( @{component=$LockedComponent;apk=$apk}, @{component=$component;apk=$null} )){
    $rows=@(Get-MagicInterconnectPlan $repo $plan.component $managed $plan.apk|Where-Object path -CEQ $android.path)
    if($rows.Count -ne 1 -or $rows[0].sha256 -cne $newInfo.apkSha256){throw 'Distribution component inputs do not converge'}
}
$downloads=Get-Content -LiteralPath (Join-Path $DeliveryDirectory 'android-download.json') -Raw | ConvertFrom-Json
if(!$downloads.allPass -or $downloads.settingsDownloadSha256 -cne $newInfo.apkSha256 -or $downloads.qrDownloadSha256 -cne $newInfo.apkSha256){throw 'Production download differs from candidate'}
[void][IO.Directory]::CreateDirectory($out)
[ordered]@{allPass=$true;package=$lock.androidPackage;sourceCommit=$records[0].sourceCommit;previous=$oldInfo;current=$newInfo;
    identicalOfflineBuilds=$true;oldApkRejectedByAssembly=$oldRejected;preassembledInputsVerified=$true;settingsAndQrSha256=$newInfo.apkSha256;
    credentialStorageMarkersPreserved=$true;installedOnDevice=$false}|ConvertTo-Json -Depth 6|Set-Content -LiteralPath (Join-Path $out 'receipt.json') -Encoding utf8
Write-Output ('Verified original signer, offline rebuild, rollback APK and production download: '+$newInfo.apkSha256)
