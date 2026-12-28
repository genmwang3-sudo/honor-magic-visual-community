# These functions are build-time only. Runtime paths are derived from installed product code.
function Get-MagicInterconnectPlan([string]$SourceRoot,[string]$Component,[string]$HostDirectory,[string]$AndroidApk) {
    $module=Join-Path $SourceRoot 'integrations/interconnect-topdrop'
    $lock=Get-Content -Raw -LiteralPath (Join-Path $module 'stage-a.lock.json') -Encoding UTF8 | ConvertFrom-Json
    if($lock.format -cne 'Magic.Interconnect.Managed/1'){throw 'Unexpected managed receiver lock'}
    $rows=[Collections.Generic.List[object]]::new()
    foreach($file in $lock.files){
        $inputFile=if($file.input -ceq 'android' -and $AndroidApk){$AndroidApk}else{Join-Path $Component $file.path}
        if($file.input -ceq 'android' -and !(Test-Path -LiteralPath $inputFile -PathType Leaf)){
            throw 'Provide the matching signed offline Android component with -InterconnectAndroidApk.'
        }
        if((Get-FileHash -LiteralPath $inputFile).Hash -cne $file.sha256){throw ('Offline input mismatch: '+$file.path)}
        $rows.Add([pscustomobject]@{path=$file.path;source=$inputFile;sha256=$file.sha256})
    }
    function Add-Local([string]$relative,[string]$file) {
        $rows.Add([pscustomobject]@{path=$relative;source=$file;sha256=(Get-FileHash -LiteralPath $file).Hash})
    }
    foreach($name in @('Magic.Interconnect.Host.dll','Magic.Interconnect.Host.deps.json','Magic.Interconnect.Host.runtimeconfig.json')){
        Add-Local ('host/'+$name) (Join-Path $HostDirectory $name)
    }
    $receiver=Join-Path $module receiver
    foreach($file in Get-ChildItem -LiteralPath $receiver -File -Filter '*.mjs'){
        if($file.Name -notlike '*.test.mjs' -and $file.Name -ne 'receiver.mjs'){Add-Local ('receiver/'+$file.Name) $file.FullName}
    }
    foreach($folder in @('panel','vendor')){
        foreach($file in Get-ChildItem -LiteralPath (Join-Path $receiver $folder) -File -Recurse){
            $relative=$file.FullName.Substring($receiver.Length+1).Replace('\','/')
            Add-Local ('receiver/'+$relative) $file.FullName
        }
    }
    Add-Local 'licenses/QRCODE-GENERATOR-LICENSE.txt' (Join-Path $receiver 'vendor/QRCODE-GENERATOR-LICENSE.txt')
    return $rows.ToArray()
}
function Copy-MagicInterconnectPlan($Plan,[string]$Destination) {
    if(Test-Path -LiteralPath $Destination){throw 'Managed receiver requires an empty destination in the new stage'}
    foreach($row in $Plan){
        $file=Join-Path $Destination $row.path
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($file))
        Copy-Item -LiteralPath $row.source -Destination $file
        if((Get-FileHash -LiteralPath $file).Hash -cne $row.sha256){throw ('Changed receiver input: '+$row.path)}
    }
}
function Write-MagicManagedHostReceipt($Plan,[string]$Receipt) {
    $rows=@($Plan|Where-Object {$_.path.StartsWith('host/',[StringComparison]::Ordinal)}|ForEach-Object {[ordered]@{path=$_.path;sha256=$_.sha256}})
    if($rows.Count -ne 3 -or (Test-Path -LiteralPath $Receipt)){throw 'Expected three freshly built host files and a new receipt'}
    [IO.File]::WriteAllText($Receipt,([ordered]@{format='Magic.Interconnect.HostBuild/1';files=$rows}|ConvertTo-Json -Depth 4),[Text.UTF8Encoding]::new($false))
}
function Assert-MagicManagedPayload([string]$Stage,[string]$SourceRoot,[string]$HostReceipt) {
    $component=Join-Path $Stage 'companions/interconnect'
    if(Test-Path -LiteralPath (Join-Path $component 'runtime/pwsh')){throw 'Legacy private PowerShell cannot enter the managed receiver payload'}
    $marker=Join-Path $Stage 'interconnect-managed.lock.json'
    if(!(Test-Path -LiteralPath $marker)){
        if(Test-Path -LiteralPath $component){throw 'Receiver without a matching product host marker'}
        return
    }
    $lock=Join-Path $SourceRoot 'integrations/interconnect-topdrop/stage-a.lock.json'
    if((Get-FileHash -LiteralPath $marker).Hash -cne (Get-FileHash -LiteralPath $lock).Hash){throw 'Desktop receiver contract mismatch'}
    $plan=@(Get-MagicInterconnectPlan $SourceRoot $component (Join-Path $component 'host'))
    $built=Get-Content -LiteralPath $HostReceipt -Raw -Encoding UTF8 | ConvertFrom-Json
    $hostFiles=@($plan|Where-Object {$_.path.StartsWith('host/',[StringComparison]::Ordinal)})
    if($built.format -cne 'Magic.Interconnect.HostBuild/1' -or $built.files.Count -ne $hostFiles.Count){throw 'Missing managed receiver build receipt'}
    foreach($row in $hostFiles){
        $matches=@($built.files|Where-Object {$_.path -ceq $row.path -and $_.sha256 -ceq $row.sha256})
        if($matches.Count -ne 1){throw ('Staged managed host differs from its build: '+$row.path)}
    }
    foreach($part in @('dotnet.exe','host/fxr/10.0.13/hostfxr.dll','shared/Microsoft.NETCore.App/10.0.13/System.Private.CoreLib.dll','shared/Microsoft.WindowsDesktop.App/10.0.13/System.Security.Cryptography.ProtectedData.dll')){
        if(!(Test-Path -LiteralPath (Join-Path $Stage ('dotnet/'+$part)) -PathType Leaf)){throw ('Missing bundled receiver runtime: '+$part)}
    }
    $expected=@{}
    foreach($row in $plan){$expected[$row.path]=$row.sha256}
    foreach($file in Get-ChildItem -LiteralPath $component -Recurse -Force){
        if($file.Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Redirected receiver payload'}
        if($file.PSIsContainer){continue}
        $relative=$file.FullName.Substring($component.Length+1).Replace('\','/')
        if(!$expected.ContainsKey($relative) -or (Get-FileHash -LiteralPath $file.FullName).Hash -cne $expected[$relative]){throw ('Unexpected receiver file: '+$relative)}
        $expected.Remove($relative)
    }
    if($expected.Count){throw 'Incomplete managed receiver payload'}
}
function New-MagicManagedHost([string]$SourceRoot,[string]$BuildDirectory) {
    $project=Join-Path $SourceRoot 'integrations/interconnect-topdrop/host/Magic.Interconnect.Host.csproj'
    $exe=Join-Path $SourceRoot 'tools/dotnet/dotnet.exe'
    $feed=Join-Path $BuildDirectory 'empty-feed';$out=Join-Path $BuildDirectory 'host'
    [void][IO.Directory]::CreateDirectory($feed)
    $obj=(Join-Path $BuildDirectory 'obj').Replace('\','/')+'/'
    $props=@("-p:BaseIntermediateOutputPath=$obj","-p:MSBuildProjectExtensionsPath=$obj",'-p:UseSharedCompilation=false')
    & $exe restore $project --source $feed --disable-build-servers @props *> (Join-Path $BuildDirectory 'restore.log')
    if($LASTEXITCODE){throw 'Offline managed receiver restore failed'}
    & $exe build $project -c Release --no-restore --disable-build-servers @props -o $out *> (Join-Path $BuildDirectory 'compile.log')
    if($LASTEXITCODE){throw 'Offline managed receiver compilation failed'}
    return $out
}
