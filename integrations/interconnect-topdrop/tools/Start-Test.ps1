param([string]$HostAddress,[string]$NodePath,[switch]$OpenPanel)
$ErrorActionPreference='Stop'
$taskPackage=$PSScriptRoot
$taskPwsh=Join-Path $taskPackage 'runtime\pwsh\pwsh.exe'
if($PSVersionTable.PSVersion.Major -lt 7){& $taskPwsh -NoProfile -File $PSCommandPath @PSBoundParameters;exit $LASTEXITCODE}
. (Join-Path $PSScriptRoot 'Resolve-Package.ps1')
$taskPackage=Resolve-InterconnectPackageRoot $PSScriptRoot
$taskSessionRoot=Join-Path $taskPackage '.private';$taskSession=Join-Path $taskSessionRoot 'phone'
[IO.Directory]::CreateDirectory($taskSessionRoot)|Out-Null
$taskReceiver=Join-Path $taskPackage 'receiver';$taskConfig=Join-Path $taskSession 'config.json'
$taskRunning=$false
if(Test-Path -LiteralPath (Join-Path $taskSession 'receiver.pid')){
    $taskReceiverId=[int](Get-Content -LiteralPath (Join-Path $taskSession 'receiver.pid'))
    $taskProcess=Get-CimInstance Win32_Process -Filter "ProcessId=$taskReceiverId" -ErrorAction SilentlyContinue
    $taskRunning=$taskProcess.Name -eq 'node.exe' -and $taskProcess.CommandLine -and $taskProcess.CommandLine.Contains($taskSession)
}
if(!$taskRunning){& (Join-Path $taskReceiver 'start-lab-v2.ps1') -HostAddress $HostAddress -NodePath $NodePath -SessionRoot $taskSessionRoot -SessionName phone}
$taskDotnet=Join-Path $taskPackage 'runtime\dotnet'
$env:DOTNET_ROOT=$taskDotnet;$env:DOTNET_ROOT_X64=$taskDotnet
$taskExecutable=Join-Path $taskPackage 'app\MagicCommunity.exe'
if((Get-Item -LiteralPath (Join-Path $taskPackage 'app\MagicCommunity.dll')).VersionInfo.ProductVersion -notlike '0.7.9-r4*'){throw 'Wrong test application version'}
$taskUiPid=Join-Path $taskSessionRoot 'topdrop-ui.pid'
if(Test-Path -LiteralPath $taskUiPid){
    $taskExisting=Get-CimInstance Win32_Process -Filter ('ProcessId='+[int](Get-Content -LiteralPath $taskUiPid)) -ErrorAction SilentlyContinue
    if($taskExisting.CommandLine -and $taskExisting.CommandLine.Contains('--interconnect-topdrop-trial') -and $taskExisting.CommandLine.Contains($taskSession)){Write-Output 'The r4 top-edge test is already running.';exit 0}
}
$taskUi=Start-Process -FilePath $taskExecutable -ArgumentList @('--interconnect-topdrop-trial','--interconnect-topdrop-session',('"'+$taskSession+'"')) -WorkingDirectory (Join-Path $taskPackage 'app') -WindowStyle Hidden -PassThru
[IO.File]::WriteAllText($taskUiPid,[string]$taskUi.Id)
if($OpenPanel){Start-Process 'http://127.0.0.1:18455/'}
[pscustomobject]@{version='v0.7.9r4';pid=$taskUi.Id;panel='http://127.0.0.1:18455/';session=$taskSession;scope='Temporary settings and top-edge OLE layer only'}|ConvertTo-Json
