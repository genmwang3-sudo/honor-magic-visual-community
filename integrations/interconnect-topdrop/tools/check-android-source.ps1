param(
    [string]$Sdk=(Join-Path $env:LOCALAPPDATA 'Android\Sdk'),
    [string]$JavaHome=$env:JAVA_HOME
)
$ErrorActionPreference='Stop'
$taskRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$android=Join-Path $taskRoot 'phone\android'
$platform=Join-Path $Sdk 'platforms\android-36\android.jar'
$zxing=Join-Path $taskRoot 'phone\deps\zxing-core-3.5.4.jar'
# Java source-file launch keeps only this diagnostic utility in memory. The
# compiler task analyses the Android sources and deliberately never generates.
& (Join-Path $JavaHome 'bin\java.exe') --source 17 (Join-Path $PSScriptRoot 'CheckAndroidSource.java') $android $platform $zxing
if($LASTEXITCODE -ne 0){throw 'Android source diagnostics failed'}
