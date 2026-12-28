param([string]$ProjectRoot)
$ErrorActionPreference='Stop'
if(-not $ProjectRoot){$ProjectRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))}
[xml]$project=[IO.File]::ReadAllText((Join-Path $ProjectRoot 'src/MagicCommunity/MagicCommunity.csproj'))
$values=@($project.Project.PropertyGroup.Version|Where-Object {$_})
if($values.Count -ne 1){throw 'Expected one canonical product Version in MagicCommunity.csproj.'}
$version=[string]$values[0]
$pattern='^(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*))?(?:-[0-9A-Za-z]+(?:[.-][0-9A-Za-z]+)*)?(?:\+[0-9A-Za-z]+(?:[.-][0-9A-Za-z]+)*)?$'
if($version.Length -gt 128 -or $version -cnotmatch $pattern){throw 'Invalid product Version; no source/runtime files were changed.'}
$version
