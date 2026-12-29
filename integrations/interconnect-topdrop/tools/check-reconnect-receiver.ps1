param([string]$OutputDirectory)
$ErrorActionPreference='Stop'
$repo=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
. (Join-Path $repo 'tools/workspace/Workspace.ps1')
$ctx=Get-MagicWorkspaceContext $repo;$null=Set-MagicWorkspaceEnvironment $ctx
if(!$OutputDirectory){$OutputDirectory=Join-Path $ctx.Build ('artifacts/receiver-reconnect-'+(Get-Date -Format 'yyyyMMdd-HHmmss')+'-'+[guid]::NewGuid().ToString('N').Substring(0,6))}
if((Test-Path -LiteralPath $OutputDirectory)-or!(Test-MagicWorkspaceOutput -CheckoutRoot $repo -OutputDirectory $OutputDirectory)){throw 'Use a new ordinary directory under this line build area'}
[IO.Directory]::CreateDirectory($OutputDirectory)|Out-Null
$receiver=Join-Path $repo 'integrations/interconnect-topdrop/receiver'
$env:MAGIC_TEST_ARTIFACTS=Join-Path $OutputDirectory 'node-fixtures';$env:PWSH_PATH=Join-Path $ctx.Tools 'pwsh/pwsh.exe'
& (Join-Path $receiver 'make-test-certificate.ps1') *> (Join-Path $OutputDirectory 'certificate.log')
$tests=@('reconnect.test.mjs','device-server.test.mjs','file-stream.test.mjs','file-transfer.test.mjs','download-destination.test.mjs','agenda.test.mjs','panel.test.mjs','probe.test.mjs')|ForEach-Object {Join-Path $receiver $_}
$tests+=Join-Path $repo 'integrations/interconnect-topdrop/tests/topdrop.test.mjs'
& (Join-Path $ctx.Tools 'node/node.exe') --test @tests *> (Join-Path $OutputDirectory 'node.log')
if($LASTEXITCODE){Get-Content -LiteralPath (Join-Path $OutputDirectory 'node.log') -Tail 25;throw 'Receiver component regression failed'}
$frozen=Join-Path $OutputDirectory 'frozen-r5-topdrop.mjs'
$old=& git --no-optional-locks -C $repo show 'd2a96b3:integrations/interconnect-topdrop/receiver/topdrop.mjs'
if($LASTEXITCODE){throw 'Cannot read frozen r5 control source'}
[IO.File]::WriteAllText($frozen,($old-join"`n"),[Text.UTF8Encoding]::new($false))
$control=Join-Path $repo 'integrations/interconnect-topdrop/tests/reconnect-control.mjs'
& (Join-Path $ctx.Tools 'node/node.exe') $control $frozen frozen *> (Join-Path $OutputDirectory 'frozen-control.json')
if($LASTEXITCODE){throw 'Frozen r5 did not reproduce the established defects'}
& (Join-Path $ctx.Tools 'node/node.exe') $control (Join-Path $receiver 'topdrop.mjs') current *> (Join-Path $OutputDirectory 'current-control.json')
if($LASTEXITCODE){throw 'Current broker failed the same control entry points'}
. (Join-Path $receiver 'receiver-identity.ps1')
$identity=Join-Path $OutputDirectory 'identity-fixture';[IO.Directory]::CreateDirectory($identity)|Out-Null
$clock=[DateTimeOffset]::UtcNow;$checks=[ordered]@{}
$first=Update-InterconnectCertificate -Directory $identity -HostAddress '192.168.10.2' -Now $clock
$keyFile=Join-Path $identity 'server-key.dpapi';$certFile=Join-Path $identity 'server-cert.pem'
$keyHash=(Get-FileHash -LiteralPath $keyFile).Hash;$certHash=(Get-FileHash -LiteralPath $certFile).Hash
$again=Update-InterconnectCertificate -Directory $identity -HostAddress '192.168.20.5' -Now $clock.AddDays(2)
$checks['Address changes preserve existing valid certificate and protected key']=!$again.renewed-and(Get-FileHash -LiteralPath $certFile).Hash-eq$certHash-and(Get-FileHash -LiteralPath $keyFile).Hash-eq$keyHash
$renewed=Update-InterconnectCertificate -Directory $identity -HostAddress '192.168.20.5' -Now $clock.AddDays(90)
$checks['Certificate renewal preserves SPKI and protected key']=$renewed.renewed-and$renewed.peerId-eq$first.peerId-and(Get-FileHash -LiteralPath $keyFile).Hash-eq$keyHash
$checks['Renewal changes certificate bytes']=(Get-FileHash -LiteralPath $certFile).Hash-ne$certHash
$broken=Join-Path $OutputDirectory 'incomplete-owned-identity';[IO.Directory]::CreateDirectory($broken)|Out-Null
[IO.File]::WriteAllText((Join-Path $broken 'pairing-state-v2.json'),'{}')
$rejected=$false;try{Update-InterconnectCertificate -Directory $broken -HostAddress '192.168.10.2'|Out-Null}catch{$rejected=$true}
$checks['Missing paired private key is not silently replaced']=$rejected-and!(Test-Path -LiteralPath (Join-Path $broken 'server-key.dpapi'))
$checks['Existing key and certificate must agree']=$false
$other=Join-Path $OutputDirectory 'other-owned-identity';[IO.Directory]::CreateDirectory($other)|Out-Null
$null=Update-InterconnectCertificate -Directory $other -HostAddress '192.168.10.3'
Copy-Item -LiteralPath (Join-Path $other 'server-cert.pem') -Destination $certFile
try{Update-InterconnectCertificate -Directory $identity -HostAddress '192.168.10.2'|Out-Null}catch{$checks['Existing key and certificate must agree']=$true}
if($checks.Values-contains$false){throw ('Identity checks failed: '+($checks|ConvertTo-Json -Compress))}
$nodeLog=Get-Content -LiteralPath (Join-Path $OutputDirectory 'node.log') -Raw
$match=[regex]::Match($nodeLog,'(?m)^# pass (\d+)');if(!$match.Success){throw 'Missing Node test result'}
$files=@('peer-identity.mjs','receiver-network.mjs','receiver-identity.ps1','renew-identity.ps1','start-lab-v2.ps1','topdrop.mjs','device-server.mjs','native-settings.mjs','receiver-cli.mjs','reconnect.test.mjs')
$receipt=[ordered]@{allPass=$true;nodeTests=[int]$match.Groups[1].Value;identityChecks=$checks;frozenR5Control=(Get-Content -LiteralPath (Join-Path $OutputDirectory 'frozen-control.json') -Raw|ConvertFrom-Json);currentControl=(Get-Content -LiteralPath (Join-Path $OutputDirectory 'current-control.json') -Raw|ConvertFrom-Json);productBuilt=$false;realNetworkChanged=$false;phoneAccessed=$false;trustStoreChanged=$false;scope='Owned loopback TLS, fake clock, exact production receiver APIs and private generated identity fixtures';sources=@($files|ForEach-Object {@{path=$_;sha256=(Get-FileHash -LiteralPath (Join-Path $receiver $_)).Hash}})}
$receipt|ConvertTo-Json -Depth 5|Set-Content -LiteralPath (Join-Path $OutputDirectory 'receipt.json') -Encoding utf8
[pscustomobject]$receipt|Select-Object allPass,nodeTests,scope|ConvertTo-Json
