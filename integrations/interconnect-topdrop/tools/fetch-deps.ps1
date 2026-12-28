$ErrorActionPreference='Stop'
$taskRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$expected='71de5d89341b5fcf5dd89da7f44e84d825d0e084cdf3ec77c9abe26b0f0ceb13'
$taskDownload=Join-Path $taskRoot 'phone\deps\zxing-core-3.5.4.jar'
[IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($taskDownload))|Out-Null
if(![IO.File]::Exists($taskDownload)){
    Invoke-WebRequest -Uri 'https://repo.maven.apache.org/maven2/com/google/zxing/core/3.5.4/core-3.5.4.jar' -OutFile $taskDownload
}
if((Get-FileHash -LiteralPath $taskDownload -Algorithm SHA256).Hash.ToLowerInvariant() -ne $expected){throw 'ZXing checksum mismatch. Do not use this dependency.'}
$taskReceiverDeps=Join-Path $taskRoot 'receiver\deps'
[IO.Directory]::CreateDirectory($taskReceiverDeps)|Out-Null
Copy-Item -LiteralPath $taskDownload -Destination (Join-Path $taskReceiverDeps 'zxing-core-3.5.4.jar')
Write-Output 'Locked ZXing 3.5.4 dependency verified; no SDK installation or build.'
