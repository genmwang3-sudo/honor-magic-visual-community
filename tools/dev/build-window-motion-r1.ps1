param([string]$OutputDirectory)
$ErrorActionPreference='Stop'
$root=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
if(-not $OutputDirectory){$OutputDirectory=Join-Path $root ('artifacts/window-motion-r1-component/'+(Get-Date -Format yyyyMMdd-HHmmss))}
$out=[IO.Path]::GetFullPath($OutputDirectory)
. (Join-Path $root 'tools/dev/owned-build-path.ps1')
if(-not(Test-MagicOwnedBuildPath -SourceRoot $root -Path $out)){throw 'Use a real owned artifact directory.'}
[void][IO.Directory]::CreateDirectory($out)
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs=(& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath).Trim()
$msvc=(Get-ChildItem -LiteralPath (Join-Path $vs 'VC/Tools/MSVC') -Directory | Sort-Object Name -Descending | Select-Object -First 1).FullName
$sdk=Join-Path ${env:ProgramFiles(x86)} 'Windows Kits/10'
$version=(Get-ChildItem -LiteralPath (Join-Path $sdk 'Include') -Directory | Sort-Object Name -Descending | Select-Object -First 1).Name
$saveInclude=$env:INCLUDE;$saveLib=$env:LIB;$savePath=$env:PATH
try{
 $env:PATH=(Join-Path $sdk "bin/$version/x64")+';'+(Join-Path $msvc 'bin/Hostx64/x64')+';'+$savePath
 $env:INCLUDE=(Join-Path $msvc 'include')+';'+((@('ucrt','shared','um') | ForEach-Object {Join-Path $sdk "Include/$version/$_"}) -join ';')
 $env:LIB=(Join-Path $msvc 'lib/x64')+';'+(Join-Path $sdk "Lib/$version/ucrt/x64")+';'+(Join-Path $sdk "Lib/$version/um/x64")
 $compiler=Join-Path $msvc 'bin/Hostx64/x64/cl.exe'
 $base=@('/nologo','/std:c++20','/EHsc','/O2','/MD','/W4','/utf-8','/permissive-','/DUNICODE','/D_UNICODE')
 foreach($unit in @(@{source='hook.cpp';name='MagicWindowMotionR1.dll';dll=$true},@{source='owned-target.cpp';name='MagicMotionR1Target.exe';dll=$false})){
  [string[]]$mode=@();if($unit.dll){$mode+='/LD'}
  $compileArguments=$base+$mode+@((Join-Path $root ('src/window-motion-r1/'+$unit.source)),('/Fo'+(Join-Path $out ($unit.source+'.obj'))),('/Fe'+(Join-Path $out $unit.name)),'/link','user32.lib','gdi32.lib','dwmapi.lib')
  if(-not $unit.dll){$compileArguments+=@('/SUBSYSTEM:WINDOWS','/MANIFEST:EMBED',('/MANIFESTINPUT:'+(Join-Path $root 'src/MagicCommunity/app.manifest')))}
  $log=& $compiler @compileArguments 2>&1;$code=$LASTEXITCODE;$log | Out-File -LiteralPath (Join-Path $out ($unit.name+'.build.log')) -Encoding UTF8
  if($code -ne 0){$log | Select-Object -Last 30 | Out-Host;throw ('r1 component failed: '+$unit.name)}
 }
 $inputs=@('src/window-motion-r1/protocol.h','src/window-motion-r1/hook.cpp','src/window-motion-r1/owned-target.cpp','tools/dev/build-window-motion-r1.ps1','src/MagicCommunity/app.manifest')
 $receipt=@{schemaVersion=1;protocol='Magic.WindowMotion.R1/1';root=$root;commit=(& git -C $root rev-parse HEAD).Trim();defaultEnabled=$false;fixturePolicyOverrideCompiled=$false;thirdPartyEnabled=$false;administratorEnabled=$false;supportedOperations=@('minimize');earlyRestore='fixture-only';output=$out;sourceFiles=@($inputs | ForEach-Object {@{path=$_;sha256=(Get-FileHash -LiteralPath (Join-Path $root $_) -Algorithm SHA256).Hash}});files=@('MagicWindowMotionR1.dll','MagicMotionR1Target.exe' | ForEach-Object {$f=Get-Item -LiteralPath (Join-Path $out $_);@{name=$_;bytes=$f.Length;sha256=(Get-FileHash -LiteralPath $f.FullName -Algorithm SHA256).Hash}});scope='Own opt-in target only. Build does not launch/load/package/install. Rebuilt renderer must be supplied separately.'}
 $receipt | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $out 'window-motion-r1.json') -Encoding UTF8
 $receipt | ConvertTo-Json -Depth 6
}finally{$env:INCLUDE=$saveInclude;$env:LIB=$saveLib;$env:PATH=$savePath}
