param(
    [Parameter(Mandatory)][string]$Executable,
    [Parameter(Mandatory)][string]$SessionDirectory
)
$ErrorActionPreference='Stop'
# Launch an explicitly supplied isolated build. Never infer the formal installed
# executable, build, load a desktop profile, stop another receiver or alter startup.
$taskExecutable=(Resolve-Path -LiteralPath $Executable).Path
$taskSession=(Resolve-Path -LiteralPath $SessionDirectory).Path
if(![IO.File]::Exists((Join-Path $taskSession 'topdrop-native.json'))){throw 'The matching isolated receiver must be running first.'}
if([IO.Path]::GetFileName($taskExecutable) -ne 'MagicCommunity.exe'){throw 'Select the isolated MagicCommunity.exe explicitly.'}
$taskTree=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..'))
$taskArtifacts=[IO.Path]::GetFullPath((Join-Path $taskTree 'artifacts'))+[IO.Path]::DirectorySeparatorChar
if(!$taskExecutable.StartsWith($taskArtifacts,[StringComparison]::OrdinalIgnoreCase)){throw 'Only an explicit artifact inside this worktree may run. Do not select the installed/formal desktop executable.'}
$taskAssembly=Join-Path ([IO.Path]::GetDirectoryName($taskExecutable)) 'MagicCommunity.dll'
if(![IO.File]::Exists($taskAssembly) -or ![Text.Encoding]::UTF8.GetString([IO.File]::ReadAllBytes($taskAssembly)).Contains('InterconnectTopDrop')){throw 'This artifact does not contain the top-drop-only entry. Build later, after build authorization.'}
$taskProcess=Start-Process -FilePath $taskExecutable -ArgumentList @('--interconnect-topdrop-trial','--interconnect-topdrop-session',('"'+$taskSession+'"')) -WindowStyle Hidden -PassThru
[pscustomobject]@{pid=$taskProcess.Id;scope='Top-edge trial surface only; no Community desktop takeover';session=$taskSession}
