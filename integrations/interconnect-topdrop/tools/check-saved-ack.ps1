param([Parameter(Mandatory)][string]$OutputDirectory)
$ErrorActionPreference='Stop'
$repo=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
. (Join-Path $repo 'tools/workspace/Workspace.ps1')
$context=Get-MagicWorkspaceContext $repo
if($context.Line -ne 'interconnect'){throw 'Run only in the interconnect worktree.'}
$out=[IO.Path]::GetFullPath($OutputDirectory)
if((Test-Path -LiteralPath $out)-or!(Test-MagicWorkspaceOutput -CheckoutRoot $repo -OutputDirectory $out)){throw 'Use a new ordinary directory under this line build area.'}
$null=Set-MagicWorkspaceEnvironment $context
[void][IO.Directory]::CreateDirectory($out)
$android=Join-Path $repo 'integrations/interconnect-topdrop/phone/android'
$tests=Join-Path $repo 'integrations/interconnect-topdrop/tests/saved-ack'
$python=Join-Path $context.Tools 'python/python.exe'
$javaHome=Join-Path $context.Tools 'jdk'
$before=@{}
Get-ChildItem -LiteralPath $android -Filter '*.java' -File | ForEach-Object{$before[$_.Name]=(Get-FileHash -LiteralPath $_.FullName).Hash}
& $python -B (Join-Path $tests 'check.py') --output (Join-Path $out 'phone') --java-home $javaHome *> (Join-Path $out 'phone.log')
if($LASTEXITCODE){throw 'Actual receive checks failed; inspect phone.log.'}
# Compile the same owned boundary fixture with the exact pre-fix production Service.
$base='3528b513d33ac004310cab32f0661f2b0a3ca9db'
$old=& git --no-optional-locks -C $repo show ($base+':integrations/interconnect-topdrop/phone/android/TopReceiveService.java')
if($LASTEXITCODE){throw 'Could not read pre-fix phone control.'}
$controlFolder=Join-Path $out 'control-source'
[void][IO.Directory]::CreateDirectory($controlFolder)
$control=Join-Path $controlFolder 'TopReceiveService.java'
[IO.File]::WriteAllText($control,($old -join [char]10)+[char]10,[Text.UTF8Encoding]::new($false))
& $python -B (Join-Path $tests 'check.py') --output (Join-Path $out 'control-phone') --java-home $javaHome --control-source $control *> (Join-Path $out 'control-phone.log')
if($LASTEXITCODE){throw 'Pre-fix component control failed unexpectedly.'}
$oldResult=Get-Content -LiteralPath (Join-Path $out 'control-phone/checks.json') -Raw|ConvertFrom-Json
if($oldResult.published -ne 1 -or $oldResult.savedRequests -ne 1 -or $oldResult.failedRequests -ne 1 -or $oldResult.phoneStatus -notlike '*接收未完成*'){throw 'Pre-fix control did not reproduce the established defect.'}
$env:MAGIC_TEST_ARTIFACTS=Join-Path $out 'node-fixtures'
& (Join-Path $context.Tools 'node/node.exe') --test (Join-Path $tests 'broker.test.mjs') (Join-Path $tests 'panel.test.mjs') (Join-Path $repo 'integrations/interconnect-topdrop/tests/topdrop.test.mjs') *> (Join-Path $out 'node.log')
if($LASTEXITCODE){throw 'Saved receipt broker/panel or existing protocol regression failed.'}
& $python -B (Join-Path $repo 'integrations/interconnect-topdrop/tests/phone-receive-lifecycle/check.py') --output (Join-Path $out 'lifecycle') --java-home $javaHome *> (Join-Path $out 'lifecycle.log')
if($LASTEXITCODE){throw 'Existing phone lifecycle entry regression failed.'}
& (Join-Path $PSScriptRoot 'check-android-source.ps1') -Sdk (Join-Path $context.Tools 'android-sdk') -JavaHome $javaHome *> (Join-Path $out 'android-analysis.log')
if($LASTEXITCODE){throw 'Full Android parse/type analysis failed.'}
$after=@{}
Get-ChildItem -LiteralPath $android -Filter '*.java' -File | ForEach-Object{$after[$_.Name]=(Get-FileHash -LiteralPath $_.FullName).Hash}
if($after.Count -ne $before.Count){throw 'Android source set changed while checking.'}
foreach($key in $before.Keys){if($before[$key] -cne $after[$key]){throw "Android source drift: $key"}}
$phone=Get-Content -LiteralPath (Join-Path $out 'phone/checks.json') -Raw|ConvertFrom-Json
$life=Get-Content -LiteralPath (Join-Path $out 'lifecycle/checks.log') -Raw|ConvertFrom-Json
$node=[regex]::Match((Get-Content -LiteralPath (Join-Path $out 'node.log') -Raw),'(?m)^# pass (\d+)')
if(!$node.Success){throw 'Missing Node test count.'}
$paths=@('integrations/interconnect-topdrop/phone/android/TopReceiveService.java','integrations/interconnect-topdrop/receiver/topdrop.mjs','integrations/interconnect-topdrop/receiver/panel/panel.js','integrations/interconnect-topdrop/tests/topdrop.test.mjs','integrations/interconnect-topdrop/tools/check-saved-ack.ps1')
$paths+=Get-ChildItem -LiteralPath $tests -File|ForEach-Object{[IO.Path]::GetRelativePath($repo,$_.FullName)}
$sources=@($paths|ForEach-Object{@{path=$_;sha256=(Get-FileHash -LiteralPath (Join-Path $repo $_)).Hash}})
$receipt=[ordered]@{allPass=($phone.allPass-and$life.allPass);phone=$phone;nodeTests=[int]$node.Groups[1].Value;lifecycle=$life;preFixControl=@{base=$base;sourceSha256=(Get-FileHash -LiteralPath $control).Hash;result=$oldResult};androidSourceCount=$before.Count;androidSourceSha256=$before;sourceUnchanged=$true;sourceSha256=$sources;productBuilt=$false;apkBuilt=$false;phoneAccessed=$false;realServiceStarted=$false;ownedLoopbackUsed=$true;scope='Actual receive publication/receipt pipeline, actual broker APIs and panel result rendering, fake clock/storage/transport and existing protocol/lifecycle regressions'}
$receipt|ConvertTo-Json -Depth 12|Set-Content -LiteralPath (Join-Path $out 'receipt.json') -Encoding utf8
[pscustomobject]@{allPass=$receipt.allPass;phoneChecks=$phone.checks;nodeTests=$receipt.nodeTests;lifecycleChecks=$life.checks;androidSources=$before.Count;apkBuilt=$false}|ConvertTo-Json -Compress
