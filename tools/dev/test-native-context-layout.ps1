param([Parameter(Mandatory=$true)][string]$OutputDirectory)
$ErrorActionPreference='Stop'
$root=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$output=[IO.Path]::GetFullPath((Join-Path $root $OutputDirectory))
if(-not $output.StartsWith((Join-Path $root 'artifacts')+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Console checks must remain inside worktree artifacts.'}
[void][IO.Directory]::CreateDirectory($output)
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs=(& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath).Trim()
$msvc=(Get-ChildItem -LiteralPath (Join-Path $vs 'VC/Tools/MSVC') -Directory|Sort-Object Name -Descending|Select-Object -First 1).FullName
$sdk=Join-Path ${env:ProgramFiles(x86)} 'Windows Kits/10'
$version=(Get-ChildItem -LiteralPath (Join-Path $sdk 'Include') -Directory|Where-Object {$_.Name -match '^10\.'}|Sort-Object Name -Descending|Select-Object -First 1).Name
$beforeInclude=$env:INCLUDE;$beforeLib=$env:LIB
try{
    $env:INCLUDE=(Join-Path $msvc 'include')+';'+(Join-Path $sdk "Include/$version/ucrt")
    $env:LIB=(Join-Path $msvc 'lib/x64')+';'+(Join-Path $sdk "Lib/$version/ucrt/x64")+';'+(Join-Path $sdk "Lib/$version/um/x64")
    $program=Join-Path $output 'context-layout-checks.exe'
    & (Join-Path $msvc 'bin/Hostx64/x64/cl.exe') /nologo /std:c++20 /EHsc /O2 /MD /W4 /utf-8 ("/Fo"+(Join-Path $output 'context-layout-checks.obj')) ("/Fe"+$program) (Join-Path $root 'tools/review/native-context-layout-checks.cpp') /link /SUBSYSTEM:CONSOLE
    if($LASTEXITCODE -ne 0){throw 'Context layout console build failed.'}
    & $program (Join-Path $output 'checks.json')
    if($LASTEXITCODE -ne 0){throw 'Context layout checks failed.'}
}finally{$env:INCLUDE=$beforeInclude;$env:LIB=$beforeLib}
