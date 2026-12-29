function Assert-MagicWindowMotionR1Payload {
    [CmdletBinding()]
    param([Parameter(Mandatory)][string]$PayloadDirectory,[Parameter(Mandatory)][string]$SourceRoot,[switch]$Required)
    $payload=[IO.Path]::GetFullPath($PayloadDirectory).TrimEnd('\','/')
    $source=[IO.Path]::GetFullPath($SourceRoot).TrimEnd('\','/')
    $names=@('MagicWindowMotionR1.dll','MagicMotionR1Target.exe','window-motion-r1.json')
    $present=@($names|Where-Object{Test-Path -LiteralPath (Join-Path $payload $_)})
    if(-not $present.Count){if($Required){throw 'The r1 candidate requires its complete motion production payload.'};return [pscustomobject]@{included=$false}}
    if($present.Count -ne $names.Count){throw 'Incomplete r1 motion payload: module, owned target and production build receipt are required together.'}
    foreach($name in $names){if(-not(Test-Path -LiteralPath (Join-Path $payload $name) -PathType Leaf)){throw ('Not an r1 component file: '+$name)}}
    $receiptPath=Join-Path $payload 'window-motion-r1.json'
    $receipt=Get-Content -LiteralPath $receiptPath -Raw -Encoding UTF8|ConvertFrom-Json
    if($receipt.schemaVersion -ne 1 -or $receipt.protocol -cne 'Magic.WindowMotion.R1/1'){throw 'Unknown r1 motion production receipt.'}
    foreach($flag in @('defaultEnabled','fixturePolicyOverrideCompiled','thirdPartyEnabled','administratorEnabled')){
        if($receipt.$flag -isnot [bool] -or $receipt.$flag){throw ('Unsupported r1 motion capability/default: '+$flag)}
    }
    if((@($receipt.supportedOperations) -join ',') -cne 'minimize' -or $receipt.earlyRestore -cne 'fixture-only'){
        throw 'The r1 payload must retain the minimize-only production contract.'
    }
    if(-not $receipt.root -or -not [IO.Path]::IsPathRooted([string]$receipt.root) -or
       [IO.Path]::GetFullPath([string]$receipt.root).TrimEnd('\','/') -ine $source){throw 'r1 motion components were not built in this source checkout.'}
    $head=& git --no-optional-locks -C $source rev-parse HEAD
    if($LASTEXITCODE -ne 0 -or -not $head){throw 'Cannot identify the packaging source commit.'}
    $head=$head.Trim()
    if($receipt.commit -cne $head){throw 'Rebuild r1 motion components from the exact packaging commit.'}
    $inputs=@('src/window-motion-r1/protocol.h','src/window-motion-r1/hook.cpp','src/window-motion-r1/owned-target.cpp','tools/dev/build-window-motion-r1.ps1','src/MagicCommunity/app.manifest')
    if(@($receipt.sourceFiles).Count -ne $inputs.Count){throw 'Incomplete r1 component source manifest.'}
    foreach($relative in $inputs){
        $entry=@($receipt.sourceFiles|Where-Object path -ceq $relative)
        if($entry.Count -ne 1 -or $entry[0].sha256 -cne (Get-FileHash -LiteralPath (Join-Path $source $relative) -Algorithm SHA256).Hash){
            throw ('r1 component source differs from its build receipt: '+$relative)
        }
    }
    & git --no-optional-locks -C $source diff --quiet HEAD -- $inputs
    if($LASTEXITCODE -ne 0){throw 'Commit r1 component source changes before packaging.'}
    if(@($receipt.files).Count -ne 2){throw 'Unexpected r1 component binary manifest.'}
    $verified=@()
    foreach($name in $names[0..1]){
        $entry=@($receipt.files|Where-Object name -ceq $name)
        $file=Get-Item -LiteralPath (Join-Path $payload $name)
        $sha=(Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
        if($entry.Count -ne 1 -or $entry[0].bytes -ne $file.Length -or $entry[0].sha256 -cne $sha){
            throw ('r1 component bytes differ from the production receipt: '+$name)
        }
        $verified+=@{name=$name;bytes=$file.Length;sha256=$sha}
    }
    return [pscustomobject]@{included=$true;sourceCommit=$head;defaultEnabled=$false;fixturePolicyOverrideCompiled=$false;
        supportedOperations=@('minimize');earlyRestore='fixture-only';thirdPartyEnabled=$false;administratorEnabled=$false;
        manifestSha256=(Get-FileHash -LiteralPath $receiptPath -Algorithm SHA256).Hash;files=$verified}
}