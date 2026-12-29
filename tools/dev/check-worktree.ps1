param([switch]$Browser,[switch]$BuildOnly,[string]$OutputDirectory,[ValidateSet('Original837','Retest20261205')][string]$FollowupProfile='Original837',[string]$FollowupOutputDirectory)
if($BuildOnly -and $Browser){throw "BuildOnly cannot run browser checks."}
$ErrorActionPreference='Stop'
$root=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$runId=(Get-Date -Format 'yyyyMMdd-HHmmss')+'-'+[guid]::NewGuid().ToString('N').Substring(0,8)
$output=if($OutputDirectory){[IO.Path]::GetFullPath($OutputDirectory)}else{Join-Path $root ('artifacts/check-'+$runId)}
$unifiedOutputAllowed=$false
$workspaceHelper=Join-Path $PSScriptRoot '../workspace/Workspace.ps1'
if(Test-Path -LiteralPath $workspaceHelper){. $workspaceHelper;$unifiedOutputAllowed=Test-MagicWorkspaceOutput -CheckoutRoot $root -OutputDirectory $output}
if((-not $output.StartsWith((Join-Path $root 'artifacts')+'\',[StringComparison]::OrdinalIgnoreCase) -and -not $unifiedOutputAllowed) -or (Test-Path -LiteralPath $output)){throw 'Use a new worktree artifacts directory or its own ordinary unified build area.'}
$followup=$null;$followupBuildArguments=@()
if($FollowupProfile -ceq 'Retest20261205'){
    if($Browser -or $BuildOnly){throw 'Retest20261205 requires all six owned standard checks.'}
    . (Join-Path $PSScriptRoot 'v079r1-followup-profile.ps1')
    $followup=Assert-MagicR1FollowupProfile -ProjectRoot $root -OutputDirectory $FollowupOutputDirectory -ExpectedHead ((& git --no-optional-locks -C $root rev-parse HEAD).Trim())
    if($output -cne (Join-Path $followup.output 'managed')){throw 'Use the exact follow-up managed output.'}
    $followupBuildArguments=Get-MagicR1FollowupDotnetArguments $followup (Join-Path $root 'src/MagicCommunity/MagicCommunity.csproj')
}
[void][IO.Directory]::CreateDirectory($output)
$env:DOTNET_ROOT=Join-Path $root 'tools/dotnet';$env:DOTNET_ROOT_X64=$env:DOTNET_ROOT
$env:DOTNET_CLI_HOME=Join-Path $root 'tools/dotnet-home';$env:DOTNET_CLI_TELEMETRY_OPTOUT='1';$env:DOTNET_NOLOGO='1';$env:DOTNET_SKIP_FIRST_TIME_EXPERIENCE='1'
$env:NUGET_PACKAGES=Join-Path $root 'tools/nuget-packages'
if($followup){Set-MagicR1FollowupEnvironment $followup}
$dotnet=Join-Path $env:DOTNET_ROOT 'dotnet.exe'
if(-not(Test-Path -LiteralPath $dotnet)){throw 'Run tools/dev/setup-worktree.ps1 first.'}
function Run-Check([string]$name,[string]$program,[string[]]$arguments){
    $text=& $program @arguments 2>&1
    $code=$LASTEXITCODE
    $text|Out-File -LiteralPath (Join-Path $output ($name+'.log')) -Encoding UTF8
    if($code -ne 0){throw ($name+' failed with exit code '+$code+'; see '+$output)}
}
$oldLocation=Get-Location
try{
    Set-Location -LiteralPath $root
    Run-Check 'desktop-build' 'node' @('widgets/desktop/build.mjs')
    $project=Join-Path $root 'src/MagicCommunity/MagicCommunity.csproj'
    Run-Check 'restore' $dotnet (@('restore',$project,'--ignore-failed-sources','--nologo')+$followupBuildArguments)
    $app=Join-Path $output 'app'
    Run-Check 'publish' $dotnet (@('publish',$project,'--no-restore','-c','Release','--self-contained','false','-o',$app,'--nologo')+$followupBuildArguments)
    $tests=if($BuildOnly){@()}else{@('self-test','desktop-card-test','custom-card-test','desktop-refresh-test','desktop-group-test','clipboard-move-data-test')}
    $results=@()
    foreach($test in $tests){
        $report=Join-Path $output ($test+'.json')
        Run-Check $test $dotnet @((Join-Path $app 'MagicCommunity.dll'),'--root',$root,('--'+$test),'--report',$report)
        $result=Get-Content -LiteralPath $report -Raw -Encoding UTF8|ConvertFrom-Json
        if($result.allPass -ne $true){throw ($test+' did not report allPass.')}
        $results+=@{name=$test;allPass=$true;report=$report}
    }
    if($Browser){
        foreach($script in @('test_card_management64.mjs','test_card_grid65.mjs')){
            Run-Check $script 'node' @((Join-Path $root ('tools/review/'+$script)))
            $results+=@{name=$script;allPass=$true;scope='Isolated Edge with mocked native bridge'}
        }
    }
    $branch=& git branch --show-current;$commit=& git rev-parse HEAD
    $summary=@{allPass=$true;root=$root;branch=$branch;commit=$commit;tests=$results;browser=[bool]$Browser;buildOnly=[bool]$BuildOnly;output=$output;scope=$(if($BuildOnly){'Source build only; no tests or desktop processes executed.'}else{'Source build and owned fixtures only; no live desktop, startup, clipboard or user-state acceptance.'})}
    $summary|ConvertTo-Json -Depth 6|Set-Content -LiteralPath (Join-Path $output 'summary.json') -Encoding UTF8
    $summary|ConvertTo-Json -Depth 6
}finally{Set-Location $oldLocation}
