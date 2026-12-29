param([Parameter(Mandatory)][string]$OutputDirectory,[Parameter(Mandatory)][string]$ManagedDirectory,[Parameter(Mandatory)][string]$NativeDirectory,[Parameter(Mandatory)][string]$ViewerDirectory,[Parameter(Mandatory)][string]$DotnetRuntime,[string]$PowerShellRuntime=$PSHOME)
$ErrorActionPreference='Stop'
$taskTree=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..'));$taskSource=Join-Path $taskTree 'integrations\interconnect-topdrop'
$taskOutput=[IO.Path]::GetFullPath($OutputDirectory)
if(!$taskOutput.StartsWith((Join-Path $taskTree 'artifacts')+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Package output must be in this worktree artifacts'}
if(Test-Path -LiteralPath (Join-Path $taskOutput 'receiver')){throw 'Use a fresh package output'}
foreach($name in @('app','receiver','runtime','APK','licenses')){[IO.Directory]::CreateDirectory((Join-Path $taskOutput $name))|Out-Null}
Copy-Item -Path (Join-Path $ManagedDirectory '*') -Destination (Join-Path $taskOutput 'app') -Recurse
Copy-Item -LiteralPath (Join-Path $NativeDirectory 'MagicDesktopComposition.exe'),(Join-Path $NativeDirectory 'composition-renderer.json') -Destination (Join-Path $taskOutput 'app')
[IO.File]::WriteAllText((Join-Path $taskOutput 'app\interconnect-test-only.json'),'{"scope":"interconnect-only","version":"v0.7.9r4"}')
Get-ChildItem -LiteralPath (Join-Path $taskSource 'receiver') -File | Where-Object {$_.Extension -in @('.mjs','.ps1') -and $_.Name -notlike '*.test.mjs' -and $_.Name -notlike '*.tests.ps1' -and $_.Name -ne 'build-android.ps1'} | Copy-Item -Destination (Join-Path $taskOutput 'receiver')
foreach($name in @('panel','vendor')){Copy-Item -LiteralPath (Join-Path $taskSource ('receiver\'+$name)) -Destination (Join-Path $taskOutput ('receiver\'+$name)) -Recurse}
Copy-Item -LiteralPath $ViewerDirectory -Destination (Join-Path $taskOutput 'receiver\viewer-runtime') -Recurse
Copy-Item -LiteralPath (Join-Path $taskSource 'receiver\viewer\WEBVIEW2-LICENSE.txt') -Destination (Join-Path $taskOutput 'receiver\viewer-runtime\WEBVIEW2-LICENSE.txt')
Copy-Item -LiteralPath $DotnetRuntime -Destination (Join-Path $taskOutput 'runtime\dotnet') -Recurse
Copy-Item -LiteralPath $PowerShellRuntime -Destination (Join-Path $taskOutput 'runtime\pwsh') -Recurse
$taskNode=(Get-Command node.exe).Source;Copy-Item -LiteralPath $taskNode -Destination (Join-Path $taskOutput 'runtime\node.exe')
$taskNodeLicense=Join-Path (Split-Path $taskNode) 'LICENSE'
if(Test-Path -LiteralPath $taskNodeLicense){Copy-Item -LiteralPath $taskNodeLicense -Destination (Join-Path $taskOutput 'licenses\NODE-LICENSES.txt')}
else{$taskNodeVersion=(& $taskNode --version).Trim();Invoke-WebRequest -Uri ('https://raw.githubusercontent.com/nodejs/node/'+$taskNodeVersion+'/LICENSE') -OutFile (Join-Path $taskOutput 'licenses\NODE-LICENSES.txt')}
Copy-Item -LiteralPath (Join-Path $taskSource 'receiver\vendor\QRCODE-GENERATOR-LICENSE.txt'),(Join-Path $taskSource 'phone\deps\LUCIDE-LICENSE.txt') -Destination (Join-Path $taskOutput 'licenses')
Copy-Item -LiteralPath (Join-Path $taskSource 'phone\dist\hulian-topdrop-test.apk') -Destination (Join-Path $taskOutput 'APK\互联-v0.7.9r4-test.apk')
[IO.Directory]::CreateDirectory((Join-Path $taskOutput 'receiver\dist'))|Out-Null
Copy-Item -LiteralPath (Join-Path $taskOutput 'APK\互联-v0.7.9r4-test.apk') -Destination (Join-Path $taskOutput 'receiver\dist\hulian-topdrop-test.apk')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Start-Test.ps1') -Destination (Join-Path $taskOutput '开启互联.ps1')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Stop-Test.ps1') -Destination (Join-Path $taskOutput '停止独立测试.ps1')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Start-Test.ps1') -Destination (Join-Path $taskOutput 'Start-Interconnect.ps1')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Stop-Test.ps1') -Destination (Join-Path $taskOutput 'Stop-Interconnect.ps1')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Resolve-Package.ps1') -Destination (Join-Path $taskOutput 'Resolve-Package.ps1')
Copy-Item -LiteralPath (Join-Path $taskSource 'README.md') -Destination (Join-Path $taskOutput '源码与验收说明.md')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'ACCEPTANCE.txt') -Destination (Join-Path $taskOutput '验收说明.txt')
$taskStart='@echo off'+"`r`n"+'"%~dp0runtime\pwsh\pwsh.exe" -NoLogo -NoProfile -File "%~dp0Start-Interconnect.ps1"'+"`r`n"+'if errorlevel 1 pause'+"`r`n"
$taskStop='@echo off'+"`r`n"+'"%~dp0runtime\pwsh\pwsh.exe" -NoLogo -NoProfile -File "%~dp0Stop-Interconnect.ps1"'+"`r`n"+'if errorlevel 1 pause'+"`r`n"
[IO.File]::WriteAllText((Join-Path $taskOutput '开启互联.cmd'),$taskStart,[Text.UTF8Encoding]::new($false))
[IO.File]::WriteAllText((Join-Path $taskOutput '停止独立测试.cmd'),$taskStop,[Text.UTF8Encoding]::new($false))
$taskFiles=@(Get-ChildItem -LiteralPath $taskOutput -Recurse -File|ForEach-Object{@{path=$_.FullName.Substring($taskOutput.Length+1);bytes=$_.Length;sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash}})
$taskProductVersion=(Get-Item -LiteralPath (Join-Path $taskOutput 'app\MagicCommunity.dll')).VersionInfo.ProductVersion
@{version='v0.7.9r4';packagingCommit=(& git -C $taskTree rev-parse HEAD).Trim();compiledSourceCommit=$taskProductVersion.Split('+',2)[1];base='350c85dd5c2344da967a3142afdb133d0b145480';uiHandoff='8b064cb395a0555d8ba097be1f6f8ca0bc6fdb9f';scope='Independent receiver and top-edge settings/layer; no installer or formal desktop takeover';files=$taskFiles}|ConvertTo-Json -Depth 8|Set-Content -LiteralPath (Join-Path $taskOutput 'build-receipt.json') -Encoding UTF8
Write-Output $taskOutput
