param([ValidateSet('ValidateDestination','ChooseDestination','Check','PrepareDestination','Secure','PrepareUser','ScanCommon','SyncUser','SyncCommon','RemoveUserData','RemoveLogonTasks','CheckUninstall','RetireStartTaps','RollbackStartTaps','VerifyEarlyStartup','RemoveEarlyStartup','SyncMemoryService')][string]$Mode='Check',[string]$Version,[string]$ExpectedInstallRoot,[string]$PayloadManifest,[string]$InventoryHash,[switch]$Quiet)
$ErrorActionPreference='Stop'
$chooseDestination=$Mode -eq 'ChooseDestination'
if($chooseDestination){$Mode='ValidateDestination'}
. (Join-Path $PSScriptRoot 'Win32Install.Core.ps1')
function Stop-MagicCustomRuntime([string]$Target,[switch]$CurrentSessionOnly) {
    Initialize-MagicInstallNative
    if(-not $CurrentSessionOnly){
        $svc=Get-Service -Name 'MagicCommunityMemoryService' -ErrorAction SilentlyContinue
        if($svc -and $svc.Status -ne 'Stopped'){
            Stop-Service -Name 'MagicCommunityMemoryService' -Force -ErrorAction SilentlyContinue
            sc.exe stop MagicCommunityMemoryService 2>$null | Out-Null
            $deadline=[Diagnostics.Stopwatch]::StartNew()
            while($deadline.ElapsedMilliseconds -lt 5000){
                $svc=Get-Service -Name 'MagicCommunityMemoryService' -ErrorAction SilentlyContinue
                if(-not $svc -or $svc.Status -eq 'Stopped'){break}
                Start-Sleep -Milliseconds 200
            }
        }
    }
    $currentSession=[Diagnostics.Process]::GetCurrentProcess().SessionId
    foreach($name in @('MagicMonitorPlugin','MagicAiQuotaPlugin')){
        $pluginPath=Join-Path $Target ($name+'.exe')
        foreach($proc in @(Get-Process -Name $name -ErrorAction SilentlyContinue)){
            if($CurrentSessionOnly -and $proc.SessionId -ne $currentSession){continue}
            try{
                $id=[MagicCommunity.Setup.InstallNative]::ReadProcess($proc.Id)
                if($id -and $id.Path -ieq $pluginPath){
                    Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
                    $wait=[Diagnostics.Stopwatch]::StartNew()
                    while($wait.ElapsedMilliseconds -lt 3000 -and (Get-Process -Id $proc.Id -ErrorAction SilentlyContinue)){
                        Start-Sleep -Milliseconds 150
                    }
                }
            }catch{}
        }
    }
}
function Sync-MagicMemoryService([string]$Target) {
    $exe=Join-Path $Target 'MagicMemoryService.exe'
    if(!(Test-Path -LiteralPath $exe)){return}
    if(((Get-Item -LiteralPath $exe).Attributes -band [IO.FileAttributes]::ReparsePoint)){throw '内存服务可执行文件含链接，已停止同步。'}
    $svc=Get-Service -Name 'MagicCommunityMemoryService' -ErrorAction SilentlyContinue
    if($svc){
        if($svc.Status -ne 'Stopped'){
            Stop-Service -Name 'MagicCommunityMemoryService' -Force -ErrorAction SilentlyContinue
            sc.exe stop MagicCommunityMemoryService 2>$null | Out-Null
            $deadline=[Diagnostics.Stopwatch]::StartNew()
            while($deadline.ElapsedMilliseconds -lt 5000){
                $svc=Get-Service -Name 'MagicCommunityMemoryService' -ErrorAction SilentlyContinue
                if(-not $svc -or $svc.Status -eq 'Stopped'){break}
                Start-Sleep -Milliseconds 200
            }
        }
        # PowerShell 5.1 strips the quotes when it passes ('"'+$exe+'"') to sc.exe, so the
        # path under Program Files would be stored unquoted. Hand sc.exe the raw command line.
        $config=[Diagnostics.ProcessStartInfo]::new((Join-Path ([Environment]::GetFolderPath('System')) 'sc.exe'))
        $config.Arguments='config MagicCommunityMemoryService binPath= "\"'+$exe+'\"" start= auto'
        $config.UseShellExecute=$false;$config.CreateNoWindow=$true
        $process=[Diagnostics.Process]::Start($config)
        if(-not $process.WaitForExit(15000)){throw '内存服务启动路径更新超时。'}
        if($process.ExitCode -ne 0){throw ('内存服务启动路径更新失败（sc.exe 退出码 '+$process.ExitCode+'）。')}
    }else{
        New-Service -Name 'MagicCommunityMemoryService' -BinaryPathName ('"'+$exe+'"') -DisplayName 'Magic Community Memory Service' -StartupType Automatic | Out-Null
    }
    Start-Service -Name 'MagicCommunityMemoryService'
    $deadline=[Diagnostics.Stopwatch]::StartNew()
    while($deadline.ElapsedMilliseconds -lt 5000){
        $svc=Get-Service -Name 'MagicCommunityMemoryService' -ErrorAction SilentlyContinue
        if($svc -and $svc.Status -eq 'Running'){return}
        Start-Sleep -Milliseconds 200
    }
    throw '内存服务未能启动。'
}
try {
    Assert-MagicInstallTarget $ExpectedInstallRoot
    $target=Get-MagicWin32Root
    if($Mode -in @('CheckUninstall','RetireStartTaps','RollbackStartTaps')){
        $null=@(Assert-MagicInstallAncestors $target)
        $null=Assert-MagicExistingInstall $target $Version
        # Recovery restores names without replacing/deleting images. Do not
        # let a newly observed ordinary file lock prevent this rollback.
        if($Mode -eq 'RollbackStartTaps'){Undo-MagicStartTapRetirement $target;exit 0}
        Assert-MagicInstalledStopped
        . (Join-Path $PSScriptRoot 'Win32Install.EarlyStartup.ps1')
        Invoke-MagicEarlyStartupMaintenance $target Stop
        Stop-MagicCustomRuntime $target
        Assert-MagicInstalledFilesFree -Uninstall
        if($Mode -eq 'RetireStartTaps'){$null=@(Retire-MagicStartTaps $target)}
        exit 0
    }
    if($Mode -in @('VerifyEarlyStartup','RemoveEarlyStartup')){
        $null=@(Assert-MagicInstallAncestors $target)
        $null=Assert-MagicExistingInstall $target $Version
        Assert-MagicInstalledStopped
        . (Join-Path $PSScriptRoot 'Win32Install.EarlyStartup.ps1')
        $action=if($Mode -eq 'VerifyEarlyStartup'){'Verify'}else{'Remove'}
        Invoke-MagicEarlyStartupMaintenance $target $action
        exit 0
    }
    if($Mode -eq 'PrepareUser'){
        $script:MagicReceiverLocalStop=$false
        Request-MagicInstalledUserExit
        Stop-MagicCustomRuntime $target -CurrentSessionOnly
        $shortcutMask=Get-MagicShortcutMask @(Get-MagicOwnedShortcuts (Get-MagicShortcutFolders))
        # Keep the low three shortcut bits and report legacy receiver recovery.
        if($script:MagicReceiverLocalStop){exit (72 + $shortcutMask)}
        exit (64 + $shortcutMask)
    }
    if($Mode -eq 'ScanCommon'){exit (64 + (Get-MagicShortcutMask @(Get-MagicOwnedShortcuts (Get-MagicShortcutFolders -Common))))}
    if($Mode -eq 'SyncUser'){Sync-MagicOwnedShortcuts (Get-MagicShortcutFolders);exit 0}
    if($Mode -eq 'SyncCommon'){Sync-MagicOwnedShortcuts (Get-MagicShortcutFolders -Common) -Common;exit 0}
    if($Mode -eq 'SyncMemoryService'){
        $null=@(Assert-MagicInstallAncestors $target)
        $null=Assert-MagicExistingInstall $target $Version
        Sync-MagicMemoryService $target
        exit 0
    }
    if($Mode -eq 'RemoveLogonTasks'){
        Assert-MagicInstalledStopped
        Remove-MagicLogonTasks $target
        exit 0
    }
    if($Mode -eq 'RemoveUserData'){
        Assert-MagicInstalledStopped
        . (Join-Path $PSScriptRoot 'Win32Install.Cleanup.ps1')
        Remove-MagicAccountData @(Get-MagicAccountProfiles) $target | Out-Null
        exit 0
    }
    $missingParents=@(Assert-MagicInstallAncestors $target)
    if($Mode -in @('ValidateDestination','Check','PrepareDestination')){
        $targetExists=Assert-MagicExistingInstall $target $Version
        if($Mode -eq 'ValidateDestination'){exit 0}
        Assert-MagicInstalledStopped
        . (Join-Path $PSScriptRoot 'Win32Install.EarlyStartup.ps1')
        if($targetExists){Restore-MagicEarlyStartupLeaseDirectory $target}
        Invoke-MagicEarlyStartupMaintenance $target Stop
        Stop-MagicCustomRuntime $target
        Assert-MagicInstalledFilesFree -PayloadManifest $PayloadManifest
        if($Mode -eq 'PrepareDestination' -and -not $targetExists){
            $descriptor=(New-MagicInstallAcl).GetSecurityDescriptorBinaryForm()
            foreach($part in ($missingParents+@($target))){
                [MagicCommunity.Setup.InstallNative]::CreateProtectedDirectory($part,$descriptor)
            }
        }
    }else{
        if($missingParents.Count){throw '安装路径在安装期间发生变化。'}
        $admin=[Security.Principal.SecurityIdentifier]::new('S-1-5-32-544')
        $items=@(Get-MagicInstallTree $target)
        $acl=New-MagicInstallAcl
        Set-Acl -LiteralPath $target -AclObject $acl
        # Directory inheritance is reset in parent-before-child order, with no links.
        foreach($item in $items | Where-Object {$_.FullName -ine $target} | Sort-Object {$_.FullName.Length}){
            if($item.Attributes -band [IO.FileAttributes]::ReparsePoint){throw '安装内含链接，权限处理已停止。'}
            $security=Get-Acl -LiteralPath $item.FullName
            $security.SetOwner($admin)
            foreach($rule in @($security.GetAccessRules($true,$false,[Security.Principal.SecurityIdentifier]))){[void]$security.RemoveAccessRuleSpecific($rule)}
            $security.SetAccessRuleProtection($false,$false)
            Set-Acl -LiteralPath $item.FullName -AclObject $security
        }
        $verified=Assert-MagicInstalledPayload -Root $target -Manifest $PayloadManifest -ExpectedHash $InventoryHash -Items $items
        [Console]::WriteLine('Verified installed files = '+$verified)
    }
    exit 0
}catch{
    $failure=$_.Exception.GetBaseException()
    $message=$failure.Message
    if($failure -is [ComponentModel.Win32Exception]){$message+='（Windows 错误 '+$failure.NativeErrorCode+'）'}
    if($Quiet -or $Mode -eq 'Secure'){[Console]::Error.WriteLine($message)}
    if(!$Quiet){
        Add-Type -AssemblyName System.Windows.Forms
        $caption='Magic 视界社区版安装检查'
        $choice=$failure.Data['MagicInstallDirectoryChoice']
        if($chooseDestination -and $choice -and -not (Get-MagicRegisteredRoot)){
            $prompt=$message+[Environment]::NewLine+[Environment]::NewLine+'改用建议的安装目录，返回选择页检查吗？'
            if([Windows.Forms.MessageBox]::Show($prompt,$caption,'YesNo','Warning','Button2') -eq 'Yes'){exit ([int]$choice)}
        }else{
            [void][Windows.Forms.MessageBox]::Show($message,$caption,'OK','Warning')
        }
    }
    exit 32
}
