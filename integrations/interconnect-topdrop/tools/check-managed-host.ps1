param(
    [Parameter(Mandatory)][string]$OutputDirectory,
    [Parameter(Mandatory)][string]$LockedComponent,
    [string]$InterconnectAndroidApk
)
$ErrorActionPreference='Stop'
$repo=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
. (Join-Path $repo 'tools/workspace/Workspace.ps1')
. (Join-Path $PSScriptRoot 'ManagedPayload.ps1')
$context=Get-MagicWorkspaceContext $repo
$null=Set-MagicWorkspaceEnvironment $context
$batch=[IO.Path]::GetFullPath($OutputDirectory)
if((Test-Path -LiteralPath $batch) -or !(Test-MagicWorkspaceOutput -CheckoutRoot $repo -OutputDirectory $batch)){throw 'Use a fresh ordinary directory in this line build area.'}
[void][IO.Directory]::CreateDirectory($batch)
$module=Join-Path $repo 'integrations/interconnect-topdrop'
$tests=Join-Path $module 'tests/managed-host'
$component=Join-Path $batch 'isolated-install/companions/interconnect'
$install=Join-Path $batch 'isolated-install'
$hostOutput=New-MagicManagedHost $repo (Join-Path $batch 'component-build')
$plan=@(Get-MagicInterconnectPlan $repo $LockedComponent $hostOutput $InterconnectAndroidApk)
$hostReceipt=Join-Path $batch 'interconnect-host-build.json'
Write-MagicManagedHostReceipt $plan $hostReceipt
Copy-MagicInterconnectPlan $plan $component
Copy-Item -LiteralPath (Join-Path $module 'stage-a.lock.json') -Destination (Join-Path $install 'interconnect-managed.lock.json')
$runtime=Join-Path $context.Tools 'dotnet'
foreach($relative in @('dotnet.exe','host/fxr/10.0.13','shared/Microsoft.NETCore.App/10.0.13','shared/Microsoft.WindowsDesktop.App/10.0.13')){
    $destination=Join-Path $install ('dotnet/'+$relative)
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination))
    Copy-Item -LiteralPath (Join-Path $runtime $relative) -Destination $destination -Recurse
}
Assert-MagicManagedPayload $install $repo $hostReceipt
$guards=[ordered]@{}
$independentHost=New-MagicManagedHost $repo (Join-Path $batch 'second-component-build')
foreach($row in $plan|Where-Object {$_.path.StartsWith('host/',[StringComparison]::Ordinal)}){
    $reference=Join-Path $independentHost ([IO.Path]::GetFileName($row.path))
    if((Get-FileHash -LiteralPath $reference).Hash -cne $row.sha256){throw 'Offline host inputs did not reproduce in a second output directory'}
}
$guards.independentHostBuildMatches=$true
function Refused([scriptblock]$operation) {try{&$operation;return $false}catch{return $true}}
# These are sentinel directories/files inside our own newly-created fixture.
$legacy=Join-Path $component 'runtime/pwsh'
[void][IO.Directory]::CreateDirectory($legacy)
$guards.privatePowerShellRejected=Refused {Assert-MagicManagedPayload $install $repo $hostReceipt}
[IO.Directory]::Delete($legacy,$false)
$sentinel=Join-Path $component 'receiver/unlisted-code.exe'
[IO.File]::WriteAllText($sentinel,'fixture')
$guards.unlistedFileRejected=Refused {Assert-MagicManagedPayload $install $repo $hostReceipt}
[IO.File]::Delete($sentinel)
$license=Join-Path $component 'licenses/NODE-LICENSES.txt'
$aside=Join-Path $batch 'moved-fixture-license.txt'
[IO.File]::Move($license,$aside)
try{$guards.missingLicenseRejected=Refused {Assert-MagicManagedPayload $install $repo $hostReceipt}}finally{[IO.File]::Move($aside,$license)}
$dll=Join-Path $component 'host/Magic.Interconnect.Host.dll'
$original=[IO.File]::ReadAllBytes($dll)
try{[IO.File]::WriteAllText($dll,'changed fixture');$guards.changedHostRejected=Refused {Assert-MagicManagedPayload $install $repo $hostReceipt}}finally{[IO.File]::WriteAllBytes($dll,$original)}
if($guards.Values -contains $false){throw 'A payload negative control did not detect the defect.'}
Assert-MagicManagedPayload $install $repo $hostReceipt
$dotnet=Join-Path $runtime 'dotnet.exe'
$project=Join-Path $tests 'Checks.csproj'
$obj=(Join-Path $batch 'checks-obj').Replace('\','/')+'/'
$props=@("-p:BaseIntermediateOutputPath=$obj","-p:MSBuildProjectExtensionsPath=$obj",'-p:UseSharedCompilation=false')
& $dotnet restore $project --source (Join-Path $batch 'component-build/empty-feed') --disable-build-servers @props *> (Join-Path $batch 'checks-restore.log')
if($LASTEXITCODE){throw 'Check project failed offline restore'}
& $dotnet build $project --no-restore -c Release --disable-build-servers @props -o (Join-Path $batch 'checks') *> (Join-Path $batch 'checks-build.log')
if($LASTEXITCODE){throw 'Check project failed to compile'}
$isolated=Join-Path $install 'dotnet/dotnet.exe'
& $isolated (Join-Path $batch 'checks/Checks.dll') check (Join-Path $batch 'identity-and-config') *> (Join-Path $batch 'platform.log')
if($LASTEXITCODE){throw 'Identity, NIC or port checks failed'}
# Legacy fixture generator runs only here, outside the managed runtime under test.
$owned=Join-Path $batch 'owned-data/interconnect/phone'
[void][IO.Directory]::CreateDirectory($owned)
. (Join-Path $module 'receiver/receiver-identity.ps1')
$null=Update-InterconnectCertificate -Directory $owned -HostAddress '192.168.42.10'
$node=Join-Path $component 'runtime/node.exe'
$oracle=Join-Path $context.Tools 'pwsh/pwsh.exe'
& $node (Join-Path $tests 'lifecycle.mjs') $batch $LockedComponent $oracle (Join-Path $context.Tools 'jdk/bin/java.exe') (Join-Path $context.Tools 'vendor/zxing-core-3.5.4.jar') *> (Join-Path $batch 'lifecycle.log')
if($LASTEXITCODE){throw ('Receiver lifecycle failed. Inspect '+(Join-Path $batch 'lifecycle.log'))}
$measured=Get-Content -Raw -LiteralPath (Join-Path $batch 'lifecycle.json')|ConvertFrom-Json
if(!$measured.allPass){throw 'Missing successful lifecycle receipt'}
$staged=@($plan|ForEach-Object{[ordered]@{path=$_.path;sha256=$_.sha256;bytes=(Get-Item -LiteralPath (Join-Path $component $_.path)).Length}})
$staged|ConvertTo-Json -Depth 4|Set-Content -Encoding utf8 (Join-Path $batch 'component-inventory.json')
$androidLock=Get-Content -LiteralPath (Join-Path $module 'stage-a.lock.json') -Raw|ConvertFrom-Json
$receipt=[ordered]@{allPass=$true;base='e679b3f25955f7f00b06369abb60787ec5dac76f';managedHostSha256=(Get-FileHash (Join-Path $hostOutput 'Magic.Interconnect.Host.dll')).Hash;assemblyGuards=$guards;componentFiles=$staged.Count;androidVersionCode=$androidLock.androidVersionCode;nodeSha256=(Get-FileHash $node).Hash;apkSha256=(Get-FileHash (Join-Path $component 'receiver/dist/hulian.apk')).Hash;platformTests=$true;receiver=$measured.checks;realAdaptersRead=$false;activatedDesktop=$false;phoneUsed=$false;installed=$false;productBuilt=$false;installerSizeVerified=$false;scope='Owned loopback, real managed host helpers and Node, frozen r5 codec and server, synthetic adapter and port binding. Runtime-only file fixture, no installer.'}
$receipt|ConvertTo-Json -Depth 6|Set-Content -LiteralPath (Join-Path $batch 'receipt.json') -Encoding utf8
[pscustomobject]$receipt|Select-Object allPass,componentFiles,managedHostSha256,installerSizeVerified|ConvertTo-Json
