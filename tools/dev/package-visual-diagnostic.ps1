param([string]$OutputDirectory='')
$ErrorActionPreference='Stop'
$repo=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
if(-not $OutputDirectory){$OutputDirectory=Join-Path $repo ('artifacts/deliveries/visual-clarity-'+[DateTime]::Now.ToString('yyyyMMdd-HHmmss'))}
$output=[IO.Path]::GetFullPath($OutputDirectory)
if(-not $output.StartsWith((Join-Path $repo 'artifacts')+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Delivery must remain under this worktree artifacts.'}
$stage=Join-Path $output 'Magic-VisualClarity-Diagnostics-v1.1'
if(Test-Path -LiteralPath $stage){throw 'Use a new delivery directory.'}
[void][IO.Directory]::CreateDirectory($stage)
$source=Join-Path $repo 'tools/diagnostics/visual-clarity'
$names=@('Start-Diagnostics.cmd','Collect-VisualClarity.ps1','VisualClarity.Core.ps1','VisualClarity.Native.cs','使用说明.txt')
foreach($name in $names){
    $body=[IO.File]::ReadAllText((Join-Path $source $name))
    if($name.EndsWith('.cmd')){[IO.File]::WriteAllText((Join-Path $stage $name),$body.Replace("`r`n","`n").Replace("`n","`r`n"),[Text.Encoding]::ASCII)}
    else{[IO.File]::WriteAllText((Join-Path $stage $name),$body,[Text.UTF8Encoding]::new($true))}
}
$hashes=@(foreach($name in $names){(Get-FileHash -LiteralPath (Join-Path $stage $name) -Algorithm SHA256).Hash+'  '+$name})
[IO.File]::WriteAllLines((Join-Path $stage 'SHA256SUMS.txt'),[string[]]$hashes,[Text.UTF8Encoding]::new($false))
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip=Join-Path $output 'Magic-VisualClarity-Diagnostics-v1.1.zip'
[IO.Compression.ZipFile]::CreateFromDirectory($stage,$zip,[IO.Compression.CompressionLevel]::Optimal,$true)
$report=@{zip=$zip;bytes=(Get-Item -LiteralPath $zip).Length;sha256=(Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash;source=(git -C $repo rev-parse HEAD);scope='Standalone read-only diagnosis; no product binaries or captured user data.'}
$report|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $output 'delivery.json') -Encoding UTF8
$report|ConvertTo-Json
