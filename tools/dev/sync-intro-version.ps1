# Updates only the unique current-version marker; never historical measurements.
# Windows PowerShell 5.1 and PowerShell 7 are supported.
[CmdletBinding(SupportsShouldProcess=$true)]
param(
    [Parameter(Mandatory=$true)][string]$Html,
    [string]$Version,
    [string]$ProjectRoot
)
$ErrorActionPreference='Stop'
if(-not $ProjectRoot){$ProjectRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))}
$Html=[IO.Path]::GetFullPath($Html)
if(-not(Test-Path -LiteralPath $Html -PathType Leaf)){throw ('HTML file not found: '+$Html)}
if(-not $Version){
    $Version=& (Join-Path $PSScriptRoot 'get-community-version.ps1') -ProjectRoot $ProjectRoot
}
$versionPattern='(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*))?(?:-[0-9A-Za-z]+(?:[.-][0-9A-Za-z]+)*)?(?:\+[0-9A-Za-z]+(?:[.-][0-9A-Za-z]+)*)?'
if($Version.Length -gt 128 -or $Version -cnotmatch ('^'+$versionPattern+'$')){throw 'Invalid version. Use x.y.z or x.y.z.r with optional prerelease/build metadata.'}
$bytes=[IO.File]::ReadAllBytes($Html);$offset=0
$encoding=[Text.UTF8Encoding]::new($false,$true)
if($bytes.Length -ge 4 -and (($bytes[0] -eq 255 -and $bytes[1] -eq 254 -and $bytes[2] -eq 0 -and $bytes[3] -eq 0) -or ($bytes[0] -eq 0 -and $bytes[1] -eq 0 -and $bytes[2] -eq 254 -and $bytes[3] -eq 255))){throw 'UTF-32 is unsupported; file was not modified.'}
if($bytes.Length -ge 3 -and $bytes[0] -eq 239 -and $bytes[1] -eq 187 -and $bytes[2] -eq 191){$offset=3}
elseif($bytes.Length -ge 2 -and $bytes[0] -eq 255 -and $bytes[1] -eq 254){$offset=2;$encoding=[Text.UnicodeEncoding]::new($false,$true,$true)}
elseif($bytes.Length -ge 2 -and $bytes[0] -eq 254 -and $bytes[1] -eq 255){$offset=2;$encoding=[Text.UnicodeEncoding]::new($true,$true,$true)}
$text=$encoding.GetString($bytes,$offset,$bytes.Length-$offset)
# Mask non-content blocks without changing character indexes.
$mask=[regex]::Replace($text,'(?is)<!--[\s\S]*?-->|<script\b[^>]*>[\s\S]*?</script\s*>|<style\b[^>]*>[\s\S]*?</style\s*>',[Text.RegularExpressions.MatchEvaluator]{param($m) ' '*$m.Length})
# Deliberately accept a small, explicit marker contract. Extra markup or an
# ambiguous marker fails before writing instead of guessing a replacement.
$pattern='(?is)<(?<tag>b|span)\s+id\s*=\s*(?<q>["''])app-version\k<q>\s*>(?<leading>\s*)(?<prefix>v?)(?<version>'+ $versionPattern +'|未生成版本信息)(?<trailing>\s*)</\k<tag>\s*>'
$markers=[regex]::Matches($mask,$pattern)
$idPattern='(?i)(?<![\w:-])id\s*=\s*["'']app-version["'']'
if($markers.Count -ne 1 -or [regex]::Matches($mask,$idPattern).Count -ne 1){throw 'Expected one plain b/span with id="app-version" and a literal version; file was not modified.'}
$old=$markers[0].Groups['version']
if($old.Value -ceq $Version){[pscustomobject]@{path=$Html;from=$old.Value;version=$Version;changed=$false;written=$false};return}
$updated=$text.Substring(0,$old.Index)+$Version+$text.Substring($old.Index+$old.Length)
$written=$false
if($PSCmdlet.ShouldProcess($Html,('Set current-version marker to '+$Version))){
    if((Get-FileHash -LiteralPath $Html -Algorithm SHA256).Hash -ne ([BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash($bytes)).Replace('-',''))){throw 'HTML changed during inspection; retry without concurrent edits.'}
    $payload=$encoding.GetBytes($updated);$result=New-Object byte[] ($offset+$payload.Length)
    if($offset -gt 0){[Array]::Copy($bytes,0,$result,0,$offset)}
    [Array]::Copy($payload,0,$result,$offset,$payload.Length)
    [IO.File]::WriteAllBytes($Html,$result);$written=$true
}
[pscustomobject]@{path=$Html;from=$old.Value;version=$Version;changed=$true;written=$written}
