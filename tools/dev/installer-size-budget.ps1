# Shared post-build qualification. This policy is deliberately exact decimal
# bytes and has no caller-supplied override or legacy success bypass.
function Get-MagicInstallerBudgetForBytes {
    [CmdletBinding()]
    param([Parameter(Mandatory=$true)][object]$Bytes,[string]$ReleaseVersion)
    if($null -eq $Bytes -or ($Bytes -isnot [int] -and $Bytes -isnot [long])){
        throw [ArgumentException]::new('Installer length must be an Int32 or Int64 byte count, not rounded MB, a string, or a floating point value.')
    }
    [long]$actual=$Bytes
    if($actual -lt 0){throw [ArgumentOutOfRangeException]::new('Bytes','Installer length must not be negative.')}
    [long]$target=130000000
    # Exact application releases approved for the local 130 MB target with a small allowance.
    $approvedRelease=$ReleaseVersion -cin @('0.8.0','0.8.0.0','0.8.0-r2','0.8.0.2','0.8.0-r3','0.8.0.3','0.8.0-r4','0.8.0.4','0.8.0-r5','0.8.0.5','0.8.0-r6','0.8.0.6','0.8.0-r7','0.8.0.7','0.8.0-r8','0.8.0.8','0.8.0-r9','0.8.0.9','0.8.1','0.8.1.0')
    [long]$maximum=if($approvedRelease){133000000}else{$target}
    [pscustomobject][ordered]@{
        protocol='Magic.Installer.ByteBudget/1'
        releaseVersion=$ReleaseVersion
        targetBytes=$target
        maximumBytes=$maximum
        allowanceApplied=$approvedRelease
        maximumKind=$(if($approvedRelease){'review_line'}else{'hard_limit'})
        hardLimitEnforced=(-not $approvedRelease)
        reviewRequired=($approvedRelease -and $actual -gt $maximum)
        targetExceeded=($actual -gt $target)
        targetExcessBytes=[Math]::Max([long]0,$actual-$target)
        bytes=$actual
        unit='bytes'
        inclusive=$true
        allPass=($actual -le $maximum)
        excessBytes=[Math]::Max([long]0,$actual-$maximum)
        remainingBytes=$maximum-$actual
    }
}
function Assert-MagicInstallerByteBudget {
    [CmdletBinding()]
    param([Parameter(Mandatory=$true)][string]$InstallerPath,[Parameter(Mandatory=$true)][string]$ReportPath,[string]$ReleaseVersion)
    $policy=Get-MagicInstallerBudgetForBytes -Bytes ([long]0) -ReleaseVersion $ReleaseVersion
    $result=[ordered]@{
        protocol=$policy.protocol
        releaseVersion=$policy.releaseVersion
        targetBytes=$policy.targetBytes
        maximumBytes=$policy.maximumBytes
        allowanceApplied=$policy.allowanceApplied
        maximumKind=$policy.maximumKind
        hardLimitEnforced=$policy.hardLimitEnforced
        reviewRequired=$false
        targetExceeded=$null
        targetExcessBytes=$null
        unit=$policy.unit
        inclusive=$policy.inclusive
        path=$InstallerPath
        bytes=$null
        sha256=$null
        allPass=$false
        excessBytes=$null
        remainingBytes=$null
        status='measurement_error'
        error=$null
        timeUtc=[DateTime]::UtcNow.ToString('o')
        scope='Exact installer file byte budget only; not payload, signature, installation or runtime acceptance.'
    }
    $stream=$null;$digest=$null
    try {
        $file=Get-Item -LiteralPath ([IO.Path]::GetFullPath($InstallerPath)) -Force -ErrorAction Stop
        if($file -isnot [IO.FileInfo] -or ($file.Attributes -band [IO.FileAttributes]::ReparsePoint)){
            throw [IO.InvalidDataException]::new('Installer must be an ordinary file, not a directory or file reparse point.')
        }
        $result.path=$file.FullName
        # One read-only handle supplies BOTH the exact length and digest; do not
        # mix a stale FileInfo length with a later hash of different bytes.
        $stream=[IO.File]::Open($file.FullName,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
        $actual=Get-MagicInstallerBudgetForBytes -Bytes ([long]$stream.Length) -ReleaseVersion $ReleaseVersion
        $digest=[Security.Cryptography.SHA256]::Create()
        $result.sha256=[BitConverter]::ToString($digest.ComputeHash($stream)).Replace('-','')
        foreach($name in @('bytes','allPass','excessBytes','remainingBytes','targetExceeded','targetExcessBytes','reviewRequired')){$result[$name]=$actual.$name}
        $result.status=if($actual.reviewRequired){'v080_size_review_required'}elseif(-not $actual.allPass){'over_budget'}elseif($actual.targetExceeded){'above_target_within_v080_allowance'}else{'within_budget'}
    } catch {
        $result.error=$_.Exception.GetType().FullName+': '+$_.Exception.Message
        $result.allPass=$false
    } finally {
        if($digest){$digest.Dispose()}
        if($stream){$stream.Dispose()}
    }
    $report=[IO.Path]::GetFullPath($ReportPath)
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($report))
    # A retry must use a new report; never overwrite a prior failed observation.
    $output=[IO.File]::Open($report,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::Read)
    try {
        $json=([pscustomobject]$result|ConvertTo-Json -Depth 5)
        $bytes=[Text.UTF8Encoding]::new($false).GetBytes($json)
        $output.Write($bytes,0,$bytes.Length);$output.Flush($true)
    } finally {$output.Dispose()}
    if($result.reviewRequired){
        Write-Warning ('Installer is {0} bytes. Retained with full evidence above the 133000000-byte review line; coordinator decision required, not automatically deliverable. See {1}' -f $result.bytes,$report)
        return [pscustomobject]$result
    }
    if(-not $result.allPass){
        if($result.status -eq 'over_budget'){
            throw [IO.InvalidDataException]::new(('Installer exceeds the {0}-byte limit: {1} bytes ({2} bytes over). See {3}' -f $result.maximumBytes,$result.bytes,$result.excessBytes,$report))
        }
        throw [IO.InvalidDataException]::new(('Installer byte budget measurement failed; no qualification was issued. See {0}' -f $report))
    }
    if($result.targetExceeded){Write-Warning ('Installer is {0} bytes above the 130000000-byte target; deliverable only within the explicit 133000000-byte allowance. See {1}' -f $result.targetExcessBytes,$report)}
    [pscustomobject]$result
}
