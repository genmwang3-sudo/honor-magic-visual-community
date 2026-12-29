$ErrorActionPreference='Stop'
$taskPackage=$PSScriptRoot;$taskPwsh=Join-Path $taskPackage 'runtime\pwsh\pwsh.exe'
if($PSVersionTable.PSVersion.Major -lt 7){& $taskPwsh -NoProfile -File $PSCommandPath;exit $LASTEXITCODE}
. (Join-Path $PSScriptRoot 'Resolve-Package.ps1')
$taskPackage=Resolve-InterconnectPackageRoot $PSScriptRoot
$taskSession=Join-Path $taskPackage '.private\phone';$taskUiPid=Join-Path $taskPackage '.private\topdrop-ui.pid'
if(Test-Path -LiteralPath $taskUiPid){
    $taskId=[int](Get-Content -LiteralPath $taskUiPid);$taskProcess=Get-CimInstance Win32_Process -Filter "ProcessId=$taskId" -ErrorAction SilentlyContinue
    if($taskProcess.CommandLine -and $taskProcess.CommandLine.Contains('--interconnect-topdrop-trial') -and $taskProcess.CommandLine.Contains($taskSession)){
        $taskUi=Get-Process -Id $taskId -ErrorAction SilentlyContinue;if($taskUi){[void]$taskUi.CloseMainWindow()}
    }
}
$taskConfig=Join-Path $taskSession 'topdrop-native.json'
if(Test-Path -LiteralPath $taskConfig){
    $taskControl=Get-Content -LiteralPath $taskConfig -Raw|ConvertFrom-Json
    $taskUri=[uri]$taskControl.url
    if($taskUri.Scheme -ne 'http' -or $taskUri.Host -ne '127.0.0.1'){throw 'Unexpected native control endpoint'}
    $taskSecret=[Text.Encoding]::UTF8.GetString([Security.Cryptography.ProtectedData]::Unprotect([Convert]::FromBase64String($taskControl.protected),[Text.Encoding]::UTF8.GetBytes('MagicCalendarLab-v2-CurrentUser'),[Security.Cryptography.DataProtectionScope]::CurrentUser))
    try{Invoke-RestMethod -Uri ($taskControl.url+'/settings/action') -Method Post -ContentType 'application/json' -Headers @{'X-Interconnect-Native'=$taskSecret} -Body '{"action":"stop"}' -TimeoutSec 3|Out-Null}
    catch{Write-Output 'Receiver is already offline or did not confirm shutdown.'}
}
Write-Output 'Closed only this r4 test; the installed Community desktop was not stopped.'
