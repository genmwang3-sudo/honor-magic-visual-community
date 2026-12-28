param([string]$OutputDirectory)
$ErrorActionPreference = "Stop"
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\.."))
if (-not $OutputDirectory) {
    $OutputDirectory = Join-Path $root "artifacts\magic-monitor-plugin\app"
}
$outDir = [IO.Path]::GetFullPath($OutputDirectory)
[void][IO.Directory]::CreateDirectory($outDir)

$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$vs = (& $vswhere -latest -products "*" -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath).Trim()
$msvc = (Get-ChildItem -LiteralPath (Join-Path $vs "VC\Tools\MSVC") -Directory | Sort-Object Name -Descending | Select-Object -First 1).FullName
$sdk = Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10"
$sdkVersion = (Get-ChildItem -LiteralPath (Join-Path $sdk "Include") -Directory | Where-Object { $_.Name -match "^10\." } | Sort-Object Name -Descending | Select-Object -First 1).Name

$savedInclude = $env:INCLUDE
$savedLib = $env:LIB
$savedPath = $env:PATH
try {
    $env:PATH = (Join-Path $sdk "bin\$sdkVersion\x64") + ";" + (Join-Path $msvc "bin\Hostx64\x64") + ";" + $savedPath
    $env:INCLUDE = (Join-Path $msvc "include") + ";" + ((@("ucrt","shared","um","winrt","cppwinrt") | ForEach-Object { Join-Path $sdk "Include\$sdkVersion\$_" }) -join ";")
    $env:LIB = (Join-Path $msvc "lib\x64") + ";" + (Join-Path $sdk "Lib\$sdkVersion\ucrt\x64") + ";" + (Join-Path $sdk "Lib\$sdkVersion\um\x64")

    $src = Join-Path $PSScriptRoot "monitor-plugin.cpp"
    $exe = Join-Path $outDir "MagicMonitorPlugin.exe"
    $obj = Join-Path $outDir "monitor-plugin.obj"
    $log = Join-Path $outDir "build.log"
    $args = @(
        "/nologo", "/std:c++20", "/EHsc", "/O2", "/MT", "/W4", "/utf-8", "/permissive-",
        "/DUNICODE", "/D_UNICODE",
        ("/Fo" + $obj), ("/Fe" + $exe), $src,
        "/link", "/SUBSYSTEM:WINDOWS", "/DYNAMICBASE", "/NXCOMPAT",
        "windowsapp.lib", "pdh.lib", "iphlpapi.lib", "bcrypt.lib",
        "user32.lib", "advapi32.lib", "shell32.lib", "kernel32.lib"
    )
    & (Join-Path $msvc "bin\Hostx64\x64\cl.exe") @args *> $log
    if ($LASTEXITCODE -ne 0) {
        Get-Content -LiteralPath $log -Tail 40 | Out-Host
        throw "MagicMonitorPlugin build failed with exit code $LASTEXITCODE"
    }
    Remove-Item -LiteralPath $obj, $log -Force -ErrorAction SilentlyContinue
    Get-Item -LiteralPath $exe | Select-Object FullName, Length, LastWriteTime | Format-List
} finally {
    $env:INCLUDE = $savedInclude
    $env:LIB = $savedLib
    $env:PATH = $savedPath
}
