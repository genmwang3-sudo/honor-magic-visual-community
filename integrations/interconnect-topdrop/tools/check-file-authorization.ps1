param([Parameter(Mandatory)][string]$OutputDirectory)
$ErrorActionPreference='Stop'
$repo=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
. (Join-Path $repo 'tools/workspace/Workspace.ps1')
$context=Get-MagicWorkspaceContext $repo
if($context.Line -ne 'interconnect'){throw 'Run only in the interconnect worktree.'}
$out=[IO.Path]::GetFullPath($OutputDirectory)
if(-not(Test-MagicWorkspaceOutput -CheckoutRoot $repo -OutputDirectory $out)){throw 'Use a real output directory inside this line build area.'}
if(Test-Path -LiteralPath $out){throw 'Use a new output directory; existing evidence is preserved.'}
$null=Set-MagicWorkspaceEnvironment $context
[void][IO.Directory]::CreateDirectory($out)
$phone=Join-Path $repo 'integrations/interconnect-topdrop/phone/android'
$tests=Join-Path $repo 'integrations/interconnect-topdrop/tests/file-authorization'
$before=@{}
Get-ChildItem -LiteralPath $phone -Filter '*.java' -File | ForEach-Object {$before[$_.Name]=(Get-FileHash -LiteralPath $_.FullName).Hash}
& (Join-Path $context.Tools 'python/python.exe') -B (Join-Path $tests 'prepare.py') --repo $repo --output $out *> (Join-Path $out 'prepare.log')
if($LASTEXITCODE){throw 'Production extraction failed; inspect prepare.log.'}
$generated=Join-Path $out 'generated'
$classes=Join-Path $out 'classes'
[void][IO.Directory]::CreateDirectory($classes)
$java=Join-Path $context.Tools 'jdk/bin/java.exe'
$javac=Join-Path $context.Tools 'jdk/bin/javac.exe'
$inputs=@(Get-ChildItem -LiteralPath $generated -Filter '*.java' -File -Recurse | Select-Object -ExpandProperty FullName)
$inputs+=Join-Path $tests 'FileAuthorizationChecks.java'
& $javac --release 17 -proc:none -encoding UTF-8 -d $classes @inputs *> (Join-Path $out 'javac.log')
if($LASTEXITCODE){throw 'File authorization component compile failed; inspect javac.log.'}
& $java ('-Dfixture.root='+(Join-Path $out 'owned-data')) -cp $classes lab.magiccalendar.FileAuthorizationChecks *> (Join-Path $out 'checks.json')
if($LASTEXITCODE){throw 'File authorization checks failed; inspect checks.json.'}
& (Join-Path $PSScriptRoot 'check-android-source.ps1') -Sdk (Join-Path $context.Tools 'android-sdk') -JavaHome (Join-Path $context.Tools 'jdk') *> (Join-Path $out 'android-analysis.log')
if($LASTEXITCODE){throw 'Full Android source analysis failed.'}
$after=@{}
Get-ChildItem -LiteralPath $phone -Filter '*.java' -File | ForEach-Object {$after[$_.Name]=(Get-FileHash -LiteralPath $_.FullName).Hash}
if($before.Count -ne $after.Count){throw 'Android source set changed during check; rerun in a new output directory.'}
foreach($key in $before.Keys){if($before[$key] -cne $after[$key]){throw "Source changed during check: $key. Rerun after edits finish."}}
$checks=Get-Content -LiteralPath (Join-Path $out 'checks.json') -Raw | ConvertFrom-Json
$owned=@((Join-Path $PSScriptRoot 'check-file-authorization.ps1'))+@(Get-ChildItem -LiteralPath $tests -File | Select-Object -ExpandProperty FullName)
$receipt=[ordered]@{allPass=$checks.allPass;count=$checks.count;checks=$checks;scope='Actual FileEngine/FileStreamClient and verbatim SyncEngine/PrivateStore authorization methods; fake Android, HTTPS and encrypted-file boundaries';androidSourcesAnalyzed=$before.Count;androidSourceSha256=$before;sourceUnchanged=$true;networkSocketsOpened=$false;deviceAccessed=$false;apkBuilt=$false;productBuilt=$false;ownedSources=@($owned|ForEach-Object{@{path=[IO.Path]::GetRelativePath($repo,$_);sha256=(Get-FileHash -LiteralPath $_).Hash}});extractions=(Get-Content -LiteralPath (Join-Path $out 'extractions.json') -Raw|ConvertFrom-Json)}
$receipt|ConvertTo-Json -Depth 12|Set-Content -LiteralPath (Join-Path $out 'receipt.json') -Encoding utf8
[pscustomobject]$receipt|Select-Object allPass,count,androidSourcesAnalyzed,sourceUnchanged,apkBuilt|ConvertTo-Json -Compress
