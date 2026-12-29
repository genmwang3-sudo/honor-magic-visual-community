param([Parameter(Mandatory)][string]$OutputDirectory,[Parameter(Mandatory)][string]$NodePath)
$ErrorActionPreference='Stop'
$repo=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$out=[IO.Path]::GetFullPath($OutputDirectory)
. (Join-Path $repo 'tools/dev/owned-build-path.ps1')
if(!(Test-MagicOwnedBuildPath -SourceRoot $repo -Path $out) -or (Test-Path -LiteralPath $out)){throw 'Use a new owned artifacts directory.'}
[void][IO.Directory]::CreateDirectory($out)
. (Join-Path $repo 'tools/distribution/Win32Install.Core.ps1')
Initialize-MagicInstallNative
Add-Type -AssemblyName System.Security
$checks=[ordered]@{}
function Check($name,$pass){$checks[$name]=[bool]$pass;if(!$pass){throw $name}}
function Reject($name,[scriptblock]$action){$rejected=$false;try{& $action}catch{$rejected=$true};Check $name $rejected}
$install=Join-Path $out 'code';$data=Join-Path $out 'data';$session=Join-Path $data 'data/interconnect/phone'
$runtime=Join-Path $install 'companions/interconnect/runtime';[void][IO.Directory]::CreateDirectory($runtime);[void][IO.Directory]::CreateDirectory($session)
Copy-Item -LiteralPath $NodePath -Destination (Join-Path $runtime 'node.exe')
function Get-MagicWin32Root {$install}
$sid=[Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$windowsSession=[Diagnostics.Process]::GetCurrentProcess().SessionId
$record=Join-Path $out 'registration.json'
@{protocol='Magic.Install/1';ownerSid=$sid;state='installed';packageFamily='MagicCommunity.Unpackaged';dataRoot=$data}|ConvertTo-Json|Set-Content -LiteralPath $record -Encoding UTF8
$key='a'*64
$protected=[Security.Cryptography.ProtectedData]::Protect([Text.Encoding]::UTF8.GetBytes($key),[Text.Encoding]::UTF8.GetBytes('MagicCalendarLab-v2-CurrentUser'),[Security.Cryptography.DataProtectionScope]::CurrentUser)
$sealed=[Convert]::ToBase64String($protected)
$scriptFile=Join-Path $out 'receiver-fixture.mjs'
$script=@'
import http from 'node:http';import fs from 'node:fs';import path from 'node:path';
const directory=process.argv[2],sealed=process.argv[3];
const server=http.createServer((req,res)=>{
 if(req.headers['x-interconnect-native']!=='a'.repeat(64)||req.url!=='/settings/action'||req.method!=='POST'){res.writeHead(403);res.end();return;}
 let data='';req.on('data',b=>data+=b);req.on('end',()=>{
  if(JSON.parse(data).action!=='stop'){res.writeHead(400);res.end();return;}
  const status=Number(fs.readFileSync(path.join(directory,'simulate-status'),'utf8'));
  if(status!==200){res.writeHead(status,status===302?{Location:'/rejected'}:{});res.end('{}');return;}
  fs.writeFileSync(path.join(directory,'stopped.txt'),'authenticated stop');
  res.writeHead(200,{'Content-Type':'application/json'});res.end('{}');
  setTimeout(()=>server.close(()=>process.exit(0)),30);
 });
});
const request=path.join(directory,'control-request.json');
let exiting=false;
fs.watch(directory,(_event,name)=>{
 if(name!=='control-request.json'||exiting||!fs.existsSync(request))return;
 if(!JSON.parse(fs.readFileSync(request,'utf8')).protected)return;
 exiting=true;
 fs.writeFileSync(path.join(directory,'local-stop.txt'),'envelope received');
 setTimeout(()=>process.exit(0),160);
});
server.listen(0,'127.0.0.1',()=>{
 fs.writeFileSync(path.join(directory,'receiver.pid'),String(process.pid));
 fs.writeFileSync(path.join(directory,'topdrop-native.json'),JSON.stringify({url:'http://127.0.0.1:'+server.address().port,protected:sealed}));
});
'@
[IO.File]::WriteAllText($scriptFile,$script)
$child=$null;$unrelated=$null
try{
    $child=Start-Process -FilePath (Join-Path $runtime 'node.exe') -ArgumentList @(('"'+$scriptFile+'"'),('"'+$session+'"'),$sealed) -WindowStyle Hidden -PassThru
    $unrelated=Start-Process -FilePath $NodePath -ArgumentList @('-e','"setInterval(()=>{},1000)"') -WindowStyle Hidden -PassThru
    $end=[DateTime]::UtcNow.AddSeconds(10)
    while(!(Test-Path -LiteralPath (Join-Path $session 'topdrop-native.json'))){if($child.HasExited-or[DateTime]::UtcNow-gt$end){throw 'Owned receiver fixture failed to start'};Start-Sleep -Milliseconds 50}
    $identity=[MagicCommunity.Setup.InstallNative]::ReadProcess($child.Id)
    Check 'Exact bundled receiver image is recognized' (Test-MagicInstalledReceiverPath $identity.Path)
    Check 'A similarly named installation directory is excluded' (!(Test-MagicInstalledReceiverPath ($install+'Other\companions\interconnect\runtime\node.exe')))
    Check 'System or unrelated bundled Node is excluded' (!(Test-MagicInstalledReceiverPath $NodePath))
    $found=@(Get-MagicInstalledReceivers -CurrentSession)
    Check 'Only the owned copied receiver is selected' ($found.Count-eq1-and$found[0].Id-eq$child.Id)
    Reject 'A nested runtime file lock blocks replacement before copying' {Assert-MagicInstalledFilesFree -Uninstall}
    & {
        $script:called=0
        function Get-MagicInstalledProcesses {param([switch]$CurrentSession) @()}
        function Request-MagicInstalledReceiverExit {param($Sid,$Session) $script:called++}
        Request-MagicInstalledUserExit
        Check 'An already exited main process still performs receiver cleanup' ($script:called-eq1)
    }
    $wrong=[MagicCommunity.Setup.InstallNative]::ReadProcess($child.Id);$wrong.Created++
    Reject 'A changed process identity cannot receive the exit request' {Request-MagicReceiverExit $wrong $session}
    # Auth failures, redirects and malformed DPAPI records must never turn
    # into a Stop request, even if a usable local control key also exists.
    $keyFile=Join-Path $session 'control-key.dpapi'
    $request=Join-Path $session 'control-request.json'
    $statusFile=Join-Path $session 'simulate-status'
    $entropy=[Text.Encoding]::UTF8.GetBytes('MagicCalendarLab-v2-CurrentUser')
    $scope=[Security.Cryptography.DataProtectionScope]::CurrentUser
    $localNonce='b'*64
    $secret=[Convert]::ToBase64String([Security.Cryptography.ProtectedData]::Protect([Text.Encoding]::UTF8.GetBytes($localNonce),$entropy,$scope))
    [IO.File]::WriteAllText($keyFile,$secret)
    foreach($code in @(403,302)){
        [IO.File]::WriteAllText($statusFile,[string]$code)
        Reject "Refuse status $code" {Request-MagicReceiverExit $identity $session}
        Check "No local Stop for status $code" (!(Test-Path -LiteralPath $request) -and !$child.HasExited)
    }
    [IO.File]::WriteAllText($statusFile,'500')
    [IO.File]::WriteAllText($keyFile,'bad')
    Reject 'A damaged legacy control record fails closed' {Request-MagicReceiverExit $identity $session}
    Check 'A rejected control action keeps the receiver and files intact' (!(Test-Path -LiteralPath $request) -and !$child.HasExited)
    [IO.File]::WriteAllText($statusFile,'200')
    $script:MagicReceiverLocalStop=$false
    Request-MagicInstalledReceiverExit -Sid $sid -Session $windowsSession -Registration $record
    Check 'Same-user receiver exits through its authenticated API' ($child.WaitForExit(5000)-and[IO.File]::ReadAllText((Join-Path $session 'stopped.txt'))-ceq'authenticated stop')
    Check 'The unrelated Node process remains running' (!$unrelated.HasExited)
    Check 'No installed receiver remains in the fixture' (@(Get-MagicInstalledReceivers -CurrentSession).Count-eq0)
    Assert-MagicInstalledFilesFree -Uninstall
    Check 'Nested file lock check clears after normal receiver exit' $true
    Check 'Normal stop used no fallback' (!$script:MagicReceiverLocalStop -and !(Test-Path -LiteralPath $request))
    $child.Dispose()
    # Simulate r6 after its LAN listener has closed. Its local HTTP server
    # still authenticates the request but fails before it schedules Stop.
    $session=Join-Path $data 'data/interconnect-r4/phone'
    [void][IO.Directory]::CreateDirectory($session)
    [IO.File]::WriteAllText((Join-Path $session 'simulate-status'),'500')
    [IO.File]::WriteAllText((Join-Path $session 'control-key.dpapi'),$secret)
    $request=Join-Path $session 'control-request.json'
    $child=Start-Process -FilePath (Join-Path $runtime 'node.exe') -ArgumentList @(('"'+$scriptFile+'"'),('"'+$session+'"'),$sealed) -WindowStyle Hidden -PassThru
    $end=[DateTime]::UtcNow.AddSeconds(10)
    while(!(Test-Path -LiteralPath (Join-Path $session 'topdrop-native.json'))){if($child.HasExited-or[DateTime]::UtcNow-gt$end){throw 'Offline receiver did not start'};Start-Sleep -Milliseconds 50}
    Request-MagicInstalledReceiverExit -Sid $sid -Session $windowsSession -Registration $record
    Check 'Offline r6 status 500 recovered and process exited' ($script:MagicReceiverLocalStop -and $child.HasExited -and (Test-Path -LiteralPath (Join-Path $session 'local-stop.txt')))
    $raw=[IO.File]::ReadAllText($request)
    Check 'No plaintext in the local control envelope' (!$raw.Contains($localNonce) -and !$raw.Contains('"Stop"'))
    $envelope=$raw|ConvertFrom-Json
    $plain=[Security.Cryptography.ProtectedData]::Unprotect([Convert]::FromBase64String($envelope.protected),$entropy,$scope)
    $decoded=[Text.Encoding]::UTF8.GetString($plain)|ConvertFrom-Json
    Check 'Only Stop with the independent receiver nonce and a request ID' ($decoded.action -ceq 'Stop' -and $decoded.nonce -ceq $localNonce -and [guid]$decoded.requestId -ne [guid]::Empty)
    Request-MagicInstalledReceiverExit -Sid $sid -Session $windowsSession -Registration $record
    Check 'Repeated installer preflight is safe after recovery' (@(Get-MagicInstalledReceivers -CurrentSession).Count-eq0 -and !$unrelated.HasExited)
    Assert-MagicInstalledFilesFree -Uninstall
    Check 'Recovered receiver released the old runtime' $true
    $result=@{allPass=$true;offlineRecovery=$true;coreSha256=(Get-FileHash -LiteralPath (Join-Path $repo 'tools/distribution/Win32Install.Core.ps1')).Hash;count=$checks.Count;checks=$checks;hostVersion=$PSVersionTable.PSVersion.ToString();installed=$false;realDesktopStopped=$false;userDataChanged=$false;scope='Only copied Node and synthetic processes under owned artifacts; no real receiver or user installation was stopped.'}
    $result|ConvertTo-Json -Depth 4|Set-Content -LiteralPath (Join-Path $out 'report.json') -Encoding UTF8
    $result|ConvertTo-Json -Depth 4
}finally{
    # These are handles to the two processes created immediately above, never
    # a name-wide shutdown or a process selected from a user's installation.
    foreach($process in @($child,$unrelated)){if($process){if(!$process.HasExited){$process.Kill();[void]$process.WaitForExit(5000)};$process.Dispose()}}
}
