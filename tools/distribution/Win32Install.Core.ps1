# No startup work when dot-sourced: fixture checks use isolated processes and links.
function Initialize-MagicInstallNative {
    if(-not ('MagicCommunity.Setup.InstallNative' -as [type])) { Add-Type -Path (Join-Path $PSScriptRoot 'Win32Install.Native.cs') }
}
# The task name is scoped to its principal and the action to the verified
# installation. Leave similarly named user tasks alone.
function Test-MagicOwnedLogonTask([string]$Name,[xml]$Definition,[string]$CodeRoot) {
    if($Name -cnotmatch '^MagicCommunityDesktop\.Logon\.(S-1-(?:[0-9]+-)+[0-9]+)$'){return $false}
    $sid=$Matches[1]
    $ns=[Xml.XmlNamespaceManager]::new($Definition.NameTable)
    $ns.AddNamespace('t','http://schemas.microsoft.com/windows/2004/02/mit/task')
    $source=$Definition.SelectSingleNode('/t:Task/t:RegistrationInfo/t:Source',$ns)
    $principal=@($Definition.SelectNodes('/t:Task/t:Principals/*',$ns))
    $action=@($Definition.SelectNodes('/t:Task/t:Actions/*',$ns))
    if(!$source -or $source.InnerText -cne 'MagicCommunity.LogonTask/1' -or $principal.Count -ne 1 -or $action.Count -ne 1 -or $action[0].LocalName -cne 'Exec'){return $false}
    $level=$principal[0].SelectSingleNode('t:RunLevel',$ns)
    return $principal[0].SelectSingleNode('t:UserId',$ns).InnerText -ceq $sid -and
        $principal[0].SelectSingleNode('t:LogonType',$ns).InnerText -ceq 'InteractiveToken' -and
        (!$level -or $level.InnerText -ceq 'LeastPrivilege') -and
        $action[0].SelectSingleNode('t:Command',$ns).InnerText -ieq (Join-Path $CodeRoot 'MagicNativeEntry.exe') -and
        $action[0].SelectSingleNode('t:Arguments',$ns).InnerText -ceq '--logon --scheduled-logon'
}
function Remove-MagicLogonTasks([string]$CodeRoot) {
    $tasks=@(Get-ScheduledTask -TaskPath '\' -ErrorAction Stop | Where-Object TaskName -CLike 'MagicCommunityDesktop.Logon.*')
    foreach($task in $tasks){
        [xml]$definition=Export-ScheduledTask -TaskName $task.TaskName -TaskPath '\' -ErrorAction Stop
        if(Test-MagicOwnedLogonTask $task.TaskName $definition $CodeRoot){
            Unregister-ScheduledTask -TaskName $task.TaskName -TaskPath '\' -Confirm:$false -ErrorAction Stop
        }
    }
}
function Get-MagicProgramFiles64 {
    if(-not [Environment]::Is64BitOperatingSystem){throw '社区版安装需要 64 位 Windows。'}
    # ProgramFiles in a WOW64 helper resolves to Program Files (x86). Read the
    # machine's protected 64-bit registry view, never a caller's environment.
    $machine=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryView]::Registry64)
    try {
        $key=$machine.OpenSubKey('SOFTWARE\Microsoft\Windows\CurrentVersion')
        try {
            if(-not $key -or $key.GetValueKind('ProgramFilesDir') -ne [Microsoft.Win32.RegistryValueKind]::String){throw '无法核验 64 位程序目录。'}
            $value=[string]$key.GetValue('ProgramFilesDir',$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
            if($value -notmatch '^[A-Za-z]:\\' -or $value.Contains('%')){throw '64 位程序目录记录无效。'}
            return [IO.Path]::GetFullPath($value).TrimEnd('\')
        }finally{if($key){$key.Dispose()}}
    }finally{$machine.Dispose()}
}
function Get-MagicRegisteredRoot {
    $machine=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryView]::Registry64)
    try {
        $key=$machine.OpenSubKey('SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{80B5D4B1-E952-4B68-B38A-368DC145B09F}_is1')
        try {
            if(-not $key){return ''}
            $value=[string]$key.GetValue('InstallLocation',$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
            if(-not $value -or $value -notmatch '^[A-Za-z]:\\' -or $value.Contains('%') -or $key.GetValueKind('InstallLocation') -ne [Microsoft.Win32.RegistryValueKind]::String){throw '已有安装位置记录无效，请先修复安装记录。'}
            return [IO.Path]::GetFullPath($value).TrimEnd('\')
        }finally{if($key){$key.Dispose()}}
    }finally{$machine.Dispose()}
}
function Get-MagicWin32Root {
    if($script:MagicInstallTarget){return $script:MagicInstallTarget}
    $registered=Get-MagicRegisteredRoot
    if($registered){return $registered}
    Join-Path (Get-MagicProgramFiles64) 'MagicCommunityDesktop'
}
function ConvertTo-MagicInstallPath([string]$Value) {
    if(-not $Value -or $Value -notmatch '^[A-Za-z]:\\' -or $Value.Contains('"') -or $Value.Contains('%') -or $Value.Contains('/')){throw '请选择本机磁盘上的专用安装目录。'}
    $requested=$Value.TrimEnd('\')
    if($requested.Length -lt 4 -or $requested.Length -gt 200){throw '安装位置不能是磁盘根目录或过长的路径。'}
    foreach($part in $requested.Substring(3).Split('\')){
        if(-not $part -or $part.EndsWith('.') -or $part.EndsWith(' ') -or $part.IndexOfAny([IO.Path]::GetInvalidFileNameChars()) -ge 0 -or $part -match '^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(\..*)?$'){throw '安装目录含无效名称。'}
    }
    $path=[IO.Path]::GetFullPath($requested)
    foreach($special in @([Environment]::GetFolderPath('Windows'),[Environment]::GetFolderPath('UserProfile'),[Environment]::GetFolderPath('CommonApplicationData'),(Join-Path (Get-MagicProgramFiles64) 'WindowsApps'))){
        if($special -and ($path -ieq $special -or $path.StartsWith($special.TrimEnd('\')+'\',[StringComparison]::OrdinalIgnoreCase))){throw '不能在系统目录、账户目录或应用数据目录内安装。'}
    }
    if($path -iin @((Get-MagicProgramFiles64),[Environment]::GetFolderPath('ProgramFilesX86'))){throw '请在程序目录中选择专用子目录。'}
    return $path
}
function Assert-MagicInstallTarget([string]$Expected) {
    $target=ConvertTo-MagicInstallPath $Expected
    $registered=Get-MagicRegisteredRoot
    if($registered -and $registered -ine $target){throw '更新会沿用原安装位置。若需另选位置，请先卸载并保留数据，再重新安装。'}
    $script:MagicInstallTarget=$target
}
function Test-MagicUnsafeWrite($Rule,[switch]$Ancestor,[switch]$LinkFile,[switch]$VolumeRoot) {
    if($Rule.AccessControlType -ne 'Allow' -or ($Rule.PropagationFlags -band [Security.AccessControl.PropagationFlags]::InheritOnly) -or $Rule.IdentityReference.Value -in @('S-1-5-18','S-1-5-32-544','S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464')){return $false}
    $mask=0x50000000L -bor [long][Security.AccessControl.FileSystemRights]::ChangePermissions -bor [long][Security.AccessControl.FileSystemRights]::TakeOwnership -bor [long][Security.AccessControl.FileSystemRights]::WriteAttributes -bor [long][Security.AccessControl.FileSystemRights]::WriteExtendedAttributes
    # A verified physical drive root cannot itself be renamed/deleted like a
    # directory. Its normal Modify ACE is not DELETE_CHILD on the protected app.
    # Still reject child deletion, ACL/owner changes and GENERIC_ALL on the root.
    if($Ancestor -and $VolumeRoot -and -not $LinkFile){$mask=0x10000000L -bor [long][Security.AccessControl.FileSystemRights]::DeleteSubdirectoriesAndFiles -bor [long][Security.AccessControl.FileSystemRights]::ChangePermissions -bor [long][Security.AccessControl.FileSystemRights]::TakeOwnership;return ([long]$Rule.FileSystemRights -band $mask) -ne 0}
    if(-not $Ancestor){$mask=$mask -bor [long][Security.AccessControl.FileSystemRights]::Write}
    if(-not $LinkFile){$mask=$mask -bor [long][Security.AccessControl.FileSystemRights]::Delete -bor [long][Security.AccessControl.FileSystemRights]::DeleteSubdirectoriesAndFiles}
    return ([long]$Rule.FileSystemRights -band $mask) -ne 0
}
function Get-MagicInstallPathItem([string]$Path) {
    try {Get-Item -LiteralPath $Path -Force -ErrorAction Stop}
    catch [System.Management.Automation.ItemNotFoundException] {}
}
function New-MagicInstallAncestorError([string]$Path,[string]$Drive,[string]$Reason,[string]$Target) {
    $message='安装路径检查未通过。'+$Path+'。'+$Reason+'。'
    $sameDrive=Join-Path $Drive 'MagicCommunityDesktop'
    $default=Join-Path (Get-MagicProgramFiles64) 'MagicCommunityDesktop'
    $dataNote="首次运行时仍可将布局和卡片数据放在 $Drive。"
    # A failing drive root also rules out the same-drive suggestion.
    if($Path -ine $Drive -and $Target -ine $sameDrive){
        $alternate=$sameDrive
        $choice=33
    }elseif($Target -ine $default){
        $alternate=$default
        $choice=34
    }else{
        return [InvalidOperationException]::new($message+'请选择另一个受保护的专用程序目录。'+$dataNote)
    }
    $message+="建议尝试 $alternate。该目录须为空或尚未创建。"
    if($choice -eq 34){$message+=$dataNote}
    $failure=[InvalidOperationException]::new($message)
    $failure.Data['MagicInstallDirectoryChoice']=$choice
    return $failure
}
function Assert-MagicInstallAncestors([string]$Target) {
    Initialize-MagicInstallNative
    $driveRoot=[IO.Path]::GetPathRoot($Target)
    $drive=[IO.DriveInfo]::new($driveRoot)
    if(-not [MagicCommunity.Setup.InstallNative]::IsFixedVolumeRoot($driveRoot) -or -not $drive.IsReady -or $drive.DriveFormat -notin @('NTFS','ReFS')){
        throw (New-MagicInstallAncestorError $driveRoot $driveRoot '程序目录需要位于支持文件权限的本机固定磁盘（NTFS 或 ReFS）' $Target)
    }
    $ancestors=[Collections.Generic.Stack[string]]::new()
    for($part=[IO.Path]::GetDirectoryName($Target);$part;$part=[IO.Path]::GetDirectoryName($part)){$ancestors.Push($part)}
    $missing=[Collections.Generic.List[string]]::new()
    foreach($part in $ancestors){
        $item=Get-MagicInstallPathItem $part
        if(-not $item){
            if($part -ieq $driveRoot){throw (New-MagicInstallAncestorError $part $driveRoot '磁盘在检查期间变得不可访问' $Target)}
            $missing.Add($part)
            continue
        }
        if(-not $item.PSIsContainer){throw (New-MagicInstallAncestorError $part $driveRoot '上级路径已被文件占用' $Target)}
        if(($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or (Test-Path -LiteralPath (Join-Path $part '.git'))){
            throw (New-MagicInstallAncestorError $part $driveRoot '安装目录不能位于链接或源码工作树内' $Target)
        }
        $acl=Get-Acl -LiteralPath $part
        if($acl.GetOwner([Security.Principal.SecurityIdentifier]).Value -notin @('S-1-5-18','S-1-5-32-544','S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464')){
            throw (New-MagicInstallAncestorError $part $driveRoot '该目录由普通账户拥有，账户可更改其权限' $Target)
        }
        foreach($rule in $acl.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier])){
            if(Test-MagicUnsafeWrite $rule -Ancestor -VolumeRoot:($part -ieq $driveRoot)){
                throw (New-MagicInstallAncestorError $part $driveRoot '普通账户有权改写此目录或替换应用目录' $Target)
            }
        }
    }
    $missing
}
function Assert-MagicExistingInstall([string]$Target,[string]$Version) {
    $entry=Get-MagicInstallPathItem $Target
    if(-not $entry){return $false}
    if(-not $entry.PSIsContainer -or ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint)){
        throw ('请选择专用安装目录，不能使用链接或文件：'+$Target)
    }
    if(-not (Get-MagicRegisteredRoot) -and @(Get-ChildItem -LiteralPath $Target -Force).Count -and -not (Test-MagicRetiredStartOnlyRoot $Target)){
        throw ('首次安装请选择专用空目录，不能覆盖已有文件：'+$Target)
    }
    $privileged=@('S-1-5-18','S-1-5-32-544','S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464')
    foreach($item in @(Get-MagicInstallTree $Target)){
        $acl=Get-Acl -LiteralPath $item.FullName
        if($acl.GetOwner([Security.Principal.SecurityIdentifier]).Value -notin $privileged){
            throw ('现有安装目录所有者异常，请先检查该目录，未覆盖：'+$item.FullName)
        }
        foreach($rule in $acl.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier])){
            if(Test-MagicUnsafeWrite $rule){throw ('现有安装允许普通用户改写，请选择新的专用目录或修复现有安装，未覆盖：'+$item.FullName)}
        }
    }
    $current=Join-Path $Target 'MagicCommunity.exe'
    if($Version -and (Test-Path -LiteralPath $current)){
        $requestedVersion=[version]$Version
        if($requestedVersion.Revision -lt 0){$requestedVersion=[version]($requestedVersion.ToString()+'.0')}
        $installedInfo=(Get-Item -LiteralPath $current).VersionInfo
        $installedVersion=[version]::new($installedInfo.FileMajorPart,$installedInfo.FileMinorPart,$installedInfo.FileBuildPart,$installedInfo.FilePrivatePart)
        if($installedVersion -gt $requestedVersion){throw '已安装版本较新，不能用此安装包降级。'}
    }
    return $true
}
function Get-MagicWin32ImageName([string]$Path) {
    # QueryFullProcessImageName asks for Win32 format. Reject malformed or
    # non-drive paths before extracting a name, without parsing a file path.
    if($Path -notmatch '\A[A-Za-z]:\\[^<>:"/|?*\x00-\x1F]+\z'){return ''}
    return $Path.Substring($Path.LastIndexOf([char]'\')+1)
}
function Test-MagicInstalledProcessPath([string]$Path,[int]$ProcessId) {
    $name=Get-MagicWin32ImageName $Path
    if(-not $name){
        if($ProcessId){Write-Verbose ('无法解析候选组件的映像路径，已跳过 PID '+$ProcessId+'。'+(ConvertTo-Json -InputObject $Path -Compress))}
        return $false
    }
    $names='MagicCommunity.exe','MagicNativeEntry.exe','MagicDesktopComposition.exe','MagicSystemNative.exe','MagicWindowAction.exe','MagicDesktopGuard.exe','MagicTaskbarGuard.exe','MagicNotificationPermission.exe'
    if($name -notin $names){return $false}
    $directory=$Path.Substring(0,$Path.Length-$name.Length-1)
    if($directory -ieq (Get-MagicWin32Root)){return $true}
    $separator=$directory.LastIndexOf([char]'\')
    if($separator -le 2){return $false}
    $prefix=Join-Path (Get-MagicProgramFiles64) 'WindowsApps'
    return $directory.Substring(0,$separator) -ieq $prefix -and
        $directory.Substring($separator+1) -cmatch '^MagicCommunity\.Native_\d+\.\d+\.\d+\.\d+_x64__x52pfh0dth434$'
}
function Get-MagicInstalledProcesses([switch]$CurrentSession) {
    Initialize-MagicInstallNative
    foreach($process in Get-Process -Name MagicCommunity,MagicNativeEntry,MagicDesktopComposition,MagicSystemNative,MagicWindowAction,MagicDesktopGuard,MagicTaskbarGuard,MagicNotificationPermission -ErrorAction SilentlyContinue) {
        if($CurrentSession -and $process.SessionId -ne [Diagnostics.Process]::GetCurrentProcess().SessionId){continue}
        try {$identity=[MagicCommunity.Setup.InstallNative]::ReadProcess($process.Id)}
        catch {
            $failure=$_.Exception.GetBaseException()
            $detail=$failure.Message
            if($failure -is [ComponentModel.Win32Exception]){$detail+='，Windows 错误 '+$failure.NativeErrorCode}
            throw ('无法核验组件 PID '+$process.Id+' 的归属（'+$detail+'）。安装尚未替换文件。')
        }
        if($null -ne $identity -and (Test-MagicInstalledProcessPath $identity.Path -ProcessId $identity.Id)){$identity}
    }
}
function Get-MagicInstalledPipeName([string]$Registration,[string]$Sid) {
    if(-not (Test-Path -LiteralPath $Registration -PathType Leaf)){throw '正在运行的首次配置尚未完成；请先在该配置窗口完成或取消，再在安装器内重试。'}
    $file=Get-Item -LiteralPath $Registration -Force
    if($file.Length -gt 16384 -or ($file.Attributes -band [IO.FileAttributes]::ReparsePoint)){throw '安装记录无法核验。'}
    $record=Get-Content -LiteralPath $Registration -Raw -Encoding UTF8 | ConvertFrom-Json
    if($record.protocol -cne 'Magic.Install/1' -or $record.ownerSid -cne $Sid -or $record.state -cne 'installed' -or $record.packageFamily -cnotin @('MagicCommunity.Unpackaged','MagicCommunity.Native_x52pfh0dth434')){throw '当前账户的安装记录不匹配。'}
    $root=[string]$record.dataRoot
    if(-not [IO.Path]::IsPathRooted($root) -or $root.StartsWith('\\') -or $root.Length -gt 200){throw '数据目录记录无效。'}
    $root=[IO.Path]::GetFullPath($root).TrimEnd('\')
    $sha=[Security.Cryptography.SHA256]::Create()
    try {$key=[BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($root.ToUpperInvariant()))).Replace('-','').Substring(0,24)}finally{$sha.Dispose()}
    return 'MagicCommunity-'+$key
}
function Test-MagicInstalledReceiverPath([string]$Path) {
    if((Get-MagicWin32ImageName $Path) -ine 'node.exe'){return $false}
    return $Path -ieq (Join-Path (Get-MagicWin32Root) 'companions\interconnect\runtime\node.exe')
}
function Get-MagicInstalledReceivers([switch]$CurrentSession) {
    Initialize-MagicInstallNative
    foreach($process in Get-Process -Name node -ErrorAction SilentlyContinue){
        if($CurrentSession -and $process.SessionId -ne [Diagnostics.Process]::GetCurrentProcess().SessionId){continue}
        try{$identity=[MagicCommunity.Setup.InstallNative]::ReadProcess($process.Id)}
        catch{Write-Verbose ('无法读取 Node 进程 PID '+$process.Id+'；嵌套文件占用检查仍会执行。');continue}
        if($identity -and (Test-MagicInstalledReceiverPath $identity.Path)){$identity}
    }
}
function Test-MagicReceiverStillOwned($Identity,[string]$Directory) {
    foreach($name in @('receiver.pid','topdrop-native.json')){
        $item=Get-Item -LiteralPath (Join-Path $Directory $name) -Force
        if($item.PSIsContainer -or $item.Length -gt 16384 -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)){throw '互联接收端退出记录无法核验。'}
    }
    $receiverId=0
    if(-not [int]::TryParse([IO.File]::ReadAllText((Join-Path $Directory 'receiver.pid')).Trim(),[ref]$receiverId) -or $receiverId -ne $Identity.Id){throw '互联接收端退出记录与进程不匹配。'}
    $current=[MagicCommunity.Setup.InstallNative]::ReadProcess($Identity.Id)
    if(-not $current){return $false}
    if($current.Created -ne $Identity.Created -or $current.Sid -cne $Identity.Sid -or $current.Session -ne $Identity.Session -or $current.Path -ine $Identity.Path -or
        -not (Test-MagicInstalledReceiverPath $current.Path) -or $current.Sid -cne [Security.Principal.WindowsIdentity]::GetCurrent().User.Value -or
        $current.Session -ne [Diagnostics.Process]::GetCurrentProcess().SessionId){throw '互联接收端进程已变化，请重试安装。'}
    return $true
}
function Send-MagicReceiverLocalStop($Identity,[string]$Directory) {
    # r6 can read a closed LAN socket before executing /settings/action stop.
    # Its independent control channel authenticates a different, per-run nonce.
    $folder=Get-Item -LiteralPath $Directory -Force
    if(-not $folder.PSIsContainer -or $folder.FullName -notmatch '^[A-Za-z]:\\.+\\data\\interconnect(-r4)?\\phone$'){throw 'Invalid session directory'}
    for($parent=$folder;$parent;$parent=$parent.Parent){
        if($parent.Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Unexpected directory link'}
    }
    $control=Join-Path $Directory 'control-key.dpapi'
    $target=Join-Path $Directory 'control-request.json'
    $receipt=Join-Path $Directory 'control-result.json'
    foreach($file in @($control,$target,$receipt)){
        if($file -ne $control -and -not (Test-Path -LiteralPath $file)){continue}
        $item=Get-Item -LiteralPath $file -Force
        if($item.PSIsContainer -or $item.Length -gt 16384 -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)){throw 'Invalid receiver record'}
    }
    $entropy=[Text.Encoding]::UTF8.GetBytes('MagicCalendarLab-v2-CurrentUser')
    $scope=[Security.Cryptography.DataProtectionScope]::CurrentUser
    $encrypted=[Convert]::FromBase64String([IO.File]::ReadAllText($control))
    $nonce=[Text.Encoding]::UTF8.GetString([Security.Cryptography.ProtectedData]::Unprotect($encrypted,$entropy,$scope))
    if($nonce -cnotmatch '^[a-f0-9]{64}$'){throw 'Invalid receiver key'}
    # Never replace another pending action from this run.
    $exists=[IO.File]::Exists($target)
    if($exists){
        $prior=[IO.File]::ReadAllText($target)|ConvertFrom-Json
        $previous=[Security.Cryptography.ProtectedData]::Unprotect([Convert]::FromBase64String($prior.protected),$entropy,$scope)
        $old=[Text.Encoding]::UTF8.GetString($previous)|ConvertFrom-Json
        if($old.nonce -cnotmatch '^[a-f0-9]{64}$' -or -not $old.requestId){throw 'Invalid previous request'}
        if($old.nonce -ceq $nonce -and (-not [IO.File]::Exists($receipt) -or
            ([IO.File]::ReadAllText($receipt)|ConvertFrom-Json).requestId -cne $old.requestId)){throw 'Receiver busy'}
    }
    $id=[Guid]::NewGuid().ToString()
    $request=@{requestId=$id;action='Stop';nonce=$nonce}|ConvertTo-Json -Compress
    $cipher=[Security.Cryptography.ProtectedData]::Protect([Text.Encoding]::UTF8.GetBytes($request),$entropy,$scope)
    $envelope=@{protected=[Convert]::ToBase64String($cipher)}|ConvertTo-Json -Compress
    if(-not (Test-MagicReceiverStillOwned $Identity $Directory)){return}
    $pending=Join-Path $Directory ('control-request.pending-'+$id)
    $stream=[IO.File]::Open($pending,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
    try{
        $bytes=[Text.Encoding]::UTF8.GetBytes($envelope)
        $stream.Write($bytes,0,$bytes.Length)
    }finally{$stream.Dispose()}
    if($exists){[IO.File]::Replace($pending,$target,[NullString]::Value)}
    else{[IO.File]::Move($pending,$target)}
}
function Request-MagicReceiverExit($Identity,[string]$Directory) {
    if(-not (Test-MagicReceiverStillOwned $Identity $Directory)){return}
    $control=Get-Content -LiteralPath (Join-Path $Directory 'topdrop-native.json') -Raw -Encoding UTF8|ConvertFrom-Json
    $uri=[uri]$control.url
    if(-not $uri.IsAbsoluteUri -or $uri.Scheme -cne 'http' -or $uri.Host -cne '127.0.0.1' -or $uri.AbsolutePath -cne '/' -or $uri.Query -or $uri.Fragment -or $uri.UserInfo -or $uri.Port -lt 1024){throw '互联接收端退出地址无法核验。'}
    Add-Type -AssemblyName System.Security
    Add-Type -AssemblyName System.Net.Http
    $key=[Text.Encoding]::UTF8.GetString([Security.Cryptography.ProtectedData]::Unprotect([Convert]::FromBase64String($control.protected),[Text.Encoding]::UTF8.GetBytes('MagicCalendarLab-v2-CurrentUser'),[Security.Cryptography.DataProtectionScope]::CurrentUser))
    if($key -cnotmatch '^[0-9a-f]{64}$'){throw '互联接收端退出凭据无效。'}
    $handler=[Net.Http.HttpClientHandler]::new();$handler.UseProxy=$false;$handler.AllowAutoRedirect=$false
    $client=[Net.Http.HttpClient]::new($handler);$client.Timeout=[TimeSpan]::FromSeconds(5)
    $status=0
    try{
        $client.DefaultRequestHeaders.Add('X-Interconnect-Native',$key)
        $body=[Net.Http.StringContent]::new('{"action":"stop"}',[Text.Encoding]::UTF8,'application/json')
        try{
            $response=$client.PostAsync(([uri]::new($uri,'settings/action')),$body).GetAwaiter().GetResult()
            try{$status=[int]$response.StatusCode}finally{$response.Dispose()}
        }catch [Net.Http.HttpRequestException], [OperationCanceledException] {
            # Losing the reply can also mean that the process already exited.
            $status=0
        }finally{$body.Dispose()}
    }finally{$key=$null;$client.Dispose()}
    if($status -lt 200 -or $status -ge 300){
        if(-not (Test-MagicReceiverStillOwned $Identity $Directory)){return}
        if($status -gt 0 -and $status -lt 500){throw '互联接收端未接受退出请求。请在社区版互联中关闭服务后重试，安装文件尚未替换。'}
        try{Send-MagicReceiverLocalStop $Identity $Directory}
        catch{throw '旧版互联暂时无法正常退出，原安装和配对已保留。请等待传输结束后重试，或重启电脑后先运行安装包。'}
        $script:MagicReceiverLocalStop=$true
    }
    # Neither an HTTP success nor an on-disk acknowledgement proves exit.
    $clock=[Diagnostics.Stopwatch]::StartNew()
    do{
        $current=[MagicCommunity.Setup.InstallNative]::ReadProcess($Identity.Id)
        if(-not $current -or $current.Created -ne $Identity.Created){return}
        if($clock.ElapsedMilliseconds -ge 10000){throw '互联接收端尚未退出，请在互联中关闭服务后重试安装。'}
        Start-Sleep -Milliseconds 100
    }while($true)
}
function Request-MagicInstalledReceiverExit([string]$Sid,[int]$Session,[string]$Registration) {
    $receivers=@(Get-MagicInstalledReceivers -CurrentSession|Where-Object {$_.Sid -ceq $Sid -and $_.Session -eq $Session})
    if(-not $receivers.Count){return}
    if(-not $Registration){$Registration=Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'MagicCommunity\Deployment\installation.json'}
    $null=Get-MagicInstalledPipeName $Registration $Sid
    $record=Get-Content -LiteralPath $Registration -Raw -Encoding UTF8|ConvertFrom-Json
    $root=[IO.Path]::GetFullPath([string]$record.dataRoot).TrimEnd('\')
    foreach($receiver in $receivers){
        $directory=$null
        foreach($relative in @('data\interconnect\phone','data\interconnect-r4\phone')){
            $candidate=Join-Path $root $relative;$pidFile=Join-Path $candidate 'receiver.pid'
            if(Test-Path -LiteralPath $pidFile -PathType Leaf){
                $item=Get-Item -LiteralPath $pidFile -Force
                if($item.Length -le 64 -and -not($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -and [IO.File]::ReadAllText($pidFile).Trim() -ceq [string]$receiver.Id){$directory=$candidate;break}
            }
        }
        if(-not $directory){throw '互联接收端仍在运行，但退出记录不可用。请关闭社区版互联服务后重试安装。'}
        Request-MagicReceiverExit $receiver $directory
    }
}
function Request-MagicInstalledUserExit {
    $sid=[Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    $session=[Diagnostics.Process]::GetCurrentProcess().SessionId
    $own=@(Get-MagicInstalledProcesses -CurrentSession | Where-Object {$_.Sid -ceq $sid -and $_.Session -eq $session})
    if(-not $own.Count){Request-MagicInstalledReceiverExit -Sid $sid -Session $session;return}
    $mains=@($own | Where-Object {(Get-MagicWin32ImageName $_.Path) -ieq 'MagicCommunity.exe'})
    if(-not $mains.Count){throw '社区版正在启动或退出，主进程尚不可用。请稍候并在此安装器重试，文件尚未替换。'}
    $record=Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'MagicCommunity\Deployment\installation.json'
    $pipe=Get-MagicInstalledPipeName $record $sid
    # Multiple same-image Shell workers are not the owner. Authenticate the pipe
    # server PID rather than selecting a process solely by its executable name.
    $sent=$false;$errorMessage=''
    foreach($main in $mains){
        try{[MagicCommunity.Setup.InstallNative]::RequestQuit($pipe,$main);$sent=$true;break}
        catch{$errorMessage=$_.Exception.GetBaseException().Message}
    }
    if(-not $sent){throw ('未能向当前会话发送正常退出请求：'+$errorMessage+'。可在安装器内重试。')}
    Wait-MagicInstalledExit -Sid $sid -Session $session
    Request-MagicInstalledReceiverExit -Sid $sid -Session $session
}
function Wait-MagicInstalledExit([string]$Sid,[int]$Session=-1,[int]$Milliseconds=30000) {
    $clock=[Diagnostics.Stopwatch]::StartNew()
    do {
        $remaining=@(Get-MagicInstalledProcesses -CurrentSession:($Session -ge 0) | Where-Object {(-not $Sid -or $_.Sid -ceq $Sid) -and ($Session -lt 0 -or $_.Session -eq $Session)})
        if(-not $remaining.Count){return}
        if($clock.ElapsedMilliseconds -ge $Milliseconds){break}
        Start-Sleep -Milliseconds 250
    }while($true)
    $details=($remaining | ForEach-Object {(Get-MagicWin32ImageName $_.Path)+'（PID '+$_.Id+'，会话 '+$_.Session+'，账户 '+$_.Sid+'）'}) -join '、'
    throw ('等待社区版保存并退出超时；未强制结束进程，也未替换文件。仍在运行：'+$details+'。可在本安装器内重试。')
}
function Assert-MagicInstalledStopped {
    $remaining=@(Get-MagicInstalledProcesses)
    if($remaining.Count){
        $session=[Diagnostics.Process]::GetCurrentProcess().SessionId
        $other=@($remaining | Where-Object {$_.Session -ne $session})
        if($other.Count){throw ('其他 Windows 登录会话仍在使用社区版（会话 '+(($other.Session | Sort-Object -Unique) -join '、')+'）。安装器不会替其他账户退出桌面；请协调该会话结束使用后，在此安装器重试。')}
        Wait-MagicInstalledExit -Milliseconds 10000
    }
    $receivers=@(Get-MagicInstalledReceivers)
    if($receivers.Count){throw ('互联接收端仍在运行（PID '+(($receivers.Id|Sort-Object -Unique)-join'、')+'），尚未替换文件。请关闭对应账户的互联服务后重试。')}
}
function Get-MagicVersionedStartTaps([string]$Root) {
    Initialize-MagicInstallNative
    foreach($file in Get-ChildItem -LiteralPath $Root -File | Sort-Object Name){
        if($file.Name -cnotmatch '^MagicWindowsStartStyleTap-([0-9a-f]{40})\.dll$'){continue}
        $commit=$Matches[1]
        if($file.Attributes -band [IO.FileAttributes]::ReparsePoint){throw '开始菜单模块不能是链接。'}
        if([MagicCommunity.Setup.InstallNative]::ReadStartTapCommit($file.FullName) -cne $commit){throw ('开始菜单模块身份与文件名不符，未跳过占用检查：'+$file.Name)}
        $file
    }
}
function Assert-MagicStartTapReuse([string]$Root,[string]$PayloadManifest) {
    # This is the incoming installer's extracted manifest, not a claim supplied
    # by the old installation. Existing same-name files must be byte-identical.
    $entry=Get-Item -LiteralPath $PayloadManifest -Force
    if($entry.PSIsContainer -or $entry.Length -gt 1MB -or ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint)){throw '安装包模块清单无效。'}
    $manifest=[IO.File]::ReadAllText($entry.FullName)|ConvertFrom-Json
    if($manifest.protocol -cne 'Magic.Install/1' -or -not $manifest.files){throw '安装包模块清单协议无效。'}
    $taps=@($manifest.files.PSObject.Properties | Where-Object Name -CMatch '^MagicWindowsStartStyleTap-[0-9a-f]{40}\.dll$')
    if($taps.Count -gt 1){throw '安装包包含多个开始菜单模块。'}
    foreach($tap in $taps){
        if([string]$tap.Value -cnotmatch '^[0-9A-Fa-f]{64}$'){throw '安装包模块摘要无效。'}
        $path=Join-Path $Root $tap.Name
        if(Test-Path -LiteralPath $path){
            $file=Get-Item -LiteralPath $path -Force
            if($file.PSIsContainer -or ($file.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
                (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ine [string]$tap.Value){
                throw ('同版本开始菜单模块与安装包不一致，不能复用：'+$tap.Name)
            }
        }
    }
}
# Only the two exact, content-matching immutable images in the versioned
# add-on are never overwritten. Inno defers removal of locked images to reboot.
function Test-MagicImmutableExplorerImage([string]$Root,[IO.FileInfo]$File) {
    if($File.Name -cnotin 'MagicInterconnectIdentity.exe','MagicInterconnectCommand.dll'){return $false}
    try{
        $version=$File.Directory.Name
        if($version -cnotmatch '^[1-9]\d{0,4}(\.\d{1,5}){3}$' -or ([version]$version).ToString() -cne $version -or
           $File.DirectoryName -ine (Join-Path $Root "MagicExplorer\$version")){return $false}
        $index=Get-Item -LiteralPath (Join-Path $File.DirectoryName 'extension.json') -Force -ErrorAction Stop
        if($index.Length -gt 16384 -or (($index.Attributes -bor $File.Attributes) -band [IO.FileAttributes]::ReparsePoint)){return $false}
        $data=Get-Content -LiteralPath $index.FullName -Raw -Encoding UTF8 | ConvertFrom-Json
        return $data.Protocol -ceq 'Magic.Explorer/1' -and $data.Version -ceq $version -and
            $data.Family -cmatch '^MagicCommunity\.InterconnectExplorer_[a-z0-9]{13}$' -and
            $data.Files.($File.Name) -ceq (Get-FileHash -LiteralPath $File.FullName).Hash
    }catch{return $false}
}
function Assert-MagicInstalledFilesFree([string]$PayloadManifest,[switch]$Uninstall) {
    $root=Get-MagicWin32Root
    if(-not (Test-Path -LiteralPath $root -PathType Container)){return}
    $retained=@()
    if($Uninstall -or $PayloadManifest){
        if(-not $Uninstall){Assert-MagicStartTapReuse $root $PayloadManifest}
        $retained=@(Get-MagicVersionedStartTaps $root | ForEach-Object FullName)
    }
    # Immutable, versioned TAPs are retained on upgrade, or retired by the
    # uninstall step. All replaceable DLLs/EXEs still use Restart Manager.
    $files=@(Get-MagicInstallTree $root | Where-Object {
        -not $_.PSIsContainer -and $_.Extension -iin @('.exe','.dll') -and $_.Name -notmatch '^unins\d+\.exe$' -and $retained -inotcontains $_.FullName -and
        -not (Test-MagicImmutableExplorerImage $root $_)
    } | ForEach-Object FullName)
    if(-not $files.Count){return}
    Initialize-MagicInstallNative
    $users=@([MagicCommunity.Setup.InstallNative]::FileUsers([string[]]$files))
    # A short-lived inventory scan can still hold a just-closed receiver.
    # Re-query the full file set. Never filter by process name or ignore a lock.
    foreach($delay in 200,500,900){
        if(!$users.Count){break}
        Start-Sleep -Milliseconds $delay
        $users=@([MagicCommunity.Setup.InstallNative]::FileUsers([string[]]$files))
    }
    if($users.Count){
        $details=($users | ForEach-Object {$(if($_.Application){$_.Application+' '})+'PID '+$_.Id+'，会话 '+$_.Session}) -join '；'
        throw ('安装文件仍被进程占用（'+$details+'）。未开始替换，可在安装器内重试；不会强制结束这些进程。')
    }
}
function Test-MagicRetiredStartOnlyRoot([string]$Root) {
    # A completed uninstall can leave only mapped tombstones until reboot.
    # This is not permission to overwrite another nonempty first-install root.
    Initialize-MagicInstallNative
    $entries=@(Get-ChildItem -LiteralPath $Root -Force)
    if(-not $entries.Count -or $entries.Count -gt 256){return $false}
    foreach($file in $entries){
        if($file.PSIsContainer -or ($file.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
            $file.Name -cnotmatch '^\.magic-retired-start-[0-9a-f]{32}\.tmp$' -or
            [MagicCommunity.Setup.InstallNative]::ReadStartTapCommit($file.FullName) -cnotmatch '^[0-9a-f]{40}$'){return $false}
    }
    return $true
}
function Read-MagicStartTapRetirement([string]$Root) {
    $journal=Join-Path $Root 'Setup/retired-start.txt'
    if(-not (Test-Path -LiteralPath $journal)){return}
    $file=Get-Item -LiteralPath $journal -Force
    if($file.PSIsContainer -or $file.Length -gt 128KB -or ($file.Attributes -band [IO.FileAttributes]::ReparsePoint)){throw '开始菜单清理记录无法核验。'}
    # Detect the BOM so older UTF-16 recovery journals remain readable. New
    # journals use UTF-8, which Inno's LoadStringsFromFile also understands.
    $lines=[IO.File]::ReadAllLines($journal)
    if($lines.Count -eq 0){
        # .NET Framework can consume a truncated BOM as zero lines. Only the
        # exact empty formats emitted by the supported writers are empty.
        $emptyBytes=[BitConverter]::ToString([IO.File]::ReadAllBytes($journal))
        if($emptyBytes -cnotin @('','EF-BB-BF','FF-FE','FE-FF')){throw '开始菜单清理记录无效。'}
    }
    if($lines.Count -gt 256){throw '开始菜单清理记录过多。'}
    $seen=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach($line in $lines){
        $pair=$line.Split('|')
        if($pair.Length -ne 2 -or [IO.Path]::GetDirectoryName($pair[0]) -ine $Root -or
            [IO.Path]::GetDirectoryName($pair[1]) -ine $Root -or
            [IO.Path]::GetFileName($pair[0]) -cnotmatch '^MagicWindowsStartStyleTap-[0-9a-f]{40}\.dll$' -or
            [IO.Path]::GetFileName($pair[1]) -cnotmatch '^\.magic-retired-start-[0-9a-f]{32}\.tmp$' -or
            -not $seen.Add($pair[0]) -or -not $seen.Add($pair[1])){throw '开始菜单清理路径无法核验。'}
        [pscustomobject]@{original=$pair[0];retired=$pair[1]}
    }
}
function Undo-MagicStartTapRetirement([string]$Root) {
    $plans=@(Read-MagicStartTapRetirement $Root)
    for($index=$plans.Count-1;$index -ge 0;$index--){
        $plan=$plans[$index]
        if(Test-Path -LiteralPath $plan.retired){
            $file=Get-Item -LiteralPath $plan.retired -Force
            $expected=[IO.Path]::GetFileName($plan.original).Substring(26,40)
            if(($file.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
                [MagicCommunity.Setup.InstallNative]::ReadStartTapCommit($file.FullName) -cne $expected -or
                (Test-Path -LiteralPath $plan.original)){throw '开始菜单清理回滚无法核验，已保留恢复记录。'}
            [IO.File]::Move($plan.retired,$plan.original)
        }elseif(-not (Test-Path -LiteralPath $plan.original)){
            throw '开始菜单模块原路径和退休路径均不可用，已保留恢复记录。'
        }
    }
    [IO.File]::Delete((Join-Path $Root 'Setup/retired-start.txt'))
}
function New-MagicStartTapJournalAcl {
    $acl=[Security.AccessControl.FileSecurity]::new()
    $acl.SetAccessRuleProtection($true,$false)
    $acl.SetOwner([Security.Principal.SecurityIdentifier]::new('S-1-5-32-544'))
    foreach($spec in @(@('S-1-5-18','FullControl'),@('S-1-5-32-544','FullControl'),@('S-1-5-32-545','ReadAndExecute'))){
        $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new([Security.Principal.SecurityIdentifier]::new($spec[0]),$spec[1],'Allow'))
    }
    return $acl
}
function Protect-MagicStartTapJournal([string]$Path) {
    # Do not rely on the machine policy for an elevated token's default owner.
    # The rollback gate applies the same protected-owner rules to this new file.
    Set-Acl -LiteralPath $Path -AclObject (New-MagicStartTapJournalAcl)
}
function Retire-MagicStartTaps([string]$Root) {
    # Prepare only: no DLL is deleted before Inno starts its normal uninstall.
    # Journal first; a failed rename/read can restore every original pathname.
    $journal=Join-Path $Root 'Setup/retired-start.txt'
    if(Test-Path -LiteralPath $journal){Undo-MagicStartTapRetirement $Root}
    $plans=@(foreach($file in @(Get-MagicVersionedStartTaps $Root)){
        [pscustomobject]@{original=$file.FullName;retired=(Join-Path $Root ('.magic-retired-start-'+[guid]::NewGuid().ToString('N')+'.tmp'))}
    })
    if($plans.Count -gt 256){throw '开始菜单清理记录过多。'}
    # Writing this file changes no DLL; never queue a reusable source filename.
    [IO.File]::WriteAllLines($journal,[string[]]@($plans|ForEach-Object{$_.original+'|'+$_.retired}),[Text.UTF8Encoding]::new($true))
    try{
        Protect-MagicStartTapJournal $journal
        foreach($plan in $plans){[IO.File]::Move($plan.original,$plan.retired)}
    }catch{
        $failure=$_
        Undo-MagicStartTapRetirement $Root
        throw $failure
    }
    $plans|ForEach-Object retired
}

function Get-MagicShortcutRole($Link) {
    $rawTarget=[Environment]::ExpandEnvironmentVariables([string]$Link.Target)
    $arguments=([string]$Link.Arguments).Trim()
    $target=''
    # A link can expose a Shell identifier or a malformed legacy target.
    if(Get-MagicWin32ImageName $rawTarget){
        try {$target=[IO.Path]::GetFullPath($rawTarget)}
        catch [ArgumentException], [NotSupportedException], [IO.PathTooLongException] {}
    }
    if((Get-MagicWin32ImageName $target) -iin @('MagicNativeEntry.exe','MagicCommunity.exe') -and (Test-MagicInstalledProcessPath $target)){
        if($arguments -cin @('','--desktop','--installed-desktop --desktop')){return 'main'}
        if($arguments -cin @('--configure','--installed-desktop --configure-installation')){return 'configure'}
        return ''
    }
    $id='MagicCommunity.Native_x52pfh0dth434!App'
    $parsing=[string]$Link.ParsingName;$prefix='::{4234d49b-0245-4df3-b780-3893943456e1}\'
    if(($parsing.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase) -and $parsing.Substring($prefix.Length) -ceq $id) -or $parsing -ceq ('shell:AppsFolder\'+$id)){return 'main'}
    if($target -ieq (Join-Path ([Environment]::GetFolderPath('Windows')) 'explorer.exe') -and $arguments.Trim('"') -ceq ('shell:AppsFolder\'+$id)){return 'main'}
    return ''
}
function Get-MagicShortcutFolders([switch]$Common) {
    if($Common){return @(@{Path=[Environment]::GetFolderPath('CommonDesktopDirectory');Desktop=$true},@{Path=[Environment]::GetFolderPath('CommonPrograms');Desktop=$false})}
    return @(@{Path=[Environment]::GetFolderPath('DesktopDirectory');Desktop=$true},@{Path=[Environment]::GetFolderPath('Programs');Desktop=$false})
}
function Get-MagicOwnedShortcuts($Folders) {
    Initialize-MagicInstallNative
    $count=0
    foreach($folder in $Folders){
        if(-not $folder.Path -or -not (Test-Path -LiteralPath $folder.Path -PathType Container)){continue}
        $queue=[Collections.Generic.Queue[string]]::new();$queue.Enqueue($folder.Path)
        while($queue.Count){
            $directory=$queue.Dequeue()
            if((Get-Item -LiteralPath $directory -Force).Attributes -band [IO.FileAttributes]::ReparsePoint){continue}
            foreach($file in Get-ChildItem -LiteralPath $directory -Force -ErrorAction Stop){
                if(++$count -gt 8192){throw '快捷方式目录条目过多；未进行无界扫描。'}
                if($file.Attributes -band [IO.FileAttributes]::ReparsePoint){continue}
                if($file.PSIsContainer){if(-not $folder.Desktop){$queue.Enqueue($file.FullName)};continue}
                if($file.Extension -ine '.lnk' -or $file.Length -gt 1MB){continue}
                try{$link=[MagicCommunity.Setup.InstallNative]::ReadLink($file.FullName)}catch{continue}
                $role=Get-MagicShortcutRole $link
                if($role){[pscustomobject]@{Path=$file.FullName;Role=$role;Desktop=[bool]$folder.Desktop;Hash=(Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash}}
            }
        }
    }
}
function Get-MagicShortcutMask($Links) {
    $mask=0
    foreach($link in $Links){if($link.Desktop -and $link.Role -ceq 'main'){$mask=$mask -bor 1};if(-not $link.Desktop){if($link.Role -ceq 'main'){$mask=$mask -bor 2};if($link.Role -ceq 'configure'){$mask=$mask -bor 4}}}
    return $mask
}
function Assert-MagicCommonLinkProtected([string]$Path) {
    $privileged=@('S-1-5-18','S-1-5-32-544','S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464')
    for($part=$Path;$part;$part=[IO.Path]::GetDirectoryName($part)){
        $item=Get-Item -LiteralPath $part -Force
        if($item.Attributes -band [IO.FileAttributes]::ReparsePoint){throw '公共快捷方式路径含链接，未覆盖。'}
        $acl=Get-Acl -LiteralPath $part
        if($acl.GetOwner([Security.Principal.SecurityIdentifier]).Value -notin $privileged){throw '公共快捷方式所有者无法核验，已保留；请在原账户修正该入口。'}
        foreach($rule in $acl.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier])){
            # Delete rights on public shortcuts are normal. Content writes and
            # ACL changes are not. Updates atomically replace the link entry.
            if(Test-MagicUnsafeWrite $rule -Ancestor:$item.PSIsContainer -LinkFile){throw '公共快捷方式或上级目录允许普通用户改写内容，未以管理员权限覆盖。'}
        }
        if($part -iin @([Environment]::GetFolderPath('CommonDesktopDirectory'),[Environment]::GetFolderPath('CommonPrograms'))){break}
        if([IO.Path]::GetDirectoryName($part) -eq [IO.Path]::GetPathRoot($part)){break}
    }
}
function Get-MagicInstallTree([string]$Target) {
    $queue=[Collections.Generic.Queue[string]]::new();$queue.Enqueue($Target);$count=0
    while($queue.Count){
        $path=$queue.Dequeue();$item=Get-Item -LiteralPath $path -Force
        if(++$count -gt 8192){throw '安装文件数量异常。'}
        if($item.Attributes -band [IO.FileAttributes]::ReparsePoint){throw '安装路径含链接，未修改。'}
        $item
        if($item.PSIsContainer){foreach($child in Get-ChildItem -LiteralPath $path -Force){$queue.Enqueue($child.FullName)}}
    }
}
# Check the shipped files once, after copy and ACL repair, before launching
# anything from the new installation. Extra files from older versions (e.g.
# retained Start DLLs) are not installation inputs and are never removed.
function Assert-MagicInstalledPayload {
    param([string]$Root,[string]$Manifest,[string]$ExpectedHash,[IO.FileSystemInfo[]]$Items)
    $failure='安装校验清单损坏，请重新获取完整安装包。'
    if(!$Manifest -or $ExpectedHash -notmatch '^[a-f0-9]{64}$'){throw $failure}
    $info=[IO.FileInfo]::new($Manifest)
    if(!$info.Exists -or $info.Length -gt 4MB -or ($info.Attributes -band [IO.FileAttributes]::ReparsePoint)){throw $failure}
    $bytes=[IO.File]::ReadAllBytes($Manifest)
    $sha=[Security.Cryptography.SHA256]::Create()
    try{
        if([BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-','') -ine $ExpectedHash){throw $failure}
        $rows=[Text.UTF8Encoding]::new($false,$true).GetString($bytes).TrimEnd([char[]]"`r`n") -split '\r?\n'
        # Resolve through the already-checked tree. Never open a path supplied by a manifest.
        $index=[Collections.Generic.Dictionary[string,IO.FileInfo]]::new([StringComparer]::OrdinalIgnoreCase)
        $prefix=[IO.Path]::GetFullPath($Root).TrimEnd('\')+'\'
        foreach($item in $Items){
            if($item.Attributes -band [IO.FileAttributes]::ReparsePoint){throw '安装目录内含链接，无法校验。'}
            if($item -is [IO.DirectoryInfo]){continue}
            if(!$item.FullName.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)){throw $failure}
            $index.Add($item.FullName.Substring($prefix.Length).Replace('\','/'),$item)
        }
        $seen=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
        foreach($row in $rows){
            if($row -notmatch '^([a-f0-9]{64})  (.+)$'){throw $failure}
            $expected=$Matches[1];$name=$Matches[2]
            if(!$seen.Add($name)){throw $failure}
            $file=$null
            if(!$index.TryGetValue($name,[ref]$file) -or ![IO.File]::Exists($file.FullName)){
                throw ('安装文件缺失（'+$name+'）。请检查安装日志，保留数据并使用完整安装包覆盖修复。')
            }
            try{
                $stream=[IO.File]::OpenRead($file.FullName)
                try{$actual=[BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-','')}finally{$stream.Dispose()}
            }catch{throw ('无法读取安装文件（'+$name+'）。请检查占用及文件权限后重试。')}
            if($actual -ine $expected){throw ('安装文件内容不一致（'+$name+'）。请使用完整安装包覆盖修复。')}
        }
        if(!$seen.Contains('installed-desktop.json') -or !$seen.Contains('MagicCommunity.dll')){throw $failure}
        return $seen.Count
    }finally{$sha.Dispose()}
}
function New-MagicInstallAcl {
    $acl=[Security.AccessControl.DirectorySecurity]::new()
    $acl.SetAccessRuleProtection($true,$false);$acl.SetOwner([Security.Principal.SecurityIdentifier]::new('S-1-5-32-544'))
    foreach($spec in @(@('S-1-5-18','FullControl'),@('S-1-5-32-544','FullControl'),@('S-1-5-32-545','ReadAndExecute'))){
        $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new([Security.Principal.SecurityIdentifier]::new($spec[0]),$spec[1],'ContainerInherit,ObjectInherit','None','Allow'))
    }
    return $acl
}
function Sync-MagicOwnedShortcuts($Folders,[switch]$Common) {
    $root=Get-MagicWin32Root;$target=Join-Path $root 'MagicNativeEntry.exe'
    foreach($link in @(Get-MagicOwnedShortcuts $Folders)){
        $file=Get-Item -LiteralPath $link.Path -Force
        if(($file.Attributes -band [IO.FileAttributes]::ReparsePoint) -or (Get-FileHash -LiteralPath $file.FullName).Hash -cne $link.Hash){throw '快捷方式在检查后发生变化，未覆盖；可重新运行安装器重试。'}
        $arguments=if($link.Role -ceq 'configure'){'--configure'}else{''}
        if($Common){Assert-MagicCommonLinkProtected $link.Path}
        $temporary=Join-Path $file.DirectoryName ('.magic-update-'+[guid]::NewGuid().ToString('N')+'.lnk')
        try {
            [MagicCommunity.Setup.InstallNative]::SaveLink($temporary,$target,$arguments,$root)
            if((Get-FileHash -LiteralPath $link.Path).Hash -cne $link.Hash){throw '快捷方式在更新前变化，已保留。'}
            # Replace the directory entry atomically, not the contents of an
            # existing file/hardlink. Never follow or execute the old link.
            [MagicCommunity.Setup.InstallNative]::ReplaceLink($temporary,$link.Path)
        } finally {if([IO.File]::Exists($temporary)){[IO.File]::Delete($temporary)}}
        $read=[MagicCommunity.Setup.InstallNative]::ReadLink($link.Path)
        if($read.Target -ine $target -or $read.Arguments -cne $arguments -or $read.Directory -ine $root -or $read.Icon -ine $target){throw '快捷方式地址未能完成核验。'}
    }
}
